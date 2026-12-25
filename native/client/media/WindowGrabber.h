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
#include <QVideoFrame>

#include <memory>

class QScreen;
class QThread;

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
    /// Depois de voltar não sai mais nenhum sinal. Não espera uma captura presa: o PrintWindow
    /// só retorna quando a janela capturada responde, e ela pode estar travada (ou ser nossa).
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
    struct Link;
    class Worker;

    QThread *m_thread = nullptr;  // apaga a si mesma ao terminar, junto com o Worker
    std::shared_ptr<Link> m_link; // por onde o Worker emite; cortado no stop()
    std::unique_ptr<Impl> m_impl; // passa para o Worker no start()
    int m_fps;
};

} // namespace openspeak
