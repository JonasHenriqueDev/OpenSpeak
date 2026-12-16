#pragma once
// Painel do OpenSpeak no Discord: janela sem borda, "possuída" pela janela do Discord
// (fica por cima dele e some quando ele minimiza), aberta no centro dele pelo botão
// Transmitir do plugin. Mostra as telas e janelas com prévia, a qualidade, o som, a
// transmissão própria e as dos outros no canal de voz (Panel.qml).

#include <QObject>

class QQuickView;

namespace openspeak {

class DiscordBridge;
class ScreenshareManager;
class SourceThumbnails;

class PanelController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ isShown NOTIFY shownChanged)
public:
    PanelController(DiscordBridge *bridge, ScreenshareManager *share, QObject *parent = nullptr);
    ~PanelController() override;

    void setOwner(quintptr hwnd);
    bool isShown() const { return m_shown; }

    Q_INVOKABLE void showPanel();
    Q_INVOKABLE void hidePanel();
    /// Arrastar pela barra de cima.
    Q_INVOKABLE void startMove();

signals:
    void shownChanged();

private:
    void ensureView();
    void applyOwner();
    void center();

    DiscordBridge *m_bridge;
    ScreenshareManager *m_share;
    SourceThumbnails *m_thumbnails;
    QQuickView *m_view = nullptr;
    quintptr m_owner = 0;
    bool m_shown = false;
};

} // namespace openspeak
