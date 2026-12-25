#pragma once
// Mensagens do chat de texto do servidor (TEXT_CHAT), para a lista da QML.
// As imagens chegam à parte (`chatimage`) quando a linha pede, e ficam guardadas
// aqui como data URL.

#include <QAbstractListModel>
#include <QJsonObject>
#include <QList>
#include <QVariantList>

namespace openspeak {

class ChatModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// Mensagens fixadas, da mais nova para a mais antiga (painel "Fixadas" do chat).
    Q_PROPERTY(QVariantList pinned READ pinned NOTIFY pinnedChanged)
public:
    enum Role {
        IdRole = Qt::UserRole + 1, ClidRole, NicknameRole, NameRole, ColorRole, TimeRole, TextRole,
        ImageTypeRole, ImageWidthRole, ImageHeightRole, ImageSourceRole, ImageStateRole,
        /// Começa um bloco novo (outro autor, mais de 7 min depois ou outro dia), como no Discord.
        HeaderRole,
        /// Primeira mensagem de um dia diferente do da anterior: mostra o divisor com a data.
        NewDayRole,
        UidRole, EditedRole, PinnedRole, PinnedByRole,
    };

    explicit ChatModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }

    /// Troca tudo (histórico do servidor).
    void reset(const QList<QJsonObject> &messages);
    /// Acrescenta no fim; ignora um id que já está na lista. Devolve se entrou.
    bool append(const QJsonObject &message);
    void clear() { reset({}); }

    /// A linha precisa da imagem: devolve true se ainda não pediu (então peça ao servidor).
    bool markImageLoading(int id);
    void setImage(int id, const QString &dataUrl);
    void setImageExpired(int id);
    void retryImage(int id); // volta a poder ser pedida
    /// Mensagem editada ou fixada/desafixada.
    void update(const QJsonObject &message);
    void remove(int id);
    QVariantList pinned() const;
    /// Linha da mensagem (para rolar até ela); -1 se não está na lista.
    Q_INVOKABLE int rowOf(int id) const { return indexOf(id); }

signals:
    void countChanged();
    void pinnedChanged();

private:
    struct Row {
        QJsonObject message;
        QString image;       // data URL quando chegar
        QString imageState;  // "", "loading", "ready", "expired"
    };
    int indexOf(int id) const;
    bool startsBlock(int row) const;
    bool startsDay(int row) const;

    QList<Row> m_rows;
};

} // namespace openspeak
