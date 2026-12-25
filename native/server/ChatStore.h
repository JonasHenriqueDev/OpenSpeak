#pragma once
// Mensagens do chat de texto (TEXT_CHAT): histórico, teto, expiração das imagens e,
// com uma pasta definida, gravação em disco (sobrevive ao servidor reiniciar).
//   <pasta>/chat.json        mensagens (sem as imagens), próximo id e a última ação do painel aplicada
//   <pasta>/images/<id>.txt  data URL de cada imagem

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <deque>

namespace openspeak {

class ChatStore {
public:
    struct Entry {
        QJsonObject message; // o que vai para os clientes (sem a imagem)
        QByteArray image;    // data URL (ASCII); vazia = sem imagem ou já expirada
    };

    /// Lê a pasta (se houver) e passa a gravar nela. Vazia = só na memória.
    void setDir(const QString &dir);

    /// Guarda uma mensagem nova (o id é dado aqui) e devolve como ficou.
    QJsonObject add(QJsonObject message, const QByteArray &image);
    const Entry *find(int id) const;
    /// Troca a mensagem (texto editado, fixada); o id não muda.
    void update(int id, const QJsonObject &message);
    bool remove(int id);

    QJsonArray messages() const;
    int pinnedCount() const;
    /// Última ação do painel já aplicada (o arquivo de moderação guarda as recentes).
    qint64 moderationSeq() const { return m_moderationSeq; }
    void setModerationSeq(qint64 seq);

private:
    Entry *findMutable(int id);
    void trim();
    void save() const;
    void writeImage(int id, const QByteArray &image) const;
    void dropImage(Entry &entry);
    void removeOrphanImages() const;
    QString imagePath(int id) const;

    QString m_dir;
    std::deque<Entry> m_entries;
    qint64 m_imageBytes = 0;
    int m_nextId = 1;
    qint64 m_moderationSeq = 0;
};

} // namespace openspeak
