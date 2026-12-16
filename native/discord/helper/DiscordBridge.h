#pragma once
// Ponte entre o plugin do Sunbird (pela DLL, em linhas JSON no stdin/stdout) e o
// motor do OpenSpeak. Uma sala do servidor por canal de voz do Discord
// (DISCORD_ROOMS); a transmissão é privada e aceita só quem está no canal de voz.
//
// Comandos (stdin), um objeto JSON por linha, campo `cmd`:
//   hello   {server, userId, nickname}
//   room    {room: "<servidor>:<canal>" | "", members: [userId]}
//   members {members: [userId]}
//   sources                              -> evento `sources`
//   golive  {source, quality, audio}     source = chave de `sources`
//   stoplive
//   watch   {stream} / unwatch
//   owner   {hwnd}                       janela do Discord (o player e o painel ficam sobre ela)
//   panel   {show?: bool}                janela do OpenSpeak (telas e janelas com prévia,
//                                        qualidade, som, transmitir e assistir); sem `show`, alterna
//   quit
// Eventos (stdout), campo `ev`: state, sources, error.

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

class QVideoSink;

namespace openspeak {

class ConnectionHandler;
class ScreenshareManager;
class Settings;
class PlayerController;
class PanelController;

class DiscordBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString watching READ watching NOTIFY watchingChanged)
    Q_PROPERTY(QString watchingTitle READ watchingTitle NOTIFY statusChanged)
    Q_PROPERTY(QString watchingStatus READ watchingStatus NOTIFY statusChanged)
    /// Volume da transmissão assistida, como no app: 1 = 100%, até MaxVolume (500%).
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(double maxVolume READ maxVolume CONSTANT)
    /// O último evento `state` (o mesmo que vai ao plugin), para o painel.
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    /// Escolhas do painel, guardadas entre aberturas: "720p30", "1080p30" ou "1080p60".
    Q_PROPERTY(QString quality READ quality WRITE setQuality NOTIFY optionsChanged)
    Q_PROPERTY(bool audio READ audio WRITE setAudio NOTIFY optionsChanged)
    /// Último erro mostrado (some sozinho no painel).
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
public:
    DiscordBridge(ConnectionHandler *handler, ScreenshareManager *share, Settings *settings, QObject *parent = nullptr);

    void setPlayer(PlayerController *player) { m_player = player; }
    void setPanel(PanelController *panel) { m_panel = panel; }
    /// Uma linha recebida do plugin (thread principal).
    void handleLine(const QByteArray &line);

    QString watching() const { return m_watching; }
    QString watchingTitle() const;
    /// "connecting", "playing", "reconnecting", "error" ou vazio.
    QString watchingStatus() const;

    double volume() const { return m_volume; }
    void setVolume(double volume);
    static double maxVolume() { return 5.0; }

    QVariantMap state() const { return m_state; }
    QString quality() const { return m_quality; }
    void setQuality(const QString &quality);
    bool audio() const { return m_audio; }
    void setAudio(bool audio);
    QString notice() const { return m_notice; }

    /// Telas (type 2) ou janelas (type 3) que dá para capturar, como no app.
    Q_INVOKABLE QVariantList sources(int type) const;
    /// Transmite a fonte (de `sources`) com a qualidade e o som escolhidos.
    Q_INVOKABLE void goLiveWith(const QVariantMap &source);
    Q_INVOKABLE void stopLive();
    Q_INVOKABLE void watch(const QString &id);
    Q_INVOKABLE void unwatch();
    Q_INVOKABLE void clearNotice();
    /// Erro para o plugin e o painel.
    Q_INVOKABLE void reportError(const QString &text) { emitError(text); }

    Q_INVOKABLE void attachVideo(QVideoSink *sink);
    Q_INVOKABLE void detachVideo(QVideoSink *sink);
    /// O ✕ do player: para de assistir.
    Q_INVOKABLE void closePlayer();

signals:
    void watchingChanged();
    void statusChanged();
    void volumeChanged();
    void stateChanged();
    void optionsChanged();
    void noticeChanged();
    void quitRequested();

private:
    void emitEvent(const QJsonObject &event);
    void emitError(const QString &keyOrText);
    void scheduleState();
    void sendState();
    void applyRoom();
    void applyMembers(const QJsonArray &members);
    void listSources();
    void goLive(const QJsonObject &args);
    void startLive(const QVariantMap &source, const QString &qualityId, bool audio);
    /// A conexão anterior terminou de fechar: segue para a sala pedida.
    void closed();
    void refreshVideo();
    void resolvePendingJoins();
    static QString translate(const QString &key);

    ConnectionHandler *m_handler;
    ScreenshareManager *m_share;
    Settings *m_settings;
    PlayerController *m_player = nullptr;
    PanelController *m_panel = nullptr;

    QString m_server;
    QString m_userId;
    QString m_nickname;
    QString m_room;          // "<servidor>:<canal>" do Discord; vazio = fora de voz
    QString m_connectedRoom; // sala da conexão atual
    QStringList m_members;   // ids do Discord no canal de voz
    QString m_lastError;
    bool m_connecting = false;
    // Fechando a conexão da sala anterior: o fim dela chega depois (sinal assíncrono) e
    // não pode ser confundido com uma queda da conexão nova.
    bool m_closing = false;
    QTimer m_closeTimeout;

    QHash<QString, QVariantMap> m_sources; // chave -> fonte do motor (da última listagem)
    QString m_watching;
    QVariantMap m_state;
    QString m_quality;
    bool m_audio = true;
    QString m_notice;
    double m_volume = 1.0; // guardado entre aberturas (QSettings, grupo do perfil "discord")
    QList<QVideoSink *> m_sinks;

    struct PendingJoin {
        QString stream;
        int clid = 0;
        qint64 deadline = 0;
    };
    QList<PendingJoin> m_pendingJoins; // fora do canal (ainda): espera a lista atualizar
    QTimer m_pendingTimer;
    QTimer m_stateTimer;
    QTimer m_reconnectTimer;
};

} // namespace openspeak
