// openspeak-discord: motor do OpenSpeak para o plugin do Sunbird (Discord Phoenix).
// Aberto pela DLL do plugin com stdin/stdout em pipe; uma linha JSON por comando ou
// evento (DiscordBridge.h). Sai quando o stdin fecha (o Discord fechou ou a DLL descarregou).
//
//   openspeak-discord.exe [--log-dir pasta]

#include "ClientLog.h"
#include "ConnectionHandler.h"
#include "DiscordBridge.h"
#include "PanelController.h"
#include "PlayerController.h"
#include "ScreenshareManager.h"
#include "Settings.h"
#include "Version.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QThread>

#include <cstdio>
#include <iostream>
#include <string>

#include <windows.h>

using namespace openspeak;

namespace {
/// Lê o stdin numa thread (pipes do Windows não avisam o laço de eventos).
class StdinReader : public QThread {
    Q_OBJECT
public:
    using QThread::QThread;
signals:
    void line(const QByteArray &line);
    void closed();

protected:
    void run() override
    {
        std::string text;
        while (std::getline(std::cin, text)) {
            if (!text.empty() && text.back() == '\r')
                text.pop_back();
            if (!text.empty())
                emit line(QByteArray::fromStdString(text));
        }
        emit closed();
    }
};
} // namespace

int main(int argc, char *argv[])
{
    // Mesmo ajuste do app: escala por monitor e sem arredondar o fator.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("OpenSpeak"));
    app.setOrganizationName(QStringLiteral("OpenSpeak"));
    QGuiApplication::setQuitOnLastWindowClosed(false);
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);

    // Registros locais em logs/ do perfil "discord" (não manda ao servidor).
    ClientLog::install(QStringLiteral("discord"));
    qInfo().noquote() << "openspeak-discord" << openspeak::version() << "iniciado";

    Settings settings(QStringLiteral("discord"), false);
    ConnectionHandler handler;
    ScreenshareManager share(&handler, &settings);
    DiscordBridge bridge(&handler, &share, &settings);
    PlayerController player(&bridge);
    bridge.setPlayer(&player);
    PanelController panel(&bridge, &share);
    bridge.setPanel(&panel);

    StdinReader reader;
    QObject::connect(&reader, &StdinReader::line, &bridge, &DiscordBridge::handleLine, Qt::QueuedConnection);
    QObject::connect(&reader, &StdinReader::closed, &app, &QCoreApplication::quit, Qt::QueuedConnection);
    QObject::connect(&bridge, &DiscordBridge::quitRequested, &app, &QCoreApplication::quit);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &handler, [&] {
        share.stopAllStreams();
        handler.disconnectFromServer();
    });
    reader.start();

    const int code = app.exec();
    // Dá um instante para o "bye" sair: sem isso o servidor só nota a saída pela queda.
    QElapsedTimer wait;
    wait.start();
    while (handler.isConnected() && wait.elapsed() < 800)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    // A thread fica presa no getline enquanto o pipe existir: o processo sai sem esperá-la.
    ClientLog::uninstall();
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), UINT(code));
    return code;
}

#include "main.moc"
