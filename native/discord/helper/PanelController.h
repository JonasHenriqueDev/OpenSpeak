#pragma once
// Painel do OpenSpeak no Discord, como um modal do próprio Discord: uma janela sem borda
// e transparente, "possuída" pela janela do Discord (fica por cima dele e some quando ele
// minimiza), que cobre exatamente a área dele e acompanha quando ele é movido ou
// redimensionado. O Panel.qml desenha o fundo escurecido e o cartão no centro: telas e
// janelas com prévia, qualidade, som, a transmissão própria e as dos outros no canal.
// Clicar no fundo, Esc ou ✕ fecha e devolve o foco ao Discord.

#include <QObject>
#include <QTimer>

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

    /// Abre quando o botão esquerdo do mouse for solto: o Sunbird chama o onPress do botão
    /// ao apertar, e os botões do Discord agem ao soltar.
    Q_INVOKABLE void showPanel();
    /// `returnFocus`: devolve o primeiro plano ao Discord (só quando o usuário fechou).
    Q_INVOKABLE void hidePanel(bool returnFocus = true);

signals:
    void shownChanged();

private:
    void ensureView();
    void applyOwner();
    void reveal();
    void place();
    void follow();

    DiscordBridge *m_bridge;
    ScreenshareManager *m_share;
    SourceThumbnails *m_thumbnails;
    QQuickView *m_view = nullptr;
    quintptr m_owner = 0;
    bool m_shown = false;
    QTimer m_waitRelease; // espera o botão do mouse soltar antes de abrir
    int m_waitedMs = 0;
    QTimer m_follow;      // acompanha a janela do Discord
    int m_ownerRect[4] = {};
};

} // namespace openspeak
