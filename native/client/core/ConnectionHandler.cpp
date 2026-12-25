#include "ConnectionHandler.h"

#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMimeData>
#include <QRegularExpression>
#include <QPainter>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

namespace openspeak {

StreamInfo StreamInfo::fromJson(const QJsonObject &o)
{
    StreamInfo s;
    s.id = o.value("streamIdentifier").toString();
    s.ownerClid = o.value("ownerClid").toInt();
    s.cid = o.value("cid").toInt();
    s.name = o.value("name").toString();
    s.type = StreamType(o.value("type").toInt());
    s.access = StreamAccess(o.value("access").toInt());
    s.bitrate = o.value("bitrate").toInt();
    s.viewerLimit = o.value("viewerLimit").toInt();
    s.audio = o.value("audio").toBool();
    const QJsonObject q = o.value("quality").toObject();
    s.quality = {q.value("width").toInt(1280), q.value("height").toInt(720), q.value("fps").toInt(30)};
    s.paused = o.value("paused").toBool();
    s.created = qint64(o.value("created").toDouble());
    s.viewerCount = o.value("viewerCount").toInt();
    s.thumbnail = o.value("thumbnail").toString();
    return s;
}

QVariantMap streamToVariant(const StreamInfo &s)
{
    return {
        {"streamIdentifier", s.id}, {"ownerClid", s.ownerClid}, {"cid", s.cid}, {"name", s.name},
        {"type", int(s.type)}, {"access", int(s.access)}, {"bitrate", s.bitrate}, {"viewerLimit", s.viewerLimit},
        {"audio", s.audio}, {"paused", s.paused}, {"viewerCount", s.viewerCount}, {"thumbnail", s.thumbnail},
        {"width", s.quality.width}, {"height", s.quality.height}, {"fps", s.quality.fps},
    };
}

static ClientInfo clientFromJson(const QJsonObject &c)
{
    ClientInfo info{c.value("clid").toInt(), c.value("cid").toInt(), c.value("nickname").toString(), c.value("uid").toString(),
                    c.value("identity").toString(), c.value("pingMs").isDouble() ? c.value("pingMs").toDouble() : -1,
                    c.value("hasProfile").toBool(), c.value("displayName").toString(), c.value("color").toString(),
                    c.value("description").toString(), c.value("avatar").toString(), c.value("mediaTag").toString()};
    // Quem tem perfil nunca usa o visual sorteado, mesmo que o servidor mande.
    const QJsonObject guest = c.value("guest").toObject();
    if (!info.hasProfile && guest.value("banner").isDouble())
        info.guestBanner = std::clamp(guest.value("banner").toInt(), 0, GuestBannerCount - 1);
    if (!info.hasProfile && guest.value("avatar").isDouble())
        info.guestAvatar = std::clamp(guest.value("avatar").toInt(), 0, GuestAvatarCount - 1);
    static const QRegularExpression hexColor(QStringLiteral("^#[0-9a-fA-F]{6}$"));
    if (!info.hasProfile && hexColor.match(guest.value("color").toString()).hasMatch())
        info.guestColor = guest.value("color").toString();
    return info;
}

ConnectionHandler::ConnectionHandler(QObject *parent) : QObject(parent)
{
    // Primeiro da fila: quem reage a changed() já encontra a lista nova.
    connect(this, &ConnectionHandler::changed, this, [this] {
        QVariantList tree = buildTree();
        if (tree != m_tree) {
            m_tree = std::move(tree);
            emit treeChanged();
        }
    });
    m_ws = new WebSocketConnection(this);
    connect(&m_connection, &ServerConnection::connected, this, &ConnectionHandler::login);
    connect(&m_connection, &ServerConnection::disconnected, this, [this](const QString &reason) {
        const bool was = m_loggedIn;
        // Login recusado já avisou o motivo (ex.: senha errada); a queda que vem
        // em seguida não deve trocá-lo por "bye"/"conexão encerrada".
        const bool rejected = std::exchange(m_loginRejected, false);
        reset();
        if (rejected)
            return;
        if (was)
            emit disconnected(reason);
        else
            emit connectFailed(reason.isEmpty() ? tr("não foi possível conectar ao servidor") : reason);
    });
    connect(&m_connection, &ServerConnection::notification, this, &ConnectionHandler::onNotification);
}

void ConnectionHandler::setDirectory(PeerDirectory *directory)
{
    m_directory = directory;
    m_mesh = new MeshConnection(directory, this);
    connect(directory, &PeerDirectory::changed, this, &ConnectionHandler::tailnetChanged);
    directory->start();
}

QString ConnectionHandler::tailnetStatus() const
{
    if (!m_directory)
        return QStringLiteral("unavailable");
    switch (m_directory->status()) {
    case PeerDirectory::Status::Running: return QStringLiteral("running");
    case PeerDirectory::Status::NotInstalled: return QStringLiteral("not_installed");
    case PeerDirectory::Status::Stopped: return QStringLiteral("stopped");
    case PeerDirectory::Status::NeedsLogin: return QStringLiteral("needs_login");
    case PeerDirectory::Status::Unknown: break;
    }
    return QStringLiteral("unknown");
}

int ConnectionHandler::tailnetOnline() const
{
    int n = 0;
    if (m_directory)
        for (const PeerEntry &p : m_directory->peers())
            n += p.online;
    return n;
}

void ConnectionHandler::connectTailnet(const QString &nickname)
{
    m_cloudMode = false;
    if (!m_mesh) {
        emit connectFailed(QStringLiteral("tailnet_unavailable"));
        return;
    }
    m_pendingNickname = nickname;
    m_pendingUid = m_directory->self().identity();
    m_pendingPassword.clear();
    m_loginRejected = false;
    m_connection.setBackend(m_mesh);
    emit connectionChanged();
    m_mesh->start(nickname);
}

void ConnectionHandler::connectTo(const QString &url, const QString &nickname, const QString &uid, const QString &password,
                                  const QString &profilePassword)
{
    const QUrl address = serverUrlFromInput(url);
    if (!address.isValid()) {
        emit connectFailed(tr("endereço do servidor inválido"));
        return;
    }
    m_cloudMode = false;
    m_ws->setCloudMode(false);
    m_pendingNickname = nickname;
    m_pendingUid = uid;
    m_pendingPassword = password;
    m_pendingProfilePassword = profilePassword;
    m_profilePasswordRequired = false;
    m_loginRejected = false;
    m_connection.setBackend(m_ws);
    emit connectionChanged();
    m_ws->open(address);
}

void ConnectionHandler::connectCloud(const QString &nickname, const QString &uid)
{
    if (!m_directory || m_directory->status() != PeerDirectory::Status::Running || m_directory->self().address.isNull()) {
        emit connectFailed(QStringLiteral("Conecte o Tailscale antes de entrar na sala web."));
        return;
    }
    m_cloudMode = true;
    m_reconnecting = false;
    m_pendingNickname = nickname;
    m_pendingUid = uid;
    m_pendingPassword.clear();
    m_pendingProfilePassword.clear(); // a do servidor anterior não vai para a sala web
    m_loginRejected = false;
    m_ws->setCloudMode(true);
    m_connection.setBackend(m_ws);
    emit connectionChanged();
    m_ws->open(QUrl(QStringLiteral("wss://openspeak-dun.vercel.app/ws")));
}

void ConnectionHandler::login()
{
    QJsonObject args{{"nickname", m_pendingNickname}, {"uid", m_pendingUid}};
    if (!m_pendingPassword.isEmpty())
        args.insert("password", m_pendingPassword);
    if (!m_pendingProfilePassword.isEmpty())
        args.insert("profilePassword", m_pendingProfilePassword);
    m_connection.sendCommand(QStringLiteral("login"), args, [this](const CommandResult &r) {
        if (!r.ok()) {
            m_loginRejected = true;
            m_profilePasswordRequired = r.returnCode == rc::ProfilePassword || r.returnCode == rc::ProfileLocked;
            emit connectFailed(r.error.isEmpty() ? r.returnCode : r.error);
            m_connection.close();
            return;
        }
        applyView(r.data);
    });
}

void ConnectionHandler::applyView(const QJsonObject &d)
{
        const bool wasLoggedIn = m_loggedIn;
        const bool changedIdentity = d.value("restarted").toBool() || (m_loggedIn && m_ownClid != d.value("clid").toInt());
        const auto previous = m_streams;
        const bool hadChat = wasLoggedIn && hasTextChat();
        m_ownClid = d.value("clid").toInt();
        const QJsonObject server = d.value("server").toObject();
        m_serverName = server.value("name").toString();
        m_capabilities.clear();
        for (const QJsonValue &v : server.value("capabilityExtensions").toArray())
            m_capabilities.append(v.toString());
        m_iceServers = d.value("iceServers").toArray();
        m_channels.clear();
        for (const QJsonValue &v : d.value("channels").toArray()) {
            const QJsonObject c = v.toObject();
            m_channels.insert(c.value("cid").toInt(), {c.value("cid").toInt(), c.value("order").toInt(),
                                                       c.value("name").toString(), c.value("description").toString()});
        }
        m_clients.clear();
        for (const QJsonValue &v : d.value("clients").toArray()) {
            const ClientInfo c = clientFromJson(v.toObject());
            m_clients.insert(c.clid, c);
        }
        m_streams.clear();
        for (const QJsonValue &v : d.value("streams").toArray()) {
            const StreamInfo s = StreamInfo::fromJson(v.toObject());
            m_streams.insert(s.id, s);
        }
        for (auto it = previous.begin(); it != previous.end(); ++it)
            if (changedIdentity || !m_streams.contains(it.key())) emit streamRemoved(it.key(), int(LeaveReason::Left));
        for (auto it = m_streams.begin(); it != m_streams.end(); ++it)
            if (!previous.contains(it.key()) && m_loggedIn) emit streamAdded(it.key());
        m_loggedIn = true;
        if (!wasLoggedIn) emit connectionChanged();
        emit changed();
        emit capabilitiesChanged();
        // O sync periódico (cloudview a cada 30 s) também passa por aqui: só baixa o
        // histórico ao entrar, se o servidor reiniciou ou se o chat acabou de aparecer.
        // Na retomada, o que chegou durante a queda vem nas notificações guardadas.
        if (!hasTextChat())
            m_chat.clear();
        else if (!wasLoggedIn || changedIdentity || !hadChat)
            loadChatHistory();
}

void ConnectionHandler::disconnectFromServer() { m_connection.close(); }

void ConnectionHandler::moveTo(int cid)
{
    m_connection.sendCommand(QStringLiteral("clientmove"), {{"cid", cid}});
}

QString ConnectionHandler::clientName(int clid) const
{
    const auto it = m_clients.find(clid);
    return it != m_clients.end() ? it->shownName() : QStringLiteral("#%1").arg(clid);
}

QString ConnectionHandler::clientIdentity(int clid) const
{
    const auto it = m_clients.find(clid);
    return it != m_clients.end() ? it->identity : QString();
}

void ConnectionHandler::setProfilePassword(const QString &password, const QString &currentPassword)
{
    m_connection.sendCommand(QStringLiteral("setprofilepassword"), {{"password", password}, {"currentPassword", currentPassword}},
                             [this, password](const CommandResult &r) {
        if (r.ok())
            m_pendingProfilePassword = password; // a reconexão usa a senha nova
        emit profileResult(QStringLiteral("password"), r.ok(), r.error.isEmpty() ? r.returnCode : r.error);
    });
}

void ConnectionHandler::updateProfile(const QVariantMap &fields)
{
    m_connection.sendCommand(QStringLiteral("updateprofile"), QJsonObject::fromVariantMap(fields), [this](const CommandResult &r) {
        emit profileResult(QStringLiteral("profile"), r.ok(), r.error.isEmpty() ? r.returnCode : r.error);
    });
}

QString ConnectionHandler::avatarFromFile(const QUrl &file, double x, double y, double side) const
{
    QImageReader reader(file.toLocalFile());
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull())
        return {};
    // Quadrado de 128 px: cabe com folga no limite do servidor (MaxAvatarBytes).
    const int pixels = std::clamp(int(std::lround(side * image.width())), 1, std::min(image.width(), image.height()));
    const int left = std::clamp(int(std::lround(x * image.width())), 0, image.width() - pixels);
    const int top = std::clamp(int(std::lround(y * image.height())), 0, image.height() - pixels);
    const QImage square = image.copy(left, top, pixels, pixels)
                              .scaled(128, 128, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGB888);
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    square.save(&buffer, "JPEG", 80);
    return QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
}

QVariantMap ConnectionHandler::animatedAvatarFromFile(const QUrl &file) const
{
    QFile in(file.toLocalFile());
    const QImage first = QImage::fromData(in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray());
    if (first.isNull())
        return {};
    // A capa usa o mesmo recorte central com que o GIF aparece.
    const double side = double(std::min(first.width(), first.height()));
    const double x = (first.width() - side) / 2 / first.width();
    const double y = (first.height() - side) / 2 / first.height();
    return {{"avatar", avatarFromFile(file, x, y, side / first.width())}, {"avatarAnimated", bannerFromFile(file)}};
}

QString ConnectionHandler::bannerFromFile(const QUrl &file) const
{
    const QString path = file.toLocalFile();
    if (path.endsWith(QLatin1String(".gif"), Qt::CaseInsensitive)) {
        QFile in(path);
        if (!in.open(QIODevice::ReadOnly))
            return {};
        return QStringLiteral("data:image/gif;base64,") + QString::fromLatin1(in.readAll().toBase64());
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull())
        return {};
    // Proporção 5:2, o dobro do tamanho no card para ficar nítido em telas com escala.
    const QImage banner = image.scaled(960, 384, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                              .copy(QRect(QPoint(0, 0), QSize(960, 384)))
                              .convertToFormat(QImage::Format_RGB888);
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    banner.save(&buffer, "JPEG", 85);
    return QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
}

bool ConnectionHandler::gifTooLarge(const QUrl &file) const
{
    const QFileInfo info(file.toLocalFile());
    return info.suffix().compare(QLatin1String("gif"), Qt::CaseInsensitive) == 0 && info.size() * 4 / 3 + 32 > MaxProfileMediaBytes;
}

void ConnectionHandler::fetchProfileMedia(int clid, const QString &tag)
{
    if (tag.isEmpty())
        return;
    const auto cached = m_profileMedia.constFind(tag);
    if (cached != m_profileMedia.cend()) {
        emit profileMediaReady(clid, tag, *cached);
        return;
    }
    m_connection.sendCommand(QStringLiteral("profilemedia"), {{"clid", clid}}, [this, clid, tag](const CommandResult &r) {
        if (!r.ok())
            return;
        if (m_profileMedia.size() >= 32)
            m_profileMedia.clear(); // mídia é pesada; quem reabrir um card baixa de novo
        const QVariantMap media = r.data.toVariantMap();
        m_profileMedia.insert(tag, media);
        emit profileMediaReady(clid, tag, media);
    });
}

// ------------------------------------------------------------ chat de texto

void ConnectionHandler::loadChatHistory()
{
    m_connection.sendCommand(QStringLiteral("chathistory"), {}, [this](const CommandResult &r) {
        if (!r.ok())
            return;
        QList<QJsonObject> messages;
        for (const QJsonValue &v : r.data.value("messages").toArray())
            messages.append(v.toObject());
        m_chat.reset(messages);
    });
}

void ConnectionHandler::sendChat(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return;
    if (trimmed.size() > ChatTextMax) {
        emit chatSendResult(false, tr("A mensagem passa de %1 caracteres.").arg(ChatTextMax));
        return;
    }
    sendChatPayload({{"text", trimmed}});
}

void ConnectionHandler::sendChatPayload(QJsonObject args)
{
    m_connection.sendCommand(QStringLiteral("chatsend"), args, [this](const CommandResult &r) {
        emit chatSendResult(r.ok(), r.ok() ? QString() : (r.error.isEmpty() ? r.returnCode : r.error));
    });
}

bool ConnectionHandler::sendChatImage(const QUrl &file, const QString &text)
{
    const QString path = file.toLocalFile();
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    // Foto de câmera cabe com folga; arquivo gigante travaria a interface lendo e decodificando.
    if (in.size() > 64LL * 1024 * 1024) {
        emit chatSendResult(false, tr("Arquivo grande demais para o chat."));
        return true;
    }
    const QByteArray bytes = in.readAll();
    const QImage first = QImage::fromData(bytes);
    if (first.isNull())
        return false;
    // GIF vai intacto para não perder a animação; o limite é o do servidor.
    if (bytes.startsWith("GIF8")) {
        const QString url = QStringLiteral("data:image/gif;base64,") + QString::fromLatin1(bytes.toBase64());
        if (url.size() > MaxChatImageBytes) {
            emit chatSendResult(false, tr("GIF grande demais: o limite é %1 KB.").arg(MaxChatImageBytes * 3 / 4 / 1024));
            return true;
        }
        sendChatPayload({{"text", text.trimmed()}, {"image", url}, {"imageWidth", first.width()}, {"imageHeight", first.height()}});
        return true;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    return sendChatQImage(image.isNull() ? first : image, text);
}

bool ConnectionHandler::sendChatClipboardImage(const QString &text)
{
    const QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return false;
    // Arquivo copiado no Explorer: manda o arquivo (mantém o GIF animado).
    const QMimeData *mime = clipboard->mimeData();
    if (mime && mime->hasUrls() && !mime->urls().isEmpty() && mime->urls().first().isLocalFile())
        return sendChatImage(mime->urls().first(), text);
    // Excel, Word e afins põem texto e uma imagem juntos: aí o certo é colar o texto.
    if (!mime || !mime->hasImage() || mime->hasText())
        return false;
    const QImage image = clipboard->image();
    if (image.isNull())
        return false;
    return sendChatQImage(image, text);
}

bool ConnectionHandler::sendChatQImage(const QImage &source, const QString &text)
{
    if (source.isNull())
        return false;
    QImage image = source;
    if (std::max(image.width(), image.height()) > 1600)
        image = image.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    // PNG para imagens pequenas com transparência; senão JPEG, baixando a qualidade
    // e depois o tamanho até caber no limite do servidor.
    QString url;
    if (image.hasAlphaChannel()) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        url = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
    }
    if (url.isEmpty() || url.size() > MaxChatImageBytes) {
        QImage flat(image.size(), QImage::Format_RGB888);
        flat.fill(Qt::white);
        {
            QPainter painter(&flat);
            painter.drawImage(0, 0, image);
        }
        url.clear();
        for (int attempt = 0; attempt < 12; ++attempt) {
            QByteArray jpeg;
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            flat.save(&buffer, "JPEG", std::max(40, 88 - attempt * 8));
            url = QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
            if (url.size() <= MaxChatImageBytes)
                break;
            if (attempt >= 5)
                flat = flat.scaled(flat.width() * 3 / 4, flat.height() * 3 / 4, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        image = flat;
    }
    if (url.size() > MaxChatImageBytes) {
        emit chatSendResult(false, tr("Imagem grande demais."));
        return true;
    }
    sendChatPayload({{"text", text.trimmed()}, {"image", url}, {"imageWidth", image.width()}, {"imageHeight", image.height()}});
    return true;
}

void ConnectionHandler::editChat(int id, const QString &text)
{
    m_connection.sendCommand(QStringLiteral("chatedit"), {{"id", id}, {"text", text.trimmed()}}, [this](const CommandResult &r) {
        if (!r.ok())
            emit chatSendResult(false, r.error.isEmpty() ? r.returnCode : r.error);
    });
}

void ConnectionHandler::deleteChat(int id)
{
    m_connection.sendCommand(QStringLiteral("chatdelete"), {{"id", id}}, [this](const CommandResult &r) {
        if (!r.ok())
            emit chatSendResult(false, r.error.isEmpty() ? r.returnCode : r.error);
    });
}

void ConnectionHandler::pinChat(int id, bool pinned)
{
    m_connection.sendCommand(QStringLiteral("chatpin"), {{"id", id}, {"pinned", pinned}}, [this](const CommandResult &r) {
        if (!r.ok())
            emit chatSendResult(false, r.error.isEmpty() ? r.returnCode : r.error);
    });
}

void ConnectionHandler::loadChatImage(int id)
{
    if (!m_chat.markImageLoading(id))
        return;
    m_connection.sendCommand(QStringLiteral("chatimage"), {{"id", id}}, [this, id](const CommandResult &r) {
        const QString image = r.data.value("image").toString();
        if (r.ok() && image.startsWith(QLatin1String("data:image/")))
            m_chat.setImage(id, image);
        else if (r.returnCode == QLatin1String("disconnected") || r.returnCode == QLatin1String("timeout"))
            m_chat.retryImage(id); // queda no meio: não é imagem expirada
        else
            m_chat.setImageExpired(id);
    });
}

QVariantMap ConnectionHandler::clientCard(int clid) const
{
    const ClientInfo *c = client(clid);
    if (!c)
        return {};
    return {{"clid", c->clid}, {"nickname", c->nickname}, {"name", c->shownName()}, {"uid", c->uid}, {"identity", c->identity},
            {"me", c->clid == m_ownClid}, {"pingMs", c->pingMs}, {"avatar", c->shownAvatar()}, {"description", c->description},
            {"color", c->shownColor()}, {"mediaTag", c->mediaTag}, {"guestBanner", c->guestBanner}, {"guestAvatar", c->guestAvatar}};
}

QVariantMap ConnectionHandler::ownProfile() const
{
    const ClientInfo *c = client(m_ownClid);
    if (!c)
        return {};
    return {{"nickname", c->nickname}, {"hasProfile", c->hasProfile}, {"displayName", c->displayName},
            {"color", c->color}, {"description", c->description}, {"avatar", c->avatar},
            {"clid", c->clid}, {"mediaTag", c->mediaTag}, {"guestBanner", c->guestBanner}, {"guestAvatar", c->guestAvatar}};
}

int ConnectionHandler::ownChannel() const
{
    const auto it = m_clients.find(m_ownClid);
    return it != m_clients.end() ? it->cid : 0;
}

const StreamInfo *ConnectionHandler::stream(const QString &id) const
{
    const auto it = m_streams.find(id);
    return it != m_streams.end() ? &it.value() : nullptr;
}

QList<StreamInfo> ConnectionHandler::streamsInChannel(int cid) const
{
    QList<StreamInfo> out;
    for (const StreamInfo &s : m_streams)
        if (s.cid == cid)
            out.append(s);
    std::sort(out.begin(), out.end(), [](const StreamInfo &a, const StreamInfo &b) { return a.created < b.created; });
    return out;
}

const ClientInfo *ConnectionHandler::client(int clid) const
{
    const auto it = m_clients.find(clid);
    return it != m_clients.end() ? &it.value() : nullptr;
}

double ConnectionHandler::clientPing(int clid) const
{
    const ClientInfo *c = client(clid);
    return c ? double(c->pingMs) : -1;
}

QVariantList ConnectionHandler::buildTree() const
{
    QList<ChannelInfo> channels = m_channels.values();
    std::sort(channels.begin(), channels.end(), [](const auto &a, const auto &b) { return a.order < b.order; });
    const int own = ownChannel();
    QVariantList out;
    for (const ChannelInfo &ch : channels) {
        QList<ClientInfo> clients;
        for (const ClientInfo &c : m_clients)
            if (c.cid == ch.cid)
                clients.append(c);
        std::sort(clients.begin(), clients.end(), [](const auto &a, const auto &b) {
            return a.shownName().localeAwareCompare(b.shownName()) < 0;
        });
        QVariantList clientList;
        int streamCount = 0;
        for (const ClientInfo &c : clients) {
            QVariantList streams;
            for (const StreamInfo &s : m_streams)
                if (s.ownerClid == c.clid) {
                    QVariantMap stream = streamToVariant(s);
                    stream.remove(QStringLiteral("thumbnail")); // muda a cada 10 s e a árvore não usa
                    streams.append(stream);
                }
            streamCount += streams.size();
            clientList.append(QVariantMap{{"clid", c.clid}, {"nickname", c.nickname}, {"name", c.shownName()}, {"uid", c.uid}, {"identity", c.identity},
                                          {"me", c.clid == m_ownClid}, {"streams", streams},
                                          {"avatar", c.shownAvatar()}, {"description", c.description}, {"color", c.shownColor()},
                                          {"mediaTag", c.mediaTag}, {"guestBanner", c.guestBanner}, {"guestAvatar", c.guestAvatar}});
        }
        out.append(QVariantMap{{"cid", ch.cid}, {"name", ch.name}, {"description", ch.description},
                               {"current", ch.cid == own}, {"streamCount", streamCount}, {"clients", clientList}});
    }
    return out;
}

void ConnectionHandler::onNotification(const QString &cmd, const QJsonObject &args)
{
    if (cmd == "cloudview") { applyView(args); return; }
    if (cmd == "cloudconnection") { m_reconnecting = args.value("reconnecting").toBool(); emit changed(); return; }
    if (cmd == "notifyclientlatency") {
        const int clid = args.value("clid").toInt();
        if (m_clients.contains(clid)) {
            m_clients[clid].pingMs = args.value("pingMs").isDouble() ? args.value("pingMs").toDouble() : -1;
            emit changed();
        }
        return;
    }
    if (cmd == QLatin1String("notifyserverupdated")) {
        // O painel ligou/desligou uma função: o chat aparece ou some na hora.
        const bool hadChat = hasTextChat();
        m_capabilities.clear();
        for (const QJsonValue &v : args.value("server").toObject().value("capabilityExtensions").toArray())
            m_capabilities.append(v.toString());
        if (hasTextChat() && !hadChat)
            loadChatHistory();
        else if (!hasTextChat())
            m_chat.clear();
        emit capabilitiesChanged();
        return;
    }
    if (cmd == QLatin1String("notifychatupdated")) {
        m_chat.update(args.value("message").toObject());
        return;
    }
    if (cmd == QLatin1String("notifychatdeleted")) {
        m_chat.remove(args.value("id").toInt());
        return;
    }
    if (cmd == QLatin1String("notifychatmessage")) {
        const QJsonObject m = args.value("message").toObject();
        if (m_chat.append(m) && m.value("clid").toInt() != m_ownClid)
            emit chatMessageReceived(m.value("clid").toInt(), m.value("name").toString(), m.value("text").toString());
        return;
    }
    if (cmd == QLatin1String("notifycliententerview") || cmd == QLatin1String("notifyclientupdated")) {
        const ClientInfo c = clientFromJson(args.value("client").toObject());
        m_clients.insert(c.clid, c);
        emit changed();
    } else if (cmd == QLatin1String("notifyclientleftview")) {
        m_clients.remove(args.value("clid").toInt());
        emit changed();
    } else if (cmd == QLatin1String("notifyclientmoved")) {
        const int clid = args.value("clid").toInt();
        const int cid = args.value("cid").toInt();
        if (m_clients.contains(clid))
            m_clients[clid].cid = cid;
        emit changed();
        if (clid == m_ownClid)
            emit ownChannelChanged(cid);
    } else if (cmd == QLatin1String("notifystreamstarted")) {
        const StreamInfo s = StreamInfo::fromJson(args.value("stream").toObject());
        m_streams.insert(s.id, s);
        emit streamAdded(s.id);
        emit changed();
    } else if (cmd == QLatin1String("notifystreamupdated")) {
        StreamInfo s = StreamInfo::fromJson(args.value("stream").toObject());
        const auto prev = m_streams.find(s.id);
        // a miniatura chega por notificação própria; preserve-a
        if (prev != m_streams.end() && s.thumbnail.isEmpty() && s.access == prev->access)
            s.thumbnail = prev->thumbnail;
        m_streams.insert(s.id, s);
        emit streamUpdated(s.id);
        emit changed();
    } else if (cmd == QLatin1String("notifystreamthumbnail")) {
        const QString id = args.value("streamIdentifier").toString();
        if (m_streams.contains(id)) {
            m_streams[id].thumbnail = args.value("thumbnail").toString();
            emit streamUpdated(id);
        }
    } else if (cmd == QLatin1String("notifystreamstopped")) {
        const QString id = args.value("streamIdentifier").toString();
        if (m_streams.remove(id))
            emit streamRemoved(id, args.value("reason").toInt());
        emit changed();
    }
}

void ConnectionHandler::reset()
{
    m_reconnecting = false;
    m_loggedIn = false;
    m_ownClid = 0;
    m_channels.clear();
    m_clients.clear();
    m_streams.clear();
    m_chat.clear();
    m_capabilities.clear();
    emit capabilitiesChanged();
    emit connectionChanged();
    emit changed();
}

} // namespace openspeak
