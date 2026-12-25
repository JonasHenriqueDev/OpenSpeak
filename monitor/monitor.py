#!/usr/bin/env python3
"""Linux host metrics + native OpenSpeak snapshot. Bind only to loopback behind Caddy auth."""
import base64
import contextlib
import datetime as dt
import hashlib
import json
import os
import re
from pathlib import Path
import secrets
import shutil
import sqlite3
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit
from zoneinfo import ZoneInfo

ROOT = Path(__file__).resolve().parent
STATE = Path(os.environ.get('STATE_DIRECTORY', '/var/lib/openspeak-monitor'))
SNAPSHOT = Path(os.environ.get('OPENSPEAK_METRICS_FILE', '/run/openspeak/metrics.json'))
# O servidor nativo relê este arquivo a cada login (OPENSPEAK_PASSWORD_FILE).
PASSWORD_FILE = Path(os.environ.get('OPENSPEAK_PASSWORD_FILE', str(STATE / 'server-password')))
# Funções que o painel liga e desliga; o servidor nativo relê a cada 2 s (OPENSPEAK_FEATURES_FILE).
FEATURES_FILE = Path(os.environ.get('OPENSPEAK_FEATURES_FILE', str(STATE / 'server-features.json')))
FEATURES = ('textChat', 'guestLook')
# Ações do painel no chat (apagar/fixar); o servidor relê a cada 2 s (OPENSPEAK_CHAT_MODERATION_FILE).
CHAT_MODERATION_FILE = Path(os.environ.get('OPENSPEAK_CHAT_MODERATION_FILE', str(STATE / 'chat-moderation.json')))
CHAT_ACTIONS = ('delete', 'pin', 'unpin')
CHAT_ACTIONS_KEPT = 200
PASSWORD_MIN, PASSWORD_MAX = 4, 128
# Perfis do servidor (mesmo arquivo e mesmo hash de native/server/ProfileStore.cpp); ele relê o arquivo se mudar.
PROFILES_FILE = Path(os.environ.get('OPENSPEAK_PROFILES_FILE', '/var/lib/openspeak/profiles.json'))
PROFILE_ITERATIONS = 50_000
TZ = ZoneInfo(os.environ.get('MONITOR_TIMEZONE', 'America/Sao_Paulo'))
INTERVAL = 5
RETENTION = 7 * 86400
NTFY_SERVER = os.environ.get('NTFY_SERVER', 'https://ntfy.sh').rstrip('/')
NTFY_TOPIC = os.environ.get('NTFY_TOPIC', '')
MONTHLY_EGRESS = float(os.environ.get('MONITOR_MONTHLY_EGRESS_TB', '10')) * 1e12
LINK_MBPS = float(os.environ.get('MONITOR_LINK_MBPS', '50'))
lock = threading.Lock()
latest = {}


def network_counters():
    # Physical/virtual NICs only: avoid counting loopback, bridges and tunnels twice.
    counters = {}
    for interface in Path('/sys/class/net').iterdir():
        if interface.name == 'lo' or not (interface / 'device').exists():
            continue
        counters[interface.name] = tuple(int((interface / 'statistics' / f'{d}_bytes').read_text())
                                         for d in ('rx', 'tx'))
    return counters


def counter_delta(previous, current):
    return tuple(sum(max(0, values[i] - previous[name][i]) for name, values in current.items()
                     if name in previous) for i in (0, 1))


def cpu_counters():
    values = list(map(int, Path('/proc/stat').read_text().splitlines()[0].split()[1:9]))
    return sum(values), values[3] + values[4]


def memory():
    fields = {line.split(':')[0]: int(line.split()[1]) * 1024
              for line in Path('/proc/meminfo').read_text().splitlines() if len(line.split()) >= 2}
    return {'total': fields['MemTotal'], 'used': fields['MemTotal'] - fields['MemAvailable'],
            'swapTotal': fields['SwapTotal'], 'swapUsed': fields['SwapTotal'] - fields['SwapFree']}


def room_snapshot():
    try:
        data = json.loads(SNAPSHOT.read_text())
        age = max(0, time.time() - data['timestamp'] / 1000)
        online = age < 10 and Path(f"/proc/{int(data['pid'])}").exists()
        if not online:
            return {'online': False, 'ageSeconds': age, 'clients': [], 'streams': []}
        return {**data, 'online': True, 'ageSeconds': age}
    except (OSError, ValueError, KeyError, TypeError):
        return {'online': False, 'ageSeconds': None, 'clients': [], 'streams': []}


def read_password():
    try:
        return PASSWORD_FILE.read_text(encoding='utf-8').splitlines()[0].strip()
    except (OSError, IndexError):
        return ''


def write_password(password):
    """Troca atômica: o servidor nunca lê um arquivo pela metade."""
    password = password.strip() if isinstance(password, str) else ''
    if not PASSWORD_MIN <= len(password) <= PASSWORD_MAX or any(ord(ch) < 32 for ch in password):
        raise ValueError(f'A senha deve ter de {PASSWORD_MIN} a {PASSWORD_MAX} caracteres, sem quebras de linha.')
    temporary = PASSWORD_FILE.with_name(PASSWORD_FILE.name + '.tmp')
    temporary.write_text(password + '\n', encoding='utf-8')
    os.chmod(temporary, 0o640)
    os.replace(temporary, PASSWORD_FILE)
    return password


def read_features():
    """Funções ligadas no servidor; arquivo ausente ou inválido = tudo ligado (como o servidor entende)."""
    try:
        data = json.loads(FEATURES_FILE.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        data = {}
    if not isinstance(data, dict):
        data = {}
    return {name: data.get(name) is not False for name in FEATURES}


def write_features(changes):
    if not isinstance(changes, dict) or not changes:
        raise ValueError('Nada para mudar.')
    features = read_features()
    for name, value in changes.items():
        if name not in FEATURES or not isinstance(value, bool):
            raise ValueError('Função desconhecida ou valor inválido.')
        features[name] = value
    temporary = FEATURES_FILE.with_name(FEATURES_FILE.name + '.tmp')
    temporary.write_text(json.dumps(features) + '\n', encoding='utf-8')
    os.chmod(temporary, 0o640)
    os.replace(temporary, FEATURES_FILE)
    return features


def read_chat():
    """Mensagens do chat como o servidor as mostra no snapshot (sem as imagens)."""
    try:
        snapshot = json.loads(SNAPSHOT.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return []
    chat = snapshot.get('chat') if isinstance(snapshot, dict) else None
    return [{key: m.get(key) for key in ('id', 'time', 'name', 'nickname', 'text', 'image', 'edited', 'pinned', 'pinnedBy')}
            for m in chat or [] if isinstance(m, dict)]


def add_chat_action(body):
    """Acrescenta uma ação (apagar/fixar/desafixar) ao arquivo que o servidor aplica."""
    if not isinstance(body, dict) or body.get('action') not in CHAT_ACTIONS:
        raise ValueError('Ação inválida.')
    message_id, stamp = body.get('id'), body.get('time')
    if not isinstance(message_id, int) or isinstance(message_id, bool) or message_id <= 0 \
            or not isinstance(stamp, (int, float)) or isinstance(stamp, bool):
        raise ValueError('Mensagem inválida.')
    # O servidor HTTP atende em paralelo: dois cliques juntos não podem perder uma ação.
    with chat_actions_lock:
        try:
            actions = json.loads(CHAT_MODERATION_FILE.read_text(encoding='utf-8')).get('actions', [])
        except (OSError, ValueError, AttributeError):
            actions = []
        actions = [a for a in actions if isinstance(a, dict)]
        # O número cresce com o relógio: mesmo se este arquivo sumir, a ação nova passa das já aplicadas.
        seq = max([int(time.time() * 1000)] + [int(a.get('seq', 0)) + 1 for a in actions if isinstance(a.get('seq'), (int, float))])
        actions = (actions + [{'seq': seq, 'action': body['action'], 'id': message_id, 'time': stamp}])[-CHAT_ACTIONS_KEPT:]
        temporary = CHAT_MODERATION_FILE.with_name(CHAT_MODERATION_FILE.name + '.tmp')
        temporary.write_text(json.dumps({'actions': actions}) + '\n', encoding='utf-8')
        os.chmod(temporary, 0o640)
        os.replace(temporary, CHAT_MODERATION_FILE)
    return seq


chat_actions_lock = threading.Lock()


def read_profiles():
    """Dicionário completo do arquivo, com os hashes: não mande direto para o navegador."""
    try:
        return json.loads(PROFILES_FILE.read_text(encoding='utf-8'))
    except FileNotFoundError:
        return {'version': 1, 'profiles': {}}


def profiles_stamp():
    try:
        info = PROFILES_FILE.stat()
    except FileNotFoundError:
        return None
    return info.st_mtime_ns, info.st_size, info.st_ino


def list_profiles():
    profiles = read_profiles()['profiles'].values()
    return sorted(({'nickname': p.get('nickname', ''), 'displayName': p.get('displayName', '')} for p in profiles),
                  key=lambda p: p['nickname'].lower())


def hash_password(password, salt=None, iterations=PROFILE_ITERATIONS):
    salt = salt or secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac('sha256', password.encode(), salt, iterations, 32)
    return f'pbkdf2-sha256${iterations}${base64.b64encode(salt).decode()}${base64.b64encode(digest).decode()}'


def reset_profile_password(nickname):
    """Grava uma senha aleatória no perfil e devolve (apelido, senha): ela só existe nesta resposta."""
    key = nickname.strip().lower() if isinstance(nickname, str) else ''
    before = profiles_stamp()
    data = read_profiles()
    profile = data['profiles'].get(key)
    if not profile:
        raise ValueError('Perfil não encontrado.')
    password = secrets.token_urlsafe(9)
    profile['password'] = hash_password(password)
    temporary = PROFILES_FILE.with_name(PROFILES_FILE.name + '.tmp')
    temporary.write_text(json.dumps(data, ensure_ascii=False, separators=(',', ':')), encoding='utf-8')
    temporary.chmod(0o600)
    # O servidor também grava este arquivo: se ele salvou enquanto o hash era calculado, não apaga o que mudou.
    if profiles_stamp() != before:
        temporary.unlink()
        raise ValueError('Os perfis mudaram agora mesmo. Tente de novo.')
    os.replace(temporary, PROFILES_FILE)
    return profile.get('nickname', key), password


@contextlib.contextmanager
def database():
    """Uma transação: grava no fim, desfaz se der erro e sempre fecha a conexão."""
    db = sqlite3.connect(STATE / 'metrics.sqlite', timeout=15)
    try:
        db.execute('PRAGMA journal_mode=WAL')
        with db:
            yield db
    finally:
        db.close()


def identify_client(client):
    info, agent = client.get('clientInfo', {}), client.get('userAgent', '')
    if info.get('kind') == 'native':
        return {'name': info.get('name', 'OpenSpeak') + ' nativo', 'version': info.get('version', ''),
                'platform': info.get('platform', ''), 'source': 'Informado pelo cliente'}
    platform = ('Android' if 'Android' in agent else 'iOS' if re.search('iPhone|iPad|iPod', agent)
                else 'Windows' if 'Windows' in agent else 'macOS' if 'Macintosh' in agent
                else 'Linux' if 'Linux' in agent else '')
    for name, pattern in [('Edge', r'(?:Edg|EdgA|EdgiOS)/([\d.]+)'), ('Opera', r'(?:OPR|OPiOS)/([\d.]+)'),
                          ('Firefox', r'(?:Firefox|FxiOS)/([\d.]+)'), ('Chrome', r'(?:Chrome|CriOS)/([\d.]+)'),
                          ('Safari', r'Version/([\d.]+).*Safari')]:
        found = re.search(pattern, agent)
        if found:
            return {'name': 'Web · ' + name, 'version': found.group(1), 'platform': platform,
                    'source': 'Identificado pelo User-Agent'}
    if 'Qt' in agent or (not agent and not client.get('origin')):
        return {'name': 'App / cliente não identificado', 'version': '', 'platform': platform,
                'source': 'Sem identificação de versão; pode ser um app nativo anterior'}
    return {'name': 'Web / cliente não identificado', 'version': '', 'platform': platform,
            'source': 'User-Agent não reconhecido'}


class ClientMetrics:
    """Rates use native snapshot timestamps, not collector timings or configured bitrates."""
    def __init__(self):
        self.previous = {}

    def enrich(self, room):
        current = {}
        timestamp = room.get('timestamp', 0) / 1000
        pid = room.get('pid')

        def rates(key, rx, tx):
            old = self.previous.get(key)
            current[key] = (timestamp, rx, tx)
            if not old or timestamp <= old[0] or rx < old[1] or tx < old[2]:
                return None, None
            seconds = timestamp - old[0]
            return (rx - old[1]) / seconds, (tx - old[2]) / seconds

        clients = {c['clid']: c for c in room['clients']}
        for clid, client in clients.items():
            client['client'] = identify_client(client)
            client['activities'] = []
            client['connectedSeconds'] = max(0, timestamp - client.get('connectedAt', timestamp * 1000) / 1000)
            client['signalingRxBytesPerSecond'], client['signalingTxBytesPerSecond'] = rates(
                (pid, clid, 'signal'), client.get('signalingRxBytes', 0), client.get('signalingTxBytes', 0))

        sessions = {(s['streamId'], s['clid'], s['role']): s for s in room.get('mediaSessions', [])}
        for stream in room['streams']:
            participants = [(stream['ownerClid'], 'publisher')] + [(clid, 'viewer') for clid in stream.get('viewerClids', [])]
            for clid, role in participants:
                if clid not in clients:
                    continue
                activity = {'streamId': stream['id'], 'name': stream['name'], 'role': role,
                            'mode': stream['mode'], 'paused': stream['paused'], 'width': stream.get('width'),
                            'height': stream.get('height'), 'fps': stream.get('fps'), 'audio': stream.get('audio')}
                session = sessions.get((stream['id'], clid, role))
                if session:
                    activity.update(session)
                    activity['uploadBytesPerSecond'], activity['downloadBytesPerSecond'] = rates(
                        (pid, stream['id'], clid, role), session.get('mediaRxBytes', 0), session.get('mediaTxBytes', 0))
                clients[clid]['activities'].append(activity)

        for client in clients.values():
            sfu = [a for a in client['activities'] if a['mode'] == 2]
            measured = [a for a in sfu if a.get('uploadBytesPerSecond') is not None]
            client['hasP2P'] = any(a['mode'] == 1 for a in client['activities'])
            client['sfuUploadBytesPerSecond'] = sum(a['uploadBytesPerSecond'] for a in measured) if len(measured) == len(sfu) else None
            client['sfuDownloadBytesPerSecond'] = sum(a['downloadBytesPerSecond'] for a in measured) if len(measured) == len(sfu) else None
            client['sfuUploadBytes'] = sum(a.get('mediaRxBytes', 0) for a in sfu)
            client['sfuDownloadBytes'] = sum(a.get('mediaTxBytes', 0) for a in sfu)
        self.previous = current
        return room


def notify(title, message, priority=4, tags=('warning',)):
    # JSON publish keeps UTF-8 titles intact; HTTP headers would be latin-1 only.
    if not NTFY_TOPIC:
        return
    body = json.dumps({'topic': NTFY_TOPIC, 'title': title, 'message': message,
                       'priority': priority, 'tags': list(tags)}).encode()

    def post():
        try:
            urllib.request.urlopen(urllib.request.Request(NTFY_SERVER, data=body, method='POST',
                                   headers={'Content-Type': 'application/json'}), timeout=10).close()
        except OSError as exc:
            print(f'Notification failed: {exc}', flush=True)
    threading.Thread(target=post, daemon=True).start()


def projected_month_egress(month_tx, now, started):
    """Extrapolates the observed part of the month to the whole month; 0 until a day of data exists."""
    local = dt.datetime.fromtimestamp(now, TZ)
    month_start = local.replace(day=1, hour=0, minute=0, second=0, microsecond=0)
    month_end = (month_start + dt.timedelta(days=32)).replace(day=1)
    observed = (local - max(month_start, dt.datetime.fromisoformat(started))).total_seconds()
    if observed < 86400:
        return 0
    return month_tx / observed * (month_end - month_start).total_seconds()


def alert_conditions(result, now):
    """key -> (active, seconds it must persist, title, detail)."""
    mem, disk, net = result['memory'], result['disk'], result['network']
    memory_percent, disk_percent = 100 * mem['used'] / mem['total'], 100 * disk['used'] / disk['total']
    tx_mbps = net['txBytesPerSecond'] * 8 / 1e6
    projection = projected_month_egress(net['monthTx'], now, result['collectionStarted'])
    return {
        'offline': (not result['room']['online'], 30, 'OpenSpeak fora do ar',
                    'O servidor nativo não atualiza o snapshot de métricas.'),
        'memory': (memory_percent > 90, 300, 'RAM alta', f'Uso de memória em {memory_percent:.0f}%.'),
        'cpu': (result['cpuPercent'] > 90, 600, 'CPU alta', f'CPU em {result["cpuPercent"]:.0f}% há 10 minutos.'),
        'disk': (disk_percent > 85, 0, 'Disco quase cheio', f'Disco em {disk_percent:.0f}%.'),
        'bandwidth': (tx_mbps > .8 * LINK_MBPS, 120, 'Banda de saída perto do limite',
                      f'Saída em {tx_mbps:.0f} Mbps; o limite da VM é ~{LINK_MBPS:.0f} Mbps.'),
        'egress': (projection > .8 * MONTHLY_EGRESS, 0, 'Tráfego mensal alto',
                   f'Projeção de saída no mês: {projection / 1e12:.1f} TB de {MONTHLY_EGRESS / 1e12:.0f} TB.'),
    }


class Alerts:
    """Fires once a condition persists, repeats at most every `repeat` seconds, and reports recovery."""
    def __init__(self, send, repeat=3600):
        self.send, self.repeat = send, repeat
        self.since, self.fired = {}, {}

    def check(self, conditions, now):
        for key, (active, hold, title, detail) in conditions.items():
            if not active:
                self.since.pop(key, None)
                if self.fired.pop(key, None) is not None:
                    self.send(f'Normalizado: {title}', 'A condição deixou de ocorrer.', 3, ('white_check_mark',))
                continue
            since = self.since.setdefault(key, now)
            if now - since >= hold and now - self.fired.get(key, float('-inf')) >= self.repeat:
                self.fired[key] = now
                self.send(title, detail, 4, ('warning',))


def initialize():
    STATE.mkdir(parents=True, exist_ok=True)
    with database() as db:
        db.execute('CREATE TABLE IF NOT EXISTS samples (ts REAL PRIMARY KEY, rx REAL, tx REAL, cpu REAL, memory INTEGER, clients INTEGER, streams INTEGER, online INTEGER)')
        db.execute('CREATE TABLE IF NOT EXISTS totals (day TEXT PRIMARY KEY, rx INTEGER, tx INTEGER)')
        db.execute('CREATE TABLE IF NOT EXISTS metadata (key TEXT PRIMARY KEY, value TEXT)')
        db.execute('INSERT OR IGNORE INTO metadata VALUES (?, ?)', ('started', dt.datetime.now(TZ).isoformat()))


def collect():
    global latest
    previous_net, previous_cpu, previous_time = network_counters(), cpu_counters(), time.monotonic()
    client_metrics = ClientMetrics()
    alerts = Alerts(notify)
    prune_at = 0
    while True:
        try:
            now = time.time()
            tick = time.monotonic()
            elapsed = max(.1, tick - previous_time)
            net, cpu = network_counters(), cpu_counters()
            rx, tx = counter_delta(previous_net, net)
            cpu_total = cpu[0] - previous_cpu[0]
            cpu_percent = max(0, min(100, 100 * (1 - (cpu[1] - previous_cpu[1]) / max(1, cpu_total))))
            room, mem, disk = room_snapshot(), memory(), shutil.disk_usage('/')
            room = client_metrics.enrich(room)
            day = dt.datetime.fromtimestamp(now, TZ).date().isoformat()
            with database() as db:
                db.execute('INSERT INTO samples VALUES (?,?,?,?,?,?,?,?)',
                           (now, rx / elapsed, tx / elapsed, cpu_percent, mem['used'],
                            len(room['clients']), len(room['streams']), int(room['online'])))
                db.execute('INSERT INTO totals VALUES (?,?,?) ON CONFLICT(day) DO UPDATE SET rx=rx+excluded.rx, tx=tx+excluded.tx', (day, rx, tx))
                today = db.execute('SELECT rx,tx FROM totals WHERE day=?', (day,)).fetchone()
                month = db.execute('SELECT COALESCE(SUM(rx),0),COALESCE(SUM(tx),0) FROM totals WHERE day LIKE ?', (day[:7] + '%',)).fetchone()
                started = db.execute("SELECT value FROM metadata WHERE key='started'").fetchone()[0]
                if now - prune_at > 3600:
                    db.execute('DELETE FROM samples WHERE ts < ?', (now - RETENTION,))
                    prune_at = now
            result = {'timestamp': now, 'hostname': os.uname().nodename, 'room': room,
                      'cpuPercent': cpu_percent, 'cores': os.cpu_count(), 'load': os.getloadavg()[0],
                      'memory': mem, 'disk': {'total': disk.total, 'used': disk.used},
                      'uptimeSeconds': float(Path('/proc/uptime').read_text().split()[0]),
                      'network': {'rxBytesPerSecond': rx / elapsed, 'txBytesPerSecond': tx / elapsed,
                                  'interfaces': list(net), 'todayRx': today[0], 'todayTx': today[1],
                                  'monthRx': month[0], 'monthTx': month[1]},
                      'collectionStarted': started, 'timezone': str(TZ)}
            with lock:
                latest = result
            alerts.check(alert_conditions(result, now), now)
            previous_net, previous_cpu, previous_time = net, cpu, tick
        except Exception as exc:
            print(f'Collection failed: {type(exc).__name__}: {exc}', flush=True)
        time.sleep(INTERVAL)


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        if url.path in ('/monitor', '/monitor/'):
            self.reply(200, (ROOT / 'index.html').read_bytes(), 'text/html; charset=utf-8')
        elif url.path in ('/monitor/dashboard.js', '/monitor/participants.js', '/monitor/password.js', '/monitor/profiles.js', '/monitor/features.js', '/monitor/chat.js'):
            self.reply(200, (ROOT / url.path.rsplit('/', 1)[1]).read_bytes(), 'text/javascript; charset=utf-8')
        elif url.path == '/monitor/api/status':
            with lock:
                data = dict(latest)
            if not data or time.time() - data['timestamp'] > 20:
                self.reply(503, b'{"error":"Coleta indisponivel"}', 'application/json')
            else:
                self.reply(200, json.dumps(data).encode(), 'application/json')
        elif url.path == '/monitor/api/password':
            self.reply(200, json.dumps({'password': read_password()}).encode(), 'application/json')
        elif url.path == '/monitor/api/chat':
            self.reply(200, json.dumps({'messages': read_chat()}).encode(), 'application/json')
        elif url.path == '/monitor/api/features':
            self.reply(200, json.dumps(read_features()).encode(), 'application/json')
        elif url.path == '/monitor/api/profiles':
            try:
                self.reply(200, json.dumps({'profiles': list_profiles()}).encode(), 'application/json')
            except (OSError, ValueError):
                self.reply(500, json.dumps({'error': 'Não foi possível ler os perfis.'}).encode(), 'application/json')
        elif url.path == '/monitor/api/history':
            hours = parse_qs(url.query).get('hours', ['1'])[0]
            if hours not in ('1', '24', '168'):
                self.reply(400, b'Invalid range', 'text/plain')
                return
            duration = int(hours) * 3600
            bucket = max(5, duration // 360)
            with database() as db:
                rows = db.execute('SELECT AVG(ts),AVG(rx),AVG(tx),AVG(cpu),AVG(clients),AVG(streams) FROM samples WHERE ts>=? GROUP BY CAST(ts / ? AS INTEGER) ORDER BY AVG(ts)',
                                  (time.time() - duration, bucket)).fetchall()
            self.reply(200, json.dumps({'points': rows}).encode(), 'application/json')
        else:
            self.reply(404, b'Not found', 'text/plain')

    def do_POST(self):
        path = urlsplit(self.path).path
        if path not in ('/monitor/api/password', '/monitor/api/profiles/reset', '/monitor/api/features', '/monitor/api/chat'):
            self.reply(404, b'Not found', 'text/plain')
            return
        # O Basic Auth vai junto em qualquer POST do navegador: exija o cabeçalho
        # próprio (outro site não o envia sem preflight) e a mesma origem.
        origin = self.headers.get('Origin')
        host = self.headers.get('X-Forwarded-Host') or self.headers.get('Host')
        if self.headers.get('X-OpenSpeak-Monitor') != '1' or (origin and urlsplit(origin).netloc != host):
            self.reply(403, b'{"error":"Origem recusada"}', 'application/json')
            return
        try:
            length = int(self.headers.get('Content-Length') or 0)
            if length > 4096:
                raise ValueError('Pedido grande demais.')
            body = json.loads(self.rfile.read(length) or b'{}')
            if path == '/monitor/api/chat':
                seq = add_chat_action(body)
                print(f'Chat: {body["action"]} da mensagem {body["id"]} pelo painel', flush=True)
                self.reply(200, json.dumps({'seq': seq}).encode(), 'application/json')
                return
            if path == '/monitor/api/features':
                features = write_features(body)
                print(f'Funções alteradas pelo painel: {features}', flush=True)
                self.reply(200, json.dumps(features).encode(), 'application/json')
                return
            if path == '/monitor/api/profiles/reset':
                nickname, password = reset_profile_password(body.get('nickname'))
                print('Senha de perfil gerada pelo painel', flush=True)
                self.reply(200, json.dumps({'nickname': nickname, 'password': password}).encode(), 'application/json')
                return
            password = write_password(body.get('password'))
        except (ValueError, AttributeError) as exc:
            self.reply(400, json.dumps({'error': str(exc) or 'Pedido inválido.'}).encode(), 'application/json')
            return
        except OSError as exc:
            what = {'/monitor/api/features': 'as funções', '/monitor/api/chat': 'a ação do chat'}.get(path, 'a senha')
            self.reply(500, json.dumps({'error': f'Não foi possível gravar {what}: {exc.strerror}'}).encode(), 'application/json')
            return
        print('Senha do servidor alterada pelo painel', flush=True)
        self.reply(200, json.dumps({'password': password}).encode(), 'application/json')

    def reply(self, status, body, content_type):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('X-Frame-Options', 'DENY')
        self.send_header('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


if __name__ == '__main__':
    initialize()
    notify('Monitor iniciado', f'Monitor ativo em {os.uname().nodename}. Se não foi você, a VM pode ter reiniciado.',
           2, ('information_source',))
    threading.Thread(target=collect, daemon=True).start()
    ThreadingHTTPServer(('127.0.0.1', int(os.environ.get('PORT', '9990'))), Handler).serve_forever()
