#pragma once
// Captura de janela sem a borda amarela do Windows.Graphics.Capture (Windows 10 não
// permite desligá-la). Híbrido, como o CroppingWindowCapturer do WebRTC:
//  A) janela sem nada por cima: duplicação da tela (DXGI) recortada na GPU;
//  B) janela coberta: PrintWindow(PW_RENDERFULLCONTENT);
// Jogos que ficam pretos nos dois (alguns D3D) usam a captura alternativa (QWindowCapture,
// com borda), que é só escolha manual nas opções avançadas da transmissão.
// Também captura um monitor inteiro (forMonitor), pelo mesmo caminho A: é o que põe o
// cursor na transmissão de tela, que o QScreenCapture não inclui.

#include <QObject>
#include <QThread>
#include <QVideoFrame>

#include <atomic>
#include <memory>

class QScreen;
class QTimer;

namespace openspeak {

class WindowGrabber : public QObject {
    Q_OBJECT
public:
    WindowGrabber(quintptr hwnd, int targetFps, QObject *parent = nullptr);
    ~WindowGrabber() override;
    /// Captura o monitor (HMONITOR) inteiro. Sem quadro em ~2 s: fallbackRequested.
    static std::unique_ptr<WindowGrabber> forMonitor(quintptr monitor, int targetFps);
    /// HMONITOR da tela, ou 0 se não houver.
    static quintptr monitorForScreen(const QScreen *screen);

    void start();
    void stop();
    void setFps(int fps);

signals:
    void frameReady(const QVideoFrame &frame);
    /// Método em uso, para as informações da transmissão ("Duplicação de tela (DXGI)"...).
    void methodChanged(const QString &method);
    void windowClosed();
    /// Só monitor: sem quadro em ~2 s ou monitor desconectado (já parou; o VideoSource volta para o QScreenCapture).
    void fallbackRequested();

private:
    struct Impl;
    void tick();
    void tickMonitor();

    QThread m_thread;
    QObject *m_context = nullptr; // vive na m_thread
    QTimer *m_timer = nullptr;    // idem
    std::unique_ptr<Impl> m_impl; // usado só na m_thread
    std::atomic<int> m_fps;
};

} // namespace openspeak
