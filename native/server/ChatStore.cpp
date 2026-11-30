#include "ChatStore.h"

#include "Protocol.h"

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
    QFile file(QDir(m_dir).filePath(QStringLiteral("chat.json")));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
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
    if (!file.open(QIODevice::WriteOnly))
        return;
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
    if (file.open(QIODevice::WriteOnly)) {
        file.write(image);
        file.commit();
    }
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
