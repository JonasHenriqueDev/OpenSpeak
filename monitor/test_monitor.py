import importlib.util
import json
from pathlib import Path
import tempfile
import time
import unittest

spec = importlib.util.spec_from_file_location('monitor', Path(__file__).with_name('monitor.py'))
monitor = importlib.util.module_from_spec(spec)
spec.loader.exec_module(monitor)


class MonitoringTests(unittest.TestCase):
    def test_profile_hash_matches_servers(self):
        stored = monitor.hash_password('senha', b'0123456789abcdef', 1000)
        self.assertEqual(stored, 'pbkdf2-sha256$1000$MDEyMzQ1Njc4OWFiY2RlZg==$yNWjOB5+y96EHOKAn3xp3CM7YwtRLFxNMPHfhb8vN8c=')

    def test_profile_reset_writes_new_hash_and_lists_without_it(self):
        with tempfile.TemporaryDirectory() as folder:
            monitor.PROFILES_FILE = Path(folder) / 'profiles.json'
            monitor.PROFILES_FILE.write_text(json.dumps({'version': 1, 'profiles': {'jonas': {
                'nickname': 'Jonas', 'password': 'antiga', 'displayName': 'J', 'avatar': 'x'}}}), encoding='utf-8')
            self.assertEqual(monitor.list_profiles(), [{'nickname': 'Jonas', 'displayName': 'J'}])
            nickname, password = monitor.reset_profile_password(' JONAS ')
            self.assertEqual(nickname, 'Jonas')
            self.assertGreaterEqual(len(password), 12)
            profile = monitor.read_profiles()['profiles']['jonas']
            self.assertTrue(profile['password'].startswith('pbkdf2-sha256$50000$'))
            self.assertEqual(profile['avatar'], 'x')
            with self.assertRaises(ValueError):
                monitor.reset_profile_password('ninguem')

    def test_browser_and_native_identification(self):
        edge = monitor.identify_client({'userAgent': 'Mozilla/5.0 (Windows NT 10.0) Chrome/140.0 Safari/537.36 Edg/140.0'})
        self.assertEqual(edge['name'], 'Web · Edge')
        self.assertEqual(edge['platform'], 'Windows')
        phone = monitor.identify_client({'userAgent': 'Mozilla/5.0 (Linux; Android 14) Chrome/140.0 Mobile Safari/537.36'})
        self.assertEqual(phone['platform'], 'Android')
        native = monitor.identify_client({'clientInfo': {'kind': 'native', 'name': 'OpenSpeak', 'version': '0.2.7', 'platform': 'Windows 11'}})
        self.assertEqual(native['name'], 'OpenSpeak nativo')
        self.assertEqual(native['version'], '0.2.7')
        self.assertIn('não identificado', monitor.identify_client({})['name'])

    def test_per_user_media_rates_membership_and_restart(self):
        def snapshot(timestamp, uploaded, downloaded, pid=1):
            return {'pid': pid, 'timestamp': timestamp, 'clients': [{'clid': 1}, {'clid': 2}],
                    'streams': [{'id': 's1', 'name': 'Tela', 'ownerClid': 1, 'viewerClids': [2], 'mode': 2, 'paused': False},
                                {'id': 's2', 'name': 'P2P', 'ownerClid': 1, 'viewerClids': [2], 'mode': 1, 'paused': False}],
                    'mediaSessions': [{'clid': 1, 'streamId': 's1', 'role': 'publisher', 'mediaRxBytes': uploaded, 'mediaTxBytes': 0},
                                      {'clid': 2, 'streamId': 's1', 'role': 'viewer', 'mediaRxBytes': 0, 'mediaTxBytes': downloaded}]}
        metrics = monitor.ClientMetrics()
        first = metrics.enrich(snapshot(10000, 1000, 2000))
        self.assertIsNone(first['clients'][0]['sfuUploadBytesPerSecond'])
        second = metrics.enrich(snapshot(14000, 5000, 10000))
        owner, viewer = second['clients']
        self.assertEqual(owner['sfuUploadBytesPerSecond'], 1000)
        self.assertEqual(viewer['sfuDownloadBytesPerSecond'], 2000)
        self.assertEqual(viewer['activities'][0]['name'], 'Tela')
        self.assertEqual(viewer['activities'][0]['role'], 'viewer')
        self.assertTrue(viewer['hasP2P'])
        self.assertNotIn('uploadBytesPerSecond', viewer['activities'][1])
        reset = metrics.enrich(snapshot(18000, 100, 200))
        self.assertIsNone(reset['clients'][0]['sfuUploadBytesPerSecond'])
        restarted = metrics.enrich(snapshot(22000, 5000, 10000, pid=2))
        self.assertIsNone(restarted['clients'][0]['sfuUploadBytesPerSecond'])
        metrics.enrich({'clients': [], 'streams': []})
        self.assertEqual(metrics.previous, {})
        # Sessões sem os contadores de mídia não derrubam a coleta.
        partial = snapshot(26000, 0, 0)
        partial['mediaSessions'] = [{'clid': 2, 'streamId': 's1', 'role': 'viewer'}]
        self.assertEqual(metrics.enrich(partial)['clients'][1]['sfuDownloadBytes'], 0)

    def test_network_handles_reboot_and_new_interfaces(self):
        self.assertEqual(monitor.counter_delta({'ens3': (100, 200)}, {'ens3': (130, 280)}), (30, 80))
        self.assertEqual(monitor.counter_delta({'ens3': (100, 200)}, {'ens3': (10, 20)}), (0, 0))
        self.assertEqual(monitor.counter_delta({}, {'ens3': (5000, 6000)}), (0, 0))

    def test_snapshot_does_not_report_stale_people_as_online(self):
        with tempfile.TemporaryDirectory() as directory:
            monitor.SNAPSHOT = Path(directory) / 'metrics.json'
            self.assertFalse(monitor.room_snapshot()['online'])
            monitor.SNAPSHOT.write_text(json.dumps({'timestamp': (time.time() - 30) * 1000,
                                                   'pid': 1, 'clients': [{'nickname': 'old'}], 'streams': []}))
            result = monitor.room_snapshot()
            self.assertFalse(result['online'])
            self.assertEqual(result['clients'], [])
            monitor.SNAPSHOT.write_text('{')
            self.assertFalse(monitor.room_snapshot()['online'])

    def test_storage_preserves_totals_across_restart(self):
        with tempfile.TemporaryDirectory() as directory:
            monitor.STATE = Path(directory)
            monitor.initialize()
            with monitor.database() as db:
                db.execute('INSERT INTO totals VALUES (?,?,?)', ('2026-10-13', 123, 456))
            monitor.initialize()
            with monitor.database() as db:
                self.assertEqual(db.execute('SELECT rx,tx FROM totals').fetchone(), (123, 456))

    def test_alerts_wait_repeat_and_recover(self):
        sent = []
        alerts = monitor.Alerts(lambda title, *_: sent.append(title), repeat=3600)
        state = lambda active: {'cpu': (active, 600, 'CPU alta', '')}
        alerts.check(state(True), 0)
        alerts.check(state(True), 599)
        self.assertEqual(sent, [])
        alerts.check(state(True), 600)
        alerts.check(state(True), 1200)
        self.assertEqual(sent, ['CPU alta'])
        alerts.check(state(True), 4200)
        self.assertEqual(sent, ['CPU alta', 'CPU alta'])
        alerts.check(state(False), 4205)
        alerts.check(state(False), 4210)
        self.assertEqual(sent[-1], 'Normalizado: CPU alta')
        self.assertEqual(len(sent), 3)
        alerts.check(state(True), 4215)
        alerts.check(state(False), 4220)
        self.assertEqual(len(sent), 3)

    def test_password_file_roundtrip_and_validation(self):
        with tempfile.TemporaryDirectory() as folder:
            original = monitor.PASSWORD_FILE
            monitor.PASSWORD_FILE = Path(folder) / 'server-password'
            try:
                self.assertEqual(monitor.read_password(), '')
                self.assertEqual(monitor.write_password('  nova-senha  '), 'nova-senha')
                self.assertEqual(monitor.read_password(), 'nova-senha')
                for bad in ('abc', 'x' * 129, 'com\nquebra', None):
                    with self.assertRaises(ValueError):
                        monitor.write_password(bad)
                self.assertEqual(monitor.read_password(), 'nova-senha')
            finally:
                monitor.PASSWORD_FILE = original

    def test_features_default_on_and_validated(self):
        with tempfile.TemporaryDirectory() as folder:
            original = monitor.FEATURES_FILE
            monitor.FEATURES_FILE = Path(folder) / 'server-features.json'
            try:
                self.assertEqual(monitor.read_features(), {'textChat': True, 'guestLook': True})
                self.assertEqual(monitor.write_features({'textChat': False}), {'textChat': False, 'guestLook': True})
                self.assertEqual(json.loads(monitor.FEATURES_FILE.read_text(encoding='utf-8')),
                                 {'textChat': False, 'guestLook': True})
                for bad in ({}, None, {'textChat': 'nao'}, {'outra': True}, ['textChat']):
                    with self.assertRaises(ValueError):
                        monitor.write_features(bad)
                self.assertEqual(monitor.read_features()['textChat'], False)
                monitor.FEATURES_FILE.write_text('lixo', encoding='utf-8')
                self.assertEqual(monitor.read_features(), {'textChat': True, 'guestLook': True})
            finally:
                monitor.FEATURES_FILE = original

    def test_chat_actions_and_listing(self):
        with tempfile.TemporaryDirectory() as folder:
            originals = monitor.CHAT_MODERATION_FILE, monitor.SNAPSHOT
            monitor.CHAT_MODERATION_FILE = Path(folder) / 'chat-moderation.json'
            monitor.SNAPSHOT = Path(folder) / 'metrics.json'
            try:
                self.assertEqual(monitor.read_chat(), [])
                monitor.SNAPSHOT.write_text(json.dumps({'chat': [
                    {'id': 3, 'time': 1000, 'name': 'Ana', 'nickname': 'ana', 'uid': 'segredo', 'text': 'oi', 'pinned': True}]}),
                    encoding='utf-8')
                listed = monitor.read_chat()
                self.assertEqual(listed[0]['text'], 'oi')
                self.assertNotIn('uid', listed[0])
                first = monitor.add_chat_action({'action': 'delete', 'id': 3, 'time': 1000})
                second = monitor.add_chat_action({'action': 'unpin', 'id': 3, 'time': 1000})
                self.assertGreater(second, first)
                actions = json.loads(monitor.CHAT_MODERATION_FILE.read_text(encoding='utf-8'))['actions']
                self.assertEqual([a['action'] for a in actions], ['delete', 'unpin'])
                for bad in (None, {}, {'action': 'banir', 'id': 3, 'time': 1}, {'action': 'delete', 'id': '3', 'time': 1},
                            {'action': 'delete', 'id': 0, 'time': 1}, {'action': 'pin', 'id': True, 'time': 1}):
                    with self.assertRaises(ValueError):
                        monitor.add_chat_action(bad)
            finally:
                monitor.CHAT_MODERATION_FILE, monitor.SNAPSHOT = originals

    def test_monthly_egress_projection(self):
        tz = monitor.TZ
        started = monitor.dt.datetime(2026, 10, 1, tzinfo=tz).isoformat()
        now = monitor.dt.datetime(2026, 10, 11, tzinfo=tz).timestamp()
        self.assertAlmostEqual(monitor.projected_month_egress(10e12 / 31 * 10, now, started), 10e12, delta=1e6)
        late = monitor.dt.datetime(2026, 10, 10, 12, tzinfo=tz).isoformat()
        self.assertEqual(monitor.projected_month_egress(1e12, now, late), 0)
        result = {'memory': {'used': 95, 'total': 100}, 'disk': {'used': 10, 'total': 100}, 'cpuPercent': 5,
                  'room': {'online': True}, 'collectionStarted': started,
                  'network': {'txBytesPerSecond': 0, 'monthTx': 9e12}}
        conditions = monitor.alert_conditions(result, now)
        self.assertTrue(conditions['memory'][0])
        self.assertTrue(conditions['egress'][0])
        self.assertFalse(conditions['offline'][0])
        self.assertFalse(conditions['disk'][0])


if __name__ == '__main__':
    unittest.main()
