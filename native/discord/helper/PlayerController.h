#pragma once
// Player da transmissão assistida: janela sem borda posicionada sobre a janela do
// Discord, "dona" dela no Windows (fica por cima do Discord, some quando ele é
// minimizado). A posição é guardada em frações da área do Discord, então
// acompanha quando ele é movido ou redimensionado. Duplo clique preenche a janela.

#include <QObject>
#include <QRectF>
#include <QTimer>

class QQuickView;

namespace openspeak {

class DiscordBridge;

class PlayerController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool filling READ filling NOTIFY fillingChanged)
public:
    explicit PlayerController(DiscordBridge *bridge, QObject *parent = nullptr);
    ~PlayerController() override;

    void setOwner(quintptr hwnd);
    void showPlayer();
    void hidePlayer();
    bool filling() const { return m_fill; }

    Q_INVOKABLE void startMove();
    /// `edges`: Qt::Edges (direita e baixo pelo canto da QML).
    Q_INVOKABLE void startResize(int edges);
    Q_INVOKABLE void toggleFill();

signals:
    void fillingChanged();

private:
    void ensureView();
    void applyOwner();
    void follow();
    void place();

    DiscordBridge *m_bridge;
    QQuickView *m_view = nullptr;
    quintptr m_owner = 0;
    QTimer m_follow;
    QRectF m_frac{0.19, 0.16, 0.62, 0.62}; // em frações da área do Discord
    bool m_fill = false;
    bool m_visible = false;
    // Último retângulo do Discord e do player (pixels físicos), para notar mudanças.
    int m_ownerRect[4] = {};
    int m_playerRect[4] = {};
};

} // namespace openspeak
