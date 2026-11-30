#include "ChatModel.h"

#include "Protocol.h"

#include <QDateTime>

namespace openspeak {

namespace {
constexpr qint64 BlockGapMs = 7 * 60 * 1000;

qint64 timeOf(const QJsonObject &m) { return qint64(m.value("time").toDouble()); }
QDate dayOf(const QJsonObject &m) { return QDateTime::fromMSecsSinceEpoch(timeOf(m)).date(); }
} // namespace

QHash<int, QByteArray> ChatModel::roleNames() const
{
    return {
        {IdRole, "messageId"}, {ClidRole, "clid"}, {NicknameRole, "nickname"}, {NameRole, "name"},
        {ColorRole, "nameColor"}, {TimeRole, "time"}, {TextRole, "text"}, {ImageTypeRole, "imageType"},
        {ImageWidthRole, "imageWidth"}, {ImageHeightRole, "imageHeight"}, {ImageSourceRole, "imageSource"},
        {ImageStateRole, "imageState"}, {HeaderRole, "header"}, {NewDayRole, "newDay"},
    };
}

QVariant ChatModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    const QJsonObject image = r.message.value("image").toObject();
    switch (role) {
    case IdRole: return r.message.value("id").toInt();
    case ClidRole: return r.message.value("clid").toInt();
    case NicknameRole: return r.message.value("nickname").toString();
    case NameRole: return r.message.value("name").toString();
    case ColorRole: return r.message.value("color").toString();
    case TimeRole: return r.message.value("time").toDouble();
    case TextRole: return r.message.value("text").toString();
    case ImageTypeRole: return image.value("type").toString();
    case ImageWidthRole: return image.value("width").toInt();
    case ImageHeightRole: return image.value("height").toInt();
    case ImageSourceRole: return r.image;
    case ImageStateRole: return r.imageState;
    case HeaderRole: return startsBlock(index.row());
    case NewDayRole: return startsDay(index.row());
    }
    return {};
}

void ChatModel::reset(const QList<QJsonObject> &messages)
{
    // Reconexão traz o histórico de novo: as imagens já baixadas continuam.
    // A chave inclui a hora: o servidor reiniciado recomeça os ids.
    const auto key = [](const QJsonObject &m) { return QStringLiteral("%1@%2").arg(m.value("id").toInt()).arg(qint64(m.value("time").toDouble())); };
    QHash<QString, QString> images;
    for (const Row &r : std::as_const(m_rows))
        if (r.imageState == QLatin1String("ready"))
            images.insert(key(r.message), r.image);
    beginResetModel();
    m_rows.clear();
    for (const QJsonObject &m : messages) {
        const QString image = images.value(key(m));
        m_rows.append({m, image, image.isEmpty() ? QString() : QStringLiteral("ready")});
    }
    endResetModel();
    emit countChanged();
}

bool ChatModel::append(const QJsonObject &message)
{
    const int id = message.value("id").toInt();
    if (indexOf(id) >= 0)
        return false;
    // O servidor manda em ordem; uma mensagem fora de ordem (reconexão) vai para o fim mesmo.
    beginInsertRows({}, int(m_rows.size()), int(m_rows.size()));
    m_rows.append({message, {}, {}});
    endInsertRows();
    // O histórico do servidor tem um teto: corta as mais antigas aqui também.
    if (m_rows.size() > ChatHistoryMax) {
        beginRemoveRows({}, 0, 0);
        m_rows.removeFirst();
        endRemoveRows();
        emit dataChanged(index(0), index(0), {HeaderRole, NewDayRole}); // virou a primeira
    }
    emit countChanged();
    return true;
}

bool ChatModel::markImageLoading(int id)
{
    const int row = indexOf(id);
    if (row < 0 || !m_rows[row].imageState.isEmpty() || !m_rows[row].message.value("image").isObject())
        return false;
    m_rows[row].imageState = QStringLiteral("loading");
    emit dataChanged(index(row), index(row), {ImageStateRole});
    return true;
}

void ChatModel::setImage(int id, const QString &dataUrl)
{
    const int row = indexOf(id);
    if (row < 0)
        return;
    m_rows[row].image = dataUrl;
    m_rows[row].imageState = QStringLiteral("ready");
    emit dataChanged(index(row), index(row), {ImageSourceRole, ImageStateRole});
}

void ChatModel::setImageExpired(int id)
{
    const int row = indexOf(id);
    if (row < 0)
        return;
    m_rows[row].imageState = QStringLiteral("expired");
    emit dataChanged(index(row), index(row), {ImageStateRole});
}

int ChatModel::indexOf(int id) const
{
    // As novas ficam no fim, onde quase toda busca termina.
    for (int i = int(m_rows.size()) - 1; i >= 0; --i)
        if (m_rows.at(i).message.value("id").toInt() == id)
            return i;
    return -1;
}

bool ChatModel::startsBlock(int row) const
{
    if (row == 0 || startsDay(row))
        return true;
    const QJsonObject &a = m_rows.at(row - 1).message;
    const QJsonObject &b = m_rows.at(row).message;
    return a.value("clid").toInt() != b.value("clid").toInt() || a.value("name").toString() != b.value("name").toString()
        || timeOf(b) - timeOf(a) > BlockGapMs;
}

bool ChatModel::startsDay(int row) const
{
    return row == 0 || dayOf(m_rows.at(row - 1).message) != dayOf(m_rows.at(row).message);
}

} // namespace openspeak
