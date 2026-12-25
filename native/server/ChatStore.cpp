#include "ChatStore.h"

#include "Protocol.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>

namespace openspeak {

void ChatStore::setDir(const QString &dir)
{
    m_dir = dir;
    m_entries.clear();
    m_imageBytes = 0;
    m_nextId = 1;
    m_moderationSeq = 0;
    if (m_dir.isEmpty())
        return;
    QDir().mkpath(QDir(m_dir).filePath(QStringLiteral("images")));
    const QString path = QDir(m_dir).filePath(QStringLiteral("chat.json"));
    QFile file(path);
    if (!file.exists())
        return; // primeira vez
    QJsonParseError error{};
    const QJsonDocument doc = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &error) : QJsonDocument();
    file.close();
    if (!doc.isObject()) {
        // Ilegível: guarda de lado em vez de sobrescrever com um chat vazio na próxima mensagem.
        const QString backup = path + QStringLiteral(".ilegivel-%1").arg(QDateTime::currentMSecsSinceEpoch());
        QFile::rename(path, backup);
        qWarning().noquote() << "chat: não foi possível ler" << path << "(" << error.errorString() << "); guardado em" << backup;
        return;
    }
    const QJsonObject json = doc.object();
    m_nextId = std::max(1, json.value("nextId").toInt(1));
    m_moderationSeq = qint64(json.value("moderationSeq").toDouble());
    for (const QJsonValue &v : json.value("messages").toArray()) {
        const QJsonObject message = v.toObject();
        const int id = message.value("id").toInt();
        if (id <= 0)
            continue;
        Entry entry{message, {}};
        if (message.value("image").isObject()) {
            QFile image(imagePath(id));
            if (image.open(QIODevice::ReadOnly))
                entry.image = image.readAll();
        }
        m_imageBytes += entry.image.size();
        m_nextId = std::max(m_nextId, id + 1);
        m_entries.push_back(std::move(entry));
    }
    trim();
    removeOrphanImages();
}

// Queda entre gravar a imagem e a lista: o arquivo ficaria no disco para sempre.
void ChatStore::removeOrphanImages() const
{
    QDir images(QDir(m_dir).filePath(QStringLiteral("images")));
    for (const QString &name : images.entryList({QStringLiteral("*.txt")}, QDir::Files)) {
        bool ok = false;
        const int id = name.chopped(4).toInt(&ok);
        if (!ok)
            continue;
        const Entry *entry = find(id);
        if (!entry || entry->image.isEmpty())
            images.remove(name);
    }
}

QJsonObject ChatStore::add(QJsonObject message, const QByteArray &image)
{
    const int id = m_nextId++;
    message["id"] = id;
    m_entries.push_back({message, image});
    m_imageBytes += image.size();
    writeImage(id, image);
    trim();
    save();
    return message;
}

const ChatStore::Entry *ChatStore::find(int id) const
{
    for (auto it = m_entries.rbegin(); it != m_entries.rend(); ++it)
        if (it->message.value("id").toInt() == id)
            return &*it;
    return nullptr;
}

ChatStore::Entry *ChatStore::findMutable(int id) { return const_cast<Entry *>(std::as_const(*this).find(id)); }

void ChatStore::update(int id, const QJsonObject &message)
{
    if (Entry *entry = findMutable(id)) {
        entry->message = message;
        entry->message["id"] = id;
        save();
    }
}

bool ChatStore::remove(int id)
{
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->message.value("id").toInt() != id)
            continue;
        dropImage(*it);
        m_entries.erase(it);
        save();
        return true;
    }
    return false;
}

QJsonArray ChatStore::messages() const
{
    QJsonArray out;
    for (const Entry &e : m_entries)
        out.append(e.message);
    return out;
}

int ChatStore::pinnedCount() const
{
    int n = 0;
    for (const Entry &e : m_entries)
        n += e.message.value("pinned").toBool() ? 1 : 0;
    return n;
}

void ChatStore::setModerationSeq(qint64 seq)
{
    if (seq == m_moderationSeq)
        return;
    m_moderationSeq = seq;
    save();
}

// Mensagens fixadas nunca saem pelo teto nem perdem a imagem.
void ChatStore::trim()
{
    for (Entry &e : m_entries) {
        if (m_imageBytes <= ChatImageStoreBytes)
            break;
        if (!e.message.value("pinned").toBool())
            dropImage(e); // a imagem expira antes da mensagem: o texto é leve, a imagem não
    }
    qsizetype unpinned = 0;
    for (const Entry &e : m_entries)
        unpinned += e.message.value("pinned").toBool() ? 0 : 1;
    for (auto it = m_entries.begin(); unpinned > ChatHistoryMax && it != m_entries.end();) {
        if (it->message.value("pinned").toBool()) {
            ++it;
            continue;
        }
        dropImage(*it);
        it = m_entries.erase(it);
        --unpinned;
    }
}

void ChatStore::save() const
{
    if (m_dir.isEmpty())
        return;
    QSaveFile file(QDir(m_dir).filePath(QStringLiteral("chat.json")));
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning().noquote() << "chat: não foi possível gravar" << file.fileName();
        return;
    }
    const QJsonObject json{{"version", 1}, {"nextId", m_nextId}, {"moderationSeq", double(m_moderationSeq)},
                           {"messages", messages()}};
    file.write(QJsonDocument(json).toJson(QJsonDocument::Compact));
    if (!file.commit())
        qWarning().noquote() << "chat: não foi possível gravar" << file.fileName();
}

void ChatStore::writeImage(int id, const QByteArray &image) const
{
    if (m_dir.isEmpty() || image.isEmpty())
        return;
    QSaveFile file(imagePath(id));
    if (!file.open(QIODevice::WriteOnly) || file.write(image) != image.size() || !file.commit())
        qWarning().noquote() << "chat: não foi possível gravar a imagem" << imagePath(id);
}

void ChatStore::dropImage(Entry &entry)
{
    if (entry.image.isEmpty())
        return;
    m_imageBytes -= entry.image.size();
    entry.image.clear();
    if (!m_dir.isEmpty())
        QFile::remove(imagePath(entry.message.value("id").toInt()));
}

QString ChatStore::imagePath(int id) const { return QDir(m_dir).filePath(QStringLiteral("images/%1.txt").arg(id)); }

} // namespace openspeak
