#include "DiscordBridge.h"

#include "ConnectionHandler.h"
#include "PanelController.h"
#include "PlayerController.h"
#include "ScreenshareManager.h"
#include "Settings.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSettings>
#include <QVideoSink>

#include <algorithm>
#include <cstdio>
#include <utility>

Q_LOGGING_CATEGORY(lcBridge, "openspeak.discord")

namespace openspeak {

namespace {
constexpr int PendingJoinMs = 10'000; // espera a lista do canal chegar antes de recusar

struct Quality {
    const char *id;
    int width, height, fps, bitrate;
};
constexpr Quality Qualities[] = {
    {"720p30", 1280, 720, 30, 3'000'000},
    {"1080p30", 1920, 1080, 30, 6'000'000},
    {"1080p60", 1920, 1080, 60, 9'000'000},
};

/// Senha do servidor privado (OPENSPEAK_PASSWORD): a que o app OpenSpeak guardou no
/// login de algum perfil, quando é o mesmo endereço. O motor não tem tela de login.
QString savedServerPassword(const QString &server)
{
    QSettings settings;
    const auto norm = [](QString url) {
        url = url.trimmed();
        while (url.endsWith(QLatin1Char('/')))
            url.chop(1);
        return url.toLower();
    };
    const QString wanted = norm(server);
    // O perfil padrão primeiro, depois os outros.
    QStringList groups = settings.childGroups();
    groups.removeAll(QStringLiteral("default"));
    groups.prepend(QStringLiteral("default"));
    for (const QString &group : std::as_const(groups)) {
        const QString url = settings.value(group + QStringLiteral("/serverUrl"),
                                           group == QLatin1String("default") ? QStringLiteral("wss://openspeak.duckdns.org/ws")
                                                                             : QString())
                                .toString();
        const QString password = settings.value(group + QStringLiteral("/serverPassword")).toString();
        if (!password.isEmpty() && norm(url) == wanted)
            return password;
    }
    return {};
}
} // namespace

DiscordBridge::DiscordBridge(ConnectionHandler *handler, ScreenshareManager *share, Settings *settings, QObject *parent)
    : QObject(parent), m_handler(handler), m_share(share), m_settings(settings)
{
    m_stateTimer.setSingleShot(true);
    m_stateTimer.setInterval(100);
    connect(&m_stateTimer, &QTimer::timeout, this, &DiscordBridge::sendState);
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &DiscordBridge::applyRoom);
    m_volume = std::clamp(QSettings().value(QStringLiteral("discord/playerVolume"), 1.0).toDouble(), 0.0, maxVolume());
    m_quality = QSettings().value(QStringLiteral("discord/quality"), QStringLiteral("720p30")).toString();
    m_audio = QSettings().value(QStringLiteral("discord/audio"), true).toBool();
    m_closeTimeout.setSingleShot(true);
    m_closeTimeout.setInterval(2'000); // se o fim da conexão antiga não avisar
    connect(&m_closeTimeout, &QTimer::timeout, this, &DiscordBridge::closed);
    m_pendingTimer.setInterval(1000);
    connect(&m_pendingTimer, &QTimer::timeout, this, &DiscordBridge::resolvePendingJoins);

    connect(m_handler, &ConnectionHandler::connectionChanged, this, [this] {
        if (m_handler->isConnected()) {
            m_connecting = false;
            m_lastError.clear();
        }
        scheduleState();
    });
    connect(m_handler, &ConnectionHandler::changed, this, &DiscordBridge::scheduleState);
    connect(m_handler, &ConnectionHandler::connectFailed, this, [this](const QString &error) {
        if (m_closing)
            return closed(); // fechamos de propósito antes do login terminar
        m_connecting = false;
        m_connectedRoom.clear();
        m_lastError = translate(error);
        qCWarning(lcBridge) << "conexão falhou:" << error;
        scheduleState();
        // Servidor sem salas do Discord ou senha recusada não mudam sozinhos: tenta de novo bem depois.
        const bool stuck = error == QLatin1String("error.discord_rooms_not_supported")
                           || error == QLatin1String("Senha do servidor incorreta.");
        m_reconnectTimer.start(stuck ? 60'000 : 5'000);
    });
    connect(m_handler, &ConnectionHandler::disconnected, this, [this](const QString &reason) {
        qCInfo(lcBridge) << "desconectado:" << reason;
        if (m_closing)
            return closed();
        m_connectedRoom.clear();
        m_connecting = false;
        if (!m_watching.isEmpty())
            unwatch();
        scheduleState();
        m_reconnectTimer.start(3'000);
    });
    connect(m_handler, &ConnectionHandler::streamRemoved, this, [this](const QString &id) {
        if (id == m_watching)
            unwatch();
    });
    connect(m_share, &ScreenshareManager::itemsChanged, this, [this] {
        refreshVideo();
        emit statusChanged();
        scheduleState();
    });
    connect(m_share, &ScreenshareManager::errorOccurred, this, [this](const QString &key) { emitError(key); });
    connect(m_share, &ScreenshareManager::joinRequest, this, [this](const QString &id, int clid, const QString &) {
        // A transmissão é privada: aceita quem está no canal de voz. Quem não está ainda
        // espera a lista do canal chegar (pode ter acabado de entrar) e depois é recusado.
        m_pendingJoins.append({id, clid, QDateTime::currentMSecsSinceEpoch() + PendingJoinMs});
        if (!m_pendingTimer.isActive())
            m_pendingTimer.start();
        resolvePendingJoins();
    });
}

// ------------------------------------------------------------------ comandos

void DiscordBridge::handleLine(const QByteArray &line)
{
    QJsonParseError error;
    const QJsonObject msg = QJsonDocument::fromJson(line, &error).object();
    if (error.error != QJsonParseError::NoError) {
        qCWarning(lcBridge) << "linha inválida do plugin:" << error.errorString();
        return;
    }
    const QString cmd = msg.value("cmd").toString();
    if (cmd == QLatin1String("hello")) {
        const QString server = msg.value("server").toString().trimmed();
        const QString userId = msg.value("userId").toString();
        QString nickname = msg.value("nickname").toString().trimmed().left(32);
        if (nickname.isEmpty())
            nickname = QStringLiteral("Discord");
        const bool changed = server != m_server || userId != m_userId || nickname != m_nickname;
        m_server = server;
        m_userId = userId;
        m_nickname = nickname;
        // Servidor, conta ou nome trocados: reconecta na mesma sala.
        if (changed && !m_connectedRoom.isEmpty())
            m_connectedRoom = QStringLiteral("\n"); // nenhuma sala tem esse nome
        applyRoom();
    } else if (cmd == QLatin1String("room")) {
        m_room = msg.value("room").toString();
        applyMembers(msg.value("members").toArray());
        applyRoom();
    } else if (cmd == QLatin1String("members")) {
        applyMembers(msg.value("members").toArray());
    } else if (cmd == QLatin1String("sources")) {
        listSources();
    } else if (cmd == QLatin1String("golive")) {
        goLive(msg);
    } else if (cmd == QLatin1String("stoplive")) {
        m_share->stopAllStreams();
    } else if (cmd == QLatin1String("watch")) {
        watch(msg.value("stream").toString());
    } else if (cmd == QLatin1String("unwatch")) {
        unwatch();
    } else if (cmd == QLatin1String("owner")) {
        const quintptr owner = quintptr(msg.value("hwnd").toDouble());
        if (m_player)
            m_player->setOwner(owner);
        if (m_panel)
            m_panel->setOwner(owner);
    } else if (cmd == QLatin1String("panel")) {
        if (m_panel) {
            const QJsonValue show = msg.value("show");
            if (show.isBool() ? show.toBool() : !m_panel->isShown())
                m_panel->showPanel();
            else
                m_panel->hidePanel();
        }
    } else if (cmd == QLatin1String("state")) {
        sendState();
    } else if (cmd == QLatin1String("quit")) {
        emit quitRequested();
    } else {
        qCWarning(lcBridge) << "comando desconhecido:" << cmd;
    }
}

void DiscordBridge::closed()
{
    if (!m_closing)
        return;
    m_closing = false;
    m_closeTimeout.stop();
    scheduleState();
    applyRoom();
}

void DiscordBridge::applyRoom()
{
    m_reconnectTimer.stop();
    if (m_server.isEmpty() || m_userId.isEmpty() || m_closing)
        return; // falta o hello, ou a conexão anterior ainda está fechando (closed() volta aqui)
    const bool inRoom = m_handler->isConnected() || m_connecting;
    if (inRoom && m_connectedRoom == m_room)
        return;
    if (inRoom) {
        // Trocou de canal (ou saiu): encerra o que havia na sala anterior.
        qCInfo(lcBridge) << "saindo da sala" << m_connectedRoom;
        unwatch();
        m_share->stopAllStreams();
        m_pendingJoins.clear();
        m_pendingTimer.stop();
        m_closing = true;
        m_closeTimeout.start();
        m_connecting = false;
        m_connectedRoom.clear();
        m_handler->disconnectFromServer();
        scheduleState();
        return;
    }
    if (m_room.isEmpty()) {
        scheduleState();
        return;
    }
    qCInfo(lcBridge) << "entrando na sala" << m_room << "em" << m_server;
    m_connecting = true;
    m_connectedRoom = m_room;
    m_lastError.clear();
    m_handler->setRoom(QStringLiteral("discord:") + m_room);
    m_handler->connectTo(m_server, m_nickname, QStringLiteral("discord:") + m_userId, savedServerPassword(m_server));
    scheduleState();
}

void DiscordBridge::applyMembers(const QJsonArray &members)
{
    m_members.clear();
    for (const QJsonValue &v : members) {
        const QString id = v.toString();
        if (!id.isEmpty() && !m_members.contains(id))
            m_members.append(id);
    }
    resolvePendingJoins();
}

void DiscordBridge::resolvePendingJoins()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_pendingJoins.begin(); it != m_pendingJoins.end();) {
        const ClientInfo *client = m_handler->client(it->clid);
        const bool member = client && client->uid.startsWith(QLatin1String("discord:"))
            && m_members.contains(client->uid.mid(8));
        if (!client || member || now >= it->deadline) {
            if (client)
                m_share->respondJoinRequest(it->stream, it->clid, member);
            if (client && !member)
                qCInfo(lcBridge) << "pedido recusado: fora do canal de voz" << client->nickname;
            it = m_pendingJoins.erase(it);
        } else {
            ++it;
        }
    }
    if (m_pendingJoins.isEmpty())
        m_pendingTimer.stop();
}

void DiscordBridge::listSources()
{
    m_sources.clear();
    QJsonArray screens, windows;
    const auto add = [this](StreamType type, QJsonArray &out, const QString &prefix) {
        int i = 0;
        for (const QVariant &v : m_share->sources(int(type))) {
            const QVariantMap source = v.toMap();
            const QString key = prefix + QString::number(i++);
            m_sources.insert(key, source);
            out.append(QJsonObject{{"key", key}, {"label", source.value("label").toString()}});
        }
    };
    add(StreamType::Screen, screens, QStringLiteral("s"));
    add(StreamType::Window, windows, QStringLiteral("w"));
    emitEvent({{"ev", "sources"}, {"screens", screens}, {"windows", windows}});
}

void DiscordBridge::goLive(const QJsonObject &args)
{
    const auto source = m_sources.constFind(args.value("source").toString());
    if (source == m_sources.constEnd()) {
        emitError(QStringLiteral("Escolha a tela ou a janela de novo."));
        return;
    }
    startLive(*source, args.value("quality").toString(), args.value("audio").toBool(true));
}

void DiscordBridge::goLiveWith(const QVariantMap &source) { startLive(source, m_quality, m_audio); }

void DiscordBridge::startLive(const QVariantMap &source, const QString &qualityId, bool audio)
{
    if (!m_handler->isConnected()) {
        emitError(m_room.isEmpty() ? QStringLiteral("Entre num canal de voz primeiro.")
                                   : QStringLiteral("Ainda conectando ao servidor do OpenSpeak."));
        return;
    }
    const Quality *quality = &Qualities[0];
    for (const Quality &q : Qualities)
        if (qualityId == QLatin1String(q.id))
            quality = &q;
    // Abre a captura antes de parar a transmissão atual: se falhar, a atual continua.
    if (!m_share->openPreview(source, quality->fps))
        return; // o motor já avisou (errorOccurred)
    m_share->stopAllStreams(); // uma transmissão por vez, como o Go Live
    const QString label = source.value("label").toString();
    qCInfo(lcBridge) << "transmitindo" << label << quality->id;
    m_share->startStream({
        {"name", label.left(64)},
        {"access", int(StreamAccess::Private)}, // aceito aqui: quem está no canal de voz
        {"bitrate", quality->bitrate},
        {"width", quality->width},
        {"height", quality->height},
        {"fps", quality->fps},
        {"audio", audio},
        {"announce", false},
    });
}

void DiscordBridge::watch(const QString &id)
{
    const StreamInfo *info = id.isEmpty() ? nullptr : m_handler->stream(id);
    if (!info || info->ownerClid == m_handler->ownClid())
        return;
    if (m_watching == id) {
        if (m_player)
            m_player->showPlayer();
        return;
    }
    unwatch();
    m_watching = id;
    m_share->joinStream(id);
    m_share->setVolume(id, m_volume); // vale também para a sessão que ainda vai nascer
    emit watchingChanged();
    emit statusChanged();
    refreshVideo();
    if (m_player)
        m_player->showPlayer();
    scheduleState();
}

void DiscordBridge::unwatch()
{
    if (m_watching.isEmpty())
        return;
    const QString id = std::exchange(m_watching, QString());
    for (QVideoSink *sink : std::as_const(m_sinks))
        m_share->detachVideo(id, sink);
    m_share->leaveStream(id);
    m_share->dismiss(id);
    if (m_player)
        m_player->hidePlayer();
    emit watchingChanged();
    emit statusChanged();
    scheduleState();
}

void DiscordBridge::closePlayer() { unwatch(); }

void DiscordBridge::stopLive() { m_share->stopAllStreams(); }

QVariantList DiscordBridge::sources(int type) const
{
    return m_share->sources(type);
}

void DiscordBridge::setQuality(const QString &quality)
{
    if (quality == m_quality)
        return;
    m_quality = quality;
    QSettings().setValue(QStringLiteral("discord/quality"), quality);
    emit optionsChanged();
}

void DiscordBridge::setAudio(bool audio)
{
    if (audio == m_audio)
        return;
    m_audio = audio;
    QSettings().setValue(QStringLiteral("discord/audio"), audio);
    emit optionsChanged();
}

void DiscordBridge::clearNotice()
{
    if (m_notice.isEmpty())
        return;
    m_notice.clear();
    emit noticeChanged();
}

void DiscordBridge::setVolume(double volume)
{
    volume = std::clamp(volume, 0.0, maxVolume());
    if (qFuzzyCompare(volume + 1, m_volume + 1))
        return;
    m_volume = volume;
    if (!m_watching.isEmpty())
        m_share->setVolume(m_watching, volume);
    QSettings().setValue(QStringLiteral("discord/playerVolume"), volume);
    emit volumeChanged();
}

void DiscordBridge::attachVideo(QVideoSink *sink)
{
    if (!sink || m_sinks.contains(sink))
        return;
    m_sinks.append(sink);
    refreshVideo();
}

void DiscordBridge::detachVideo(QVideoSink *sink)
{
    m_sinks.removeAll(sink);
    if (!m_watching.isEmpty())
        m_share->detachVideo(m_watching, sink);
}

void DiscordBridge::refreshVideo()
{
    // A sessão só existe depois do aceite: o motor ignora o repetido.
    if (!m_watching.isEmpty())
        for (QVideoSink *sink : std::as_const(m_sinks))
            m_share->attachVideo(m_watching, sink);
}

QString DiscordBridge::watchingTitle() const
{
    const StreamInfo *info = m_watching.isEmpty() ? nullptr : m_handler->stream(m_watching);
    if (!info)
        return {};
    return QStringLiteral("%1 — %2").arg(m_handler->clientName(info->ownerClid), info->name);
}

QString DiscordBridge::watchingStatus() const
{
    if (m_watching.isEmpty())
        return {};
    for (const QVariant &v : m_share->items()) {
        const QVariantMap item = v.toMap();
        if (item.value("streamIdentifier").toString() == m_watching)
            return item.value("status").toString();
    }
    return QStringLiteral("connecting");
}

// ------------------------------------------------------------------ eventos

void DiscordBridge::scheduleState()
{
    if (!m_stateTimer.isActive())
        m_stateTimer.start();
}

void DiscordBridge::sendState()
{
    QJsonArray streams;
    QJsonObject live;
    QHash<QString, QVariantMap> items;
    for (const QVariant &v : m_share->items()) {
        const QVariantMap item = v.toMap();
        items.insert(item.value("streamIdentifier").toString(), item);
    }
    const int me = m_handler->ownClid();
    if (m_handler->isConnected()) {
        for (const StreamInfo &s : m_handler->streams()) {
            const ClientInfo *owner = m_handler->client(s.ownerClid);
            const QString ownerUid = owner ? owner->uid : QString();
            QJsonObject entry{
                {"id", s.id},
                {"name", s.name},
                {"owner", m_handler->clientName(s.ownerClid)},
                {"ownerId", ownerUid.startsWith(QLatin1String("discord:")) ? ownerUid.mid(8) : QString()},
                {"viewers", s.viewerCount},
                {"paused", s.paused},
                {"mine", s.ownerClid == me},
                {"quality", QStringLiteral("%1p%2").arg(s.quality.height).arg(s.quality.fps)},
            };
            if (s.ownerClid == me) {
                QJsonArray viewers;
                const QVariant names = m_share->viewerNames(s.id);
                for (const QVariant &n : names.toList())
                    viewers.append(n.toString());
                entry["viewerNames"] = viewers;
                entry["pending"] = items.value(s.id).value("pendingRequests").toInt();
                live = entry;
            }
            streams.append(entry);
        }
    }
    const QJsonObject state{
        {"ev", "state"},
        {"connected", m_handler->isConnected()},
        {"connecting", m_connecting && !m_handler->isConnected()},
        {"room", m_room},
        {"server", m_server},
        {"error", m_lastError},
        {"live", live.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(live)},
        {"streams", streams},
        {"watching", m_watching},
        {"watchingStatus", watchingStatus()},
    };
    emitEvent(state);
    m_state = state.toVariantMap();
    emit stateChanged();
}

void DiscordBridge::emitError(const QString &keyOrText)
{
    const QString text = translate(keyOrText);
    qCWarning(lcBridge) << "erro:" << keyOrText;
    // Com o painel aberto o erro aparece nele: o plugin não repete num toast.
    emitEvent({{"ev", "error"}, {"message", text}, {"panel", m_panel && m_panel->isShown()}});
    m_notice = text;
    emit noticeChanged();
}

void DiscordBridge::emitEvent(const QJsonObject &event)
{
    const QByteArray line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

QString DiscordBridge::translate(const QString &key)
{
    static const QHash<QString, QString> texts{
        {"error.discord_rooms_not_supported", "O servidor do OpenSpeak ainda não tem salas do Discord. Atualize o servidor."},
        {"error.mode_not_supported", "O servidor não aceita este modo de transmissão."},
        {"error.streaming_not_supported_by_server", "O servidor não aceita transmissões."},
        {"video.error.no_available_source", "Nenhuma tela ou janela disponível."},
        {"stream_limit", "Você já está transmitindo."},
        {"access_denied", "Acesso negado pelo servidor."},
        {"Senha do servidor incorreta.",
         "O servidor pede senha. Entre nele uma vez pelo app OpenSpeak (o plugin usa a senha que o app guardar)."},
    };
    if (const auto it = texts.constFind(key); it != texts.constEnd())
        return *it;
    if (key.startsWith(QLatin1String("video.error.")))
        return QStringLiteral("Não deu para capturar essa fonte (%1).").arg(key.mid(12));
    return key;
}

} // namespace openspeak
