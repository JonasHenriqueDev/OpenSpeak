#include "WindowGrabber.h"

#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QScreen>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <windows.h>

#include <future>
#include <thread>

using namespace openspeak;

namespace {

class SolidWindow : public QRasterWindow {
public:
    explicit SolidWindow(QColor color) : m_color(color) {}

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(QRect(QPoint(), size()), m_color); }

private:
    QColor m_color;
};

// Espera um quadro e devolve a cor do centro.
QColor centerOfNextFrame(WindowGrabber &grabber)
{
    QSignalSpy spy(&grabber, &WindowGrabber::frameReady);
    spy.clear();
    if (!spy.wait(3000) && spy.isEmpty())
        return {};
    // Descarta quadros antigos: usa o mais recente.
    QTest::qWait(300);
    const auto frame = spy.last().first().value<QVideoFrame>();
    const QImage img = frame.toImage();
    return img.isNull() ? QColor() : img.pixelColor(img.width() / 2, img.height() / 2);
}

bool similar(QColor a, QColor b) { return qAbs(a.red() - b.red()) < 16 && qAbs(a.green() - b.green()) < 16 && qAbs(a.blue() - b.blue()) < 16; }

// Sem mouse (máquina do GitHub Actions) o Windows não mostra cursor, e não há o que capturar.
bool cursorShowing()
{
    CURSORINFO ci{sizeof(ci)};
    return GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor;
}

} // namespace

class TestWindowGrabber : public QObject {
    Q_OBJECT
private slots:
    // Sem o HMONITOR a transmissão cai no QScreenCapture, que fica sem cursor.
    void everyScreenHasItsMonitor()
    {
        for (const QScreen *screen : QGuiApplication::screens()) {
            const auto monitor = reinterpret_cast<HMONITOR>(WindowGrabber::monitorForScreen(screen));
            QVERIFY2(monitor, qPrintable(screen->name()));
            MONITORINFO info{sizeof(info)};
            QVERIFY(GetMonitorInfoW(monitor, &info));
            QCOMPARE(QPoint(info.rcMonitor.left, info.rcMonitor.top), screen->geometry().topLeft());
        }
    }

    // Trocar de fonte abre a prévia do monitor com a transmissão ainda capturando nele.
    void twoCapturesShareTheMonitor()
    {
        const auto monitor = reinterpret_cast<quintptr>(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
        auto stream = WindowGrabber::forMonitor(monitor, 30);
        QSignalSpy streamFrames(stream.get(), &WindowGrabber::frameReady);
        stream->start();
        QTRY_VERIFY_WITH_TIMEOUT(!streamFrames.isEmpty(), 2000);

        auto preview = WindowGrabber::forMonitor(monitor, 30);
        QSignalSpy previewFrames(preview.get(), &WindowGrabber::frameReady);
        QSignalSpy fallback(preview.get(), &WindowGrabber::fallbackRequested);
        preview->start();
        QTRY_VERIFY_WITH_TIMEOUT(!previewFrames.isEmpty(), 1500);
        QVERIFY(fallback.isEmpty());

        // A transmissão continua depois que a prévia fecha.
        preview.reset();
        streamFrames.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!streamFrames.isEmpty(), 1000);
    }

    // QScreenCapture não inclui o cursor; a captura de monitor precisa desenhá-lo.
    void monitorCaptureIncludesCursor()
    {
        if (!cursorShowing())
            QSKIP("o Windows não está mostrando o cursor");
        SolidWindow target(QColor(220, 30, 30));
        target.setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        target.setGeometry(200, 200, 400, 300);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        QTest::qWait(300);

        const HWND hwnd = reinterpret_cast<HWND>(target.winId());
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(info)};
        QVERIFY(GetMonitorInfoW(monitor, &info));
        auto grabber = WindowGrabber::forMonitor(reinterpret_cast<quintptr>(monitor), 30);
        QSignalSpy frames(grabber.get(), &WindowGrabber::frameReady);
        grabber->start();

        const QPoint spot(rect.left + 100 - info.rcMonitor.left, rect.top + 100 - info.rcMonitor.top);
        // Conta os pixels que não são da janela vermelha ao redor do ponto.
        const auto others = [&] {
            frames.clear();
            QTest::qWait(400);
            if (frames.isEmpty())
                return -1;
            const QImage img = frames.last().first().value<QVideoFrame>().toImage();
            int count = 0;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 16; ++x)
                    count += !similar(img.pixelColor(spot.x() + x, spot.y() + y), QColor(220, 30, 30));
            return count;
        };

        POINT saved{};
        GetCursorPos(&saved);
        // Prende o cursor no lugar: quem mexe no mouse durante o teste não pode tirá-lo do ponto.
        POINT spotOnScreen{0, 0};
        QTimer pin;
        connect(&pin, &QTimer::timeout, &pin, [&spotOnScreen] { SetCursorPos(spotOnScreen.x, spotOnScreen.y); });
        pin.start(5);
        const int without = others();
        spotOnScreen = {rect.left + 100, rect.top + 100};
        const int with = others();
        pin.stop();
        SetCursorPos(saved.x, saved.y);
        QCOMPARE(without, 0);
        QVERIFY2(with > 10, qPrintable(QString::number(with)));
    }

    // Com um overlay de outra janela sob o cursor, a imagem da tela continua com o cursor.
    void windowCaptureKeepsCursorOverOverlay()
    {
        if (!cursorShowing())
            QSKIP("o Windows não está mostrando o cursor");
        SolidWindow target(QColor(220, 30, 30));
        target.setFlags(Qt::Window | Qt::FramelessWindowHint);
        target.setGeometry(200, 200, 400, 300);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));

        // Transparente ao PrintWindow não importa: WS_EX_TRANSPARENT mantém a duplicação.
        SolidWindow overlay(QColor(220, 30, 30));
        overlay.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        overlay.setGeometry(280, 280, 120, 120);
        overlay.show();
        QVERIFY(QTest::qWaitForWindowExposed(&overlay));
        const HWND overlayHwnd = reinterpret_cast<HWND>(overlay.winId());
        SetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE, GetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
        SetForegroundWindow(reinterpret_cast<HWND>(target.winId()));
        QTest::qWait(300);

        WindowGrabber grabber(target.winId(), 30);
        QSignalSpy frames(&grabber, &WindowGrabber::frameReady);
        grabber.start();

        RECT rect{};
        GetWindowRect(overlayHwnd, &rect);
        POINT saved{};
        GetCursorPos(&saved);
        // Repete: quem usa a máquina durante o teste pode tirar o cursor do lugar.
        int cursorPixels = 0;
        for (int attempt = 0; attempt < 20 && cursorPixels <= 10; ++attempt) {
            SetCursorPos(rect.left + 40, rect.top + 40);
            frames.clear();
            QTest::qWait(150);
            if (frames.isEmpty())
                continue;
            const QImage img = frames.last().first().value<QVideoFrame>().toImage();
            cursorPixels = 0;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 16; ++x)
                    cursorPixels += !similar(img.pixelColor(120 + x, 120 + y), QColor(220, 30, 30));
        }
        SetCursorPos(saved.x, saved.y);
        QVERIFY2(cursorPixels > 10, qPrintable(QString::number(cursorPixels)));
    }

    void capturesVisibleAndCoveredWindowWithoutBorder()
    {
        SolidWindow target(QColor(220, 30, 30));
        target.setFlags(Qt::Window | Qt::FramelessWindowHint);
        target.setGeometry(200, 200, 400, 300);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        SetForegroundWindow(reinterpret_cast<HWND>(target.winId()));
        QTest::qWait(300);

        WindowGrabber grabber(target.winId(), 30);
        grabber.start();

        // Visível e sem nada por cima: duplicação da tela recortada.
        const QColor visible = centerOfNextFrame(grabber);
        QVERIFY2(similar(visible, QColor(220, 30, 30)), qPrintable(visible.name()));

        // Coberta por outra janela: a duplicação mostraria azul; o PrintWindow mostra vermelho.
        SolidWindow cover(QColor(20, 40, 220));
        cover.setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        cover.setGeometry(150, 150, 500, 400);
        cover.show();
        QVERIFY(QTest::qWaitForWindowExposed(&cover));
        QTest::qWait(300);
        const QColor covered = centerOfNextFrame(grabber);
        QVERIFY2(similar(covered, QColor(220, 30, 30)), qPrintable(covered.name()));

        grabber.stop();
    }

    // Programa travado: o PrintWindow não volta, e parar a transmissão não pode congelar o app.
    void stopDoesNotWaitForHungWindow()
    {
        std::promise<HWND> created;
        std::promise<void> release;
        std::thread hung([&created, released = release.get_future()] {
            const HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"travada", WS_POPUP | WS_VISIBLE,
                                              200, 200, 400, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            created.set_value(hwnd);
            released.wait(); // não processa mensagens
            DestroyWindow(hwnd);
        });
        const HWND hwnd = created.get_future().get();

        // Coberta, para a captura usar o PrintWindow.
        SolidWindow cover(QColor(20, 40, 220));
        cover.setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        cover.setGeometry(150, 150, 500, 400);
        cover.show();
        const bool exposed = QTest::qWaitForWindowExposed(&cover);

        WindowGrabber grabber(reinterpret_cast<quintptr>(hwnd), 30);
        QSignalSpy frames(&grabber, &WindowGrabber::frameReady);
        grabber.start();
        QTest::qWait(500);
        const qsizetype before = frames.size();
        QElapsedTimer timer;
        timer.start();
        grabber.stop();
        const qint64 elapsed = timer.elapsed();
        qInfo() << "quadros antes de parar:" << before << " stop():" << elapsed << "ms";
        release.set_value();
        hung.join();
        QTest::qWait(200); // a captura presa termina
        QVERIFY(hwnd && exposed);
        QVERIFY2(elapsed < 1000, qPrintable(QString::number(elapsed)));
        QCOMPARE(frames.size(), before);
    }

    void capturesAtTargetFpsNotMonitorRate()
    {
        SolidWindow target(QColor(220, 30, 30));
        target.setGeometry(200, 200, 320, 240);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        WindowGrabber grabber(target.winId(), 30);
        QSignalSpy frames(&grabber, &WindowGrabber::frameReady);
        grabber.start();
        QTest::qWait(500);
        frames.clear();
        QTest::qWait(2000);
        const qsizetype n = frames.size(); // ~60 em 2 s a 30 fps
        QVERIFY2(n >= 50 && n <= 66, qPrintable(QString::number(n)));
    }

    void minimizedKeepsSendingLastFrame()
    {
        SolidWindow target(QColor(220, 30, 30));
        target.setGeometry(200, 200, 320, 240);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        WindowGrabber grabber(target.winId(), 30);
        QSignalSpy method(&grabber, &WindowGrabber::methodChanged);
        grabber.start();
        QVERIFY(similar(centerOfNextFrame(grabber), QColor(220, 30, 30)));
        ShowWindow(reinterpret_cast<HWND>(target.winId()), SW_MINIMIZE);
        QTRY_VERIFY_WITH_TIMEOUT(!method.isEmpty() && method.last().first().toString().contains(u"minimizada"), 2000);
        QVERIFY(similar(centerOfNextFrame(grabber), QColor(220, 30, 30)));
    }

    void reportsClosedWindow()
    {
        auto *target = new SolidWindow(Qt::green);
        target->setGeometry(200, 200, 200, 150);
        target->show();
        QVERIFY(QTest::qWaitForWindowExposed(target));
        WindowGrabber grabber(target->winId(), 30);
        QSignalSpy closed(&grabber, &WindowGrabber::windowClosed);
        grabber.start();
        QTest::qWait(200);
        delete target;
        QVERIFY(closed.wait(2000));
    }
};

QTEST_MAIN(TestWindowGrabber)
#include "tst_windowgrabber.moc"
