#include "ServerConnection.h"
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTest>
#include <QWebSocketServer>
using namespace openspeak;

class TestCloudConnection : public QObject {
    Q_OBJECT
private slots:
    // Sala web (cloud) e servidor nativo retomam do mesmo jeito.
    void resumesAndStopsOnClose_data() {
        QTest::addColumn<bool>("cloud");
        QTest::newRow("cloud") << true;
        QTest::newRow("nativo") << false;
    }
    void resumesAndStopsOnClose() {
        QFETCH(bool, cloud);
        QWebSocketServer server("QA", QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QPointer<QWebSocket> socket;
        int connections = 0;
        bool resumed = false, logout = false;
        connect(&server, &QWebSocketServer::newConnection, this, [&] {
            socket = server.nextPendingConnection();
            ++connections;
            connect(socket, &QWebSocket::textMessageReceived, this, [&, ws = socket](const QString &raw) {
                const auto msg = QJsonDocument::fromJson(raw.toUtf8()).object();
                const auto args = msg.value("args").toObject();
                if (msg.value("cmd") == "logout") { logout = true; return; }
                if (msg.value("cmd") != "login") return;
                QVERIFY(!args.contains("accessCode"));
                resumed |= args.value("resumeClid").toInt() == 7 && args.value("resumeToken").toString() == "qa-token";
                const QJsonObject reply{{"type", "res"}, {"id", msg.value("id")}, {"return_code", "ok"},
                    {"data", QJsonObject{{"clid", 7}, {"resumeToken", "qa-token"}}}};
                ws->sendTextMessage(QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
            });
        });
        WebSocketConnection client;
        client.setCloudMode(cloud);
        QSignalSpy connected(&client, &ServerConnection::connected);
        QSignalSpy notifications(&client, &ServerConnection::notification);
        client.open(QUrl(QString("ws://127.0.0.1:%1").arg(server.serverPort())));
        QTRY_COMPARE(connected.size(), 1);
        bool loggedIn = false;
        client.sendCommand("login", {{"nickname", "QA"}, {"uid", "qa"}}, [&](const CommandResult &r) { loggedIn = r.ok(); });
        QTRY_VERIFY(loggedIn);
        socket->close();
        QTRY_VERIFY_WITH_TIMEOUT(resumed, 5000);
        QTRY_VERIFY(notifications.size() >= 3);
        QCOMPARE(connected.size(), 1);
        client.close();
        QTRY_VERIFY(logout);
        QTest::qWait(1200);
        QCOMPARE(connections, 2);
        server.close();
    }

    // Sair enquanto a reconexão espera: a tela precisa ser avisada, uma vez só.
    void closeWhileReconnectingReportsDisconnect()
    {
        QWebSocketServer server("QA", QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QPointer<QWebSocket> socket;
        connect(&server, &QWebSocketServer::newConnection, this, [&] {
            socket = server.nextPendingConnection();
            connect(socket, &QWebSocket::textMessageReceived, this, [ws = socket](const QString &raw) {
                const auto msg = QJsonDocument::fromJson(raw.toUtf8()).object();
                const QJsonObject reply{{"type", "res"}, {"id", msg.value("id")}, {"return_code", "ok"},
                    {"data", QJsonObject{{"clid", 7}, {"resumeToken", "qa-token"}}}};
                ws->sendTextMessage(QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
            });
        });
        WebSocketConnection client;
        QSignalSpy connected(&client, &ServerConnection::connected);
        QSignalSpy disconnected(&client, &ServerConnection::disconnected);
        QSignalSpy notifications(&client, &ServerConnection::notification);
        client.open(QUrl(QString("ws://127.0.0.1:%1").arg(server.serverPort())));
        QTRY_COMPARE(connected.size(), 1);
        bool loggedIn = false;
        client.sendCommand("login", {{"nickname", "QA"}, {"uid", "qa"}}, [&](const CommandResult &r) { loggedIn = r.ok(); });
        QTRY_VERIFY(loggedIn);
        server.close();
        socket->abort();
        QTRY_COMPARE(notifications.size(), 1); // "reconnecting"
        QCOMPARE(disconnected.size(), 0);
        client.close();
        QCOMPARE(disconnected.size(), 1);
        QTest::qWait(1500);
        QCOMPARE(disconnected.size(), 1);
    }

    void completesTypedAddress_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("url");
        QTest::newRow("completo") << "wss://openspeak.duckdns.org/ws" << "wss://openspeak.duckdns.org/ws";
        QTest::newRow("domínio") << " openspeak.duckdns.org " << "wss://openspeak.duckdns.org/ws";
        QTest::newRow("rede local") << "192.168.0.5:9988" << "ws://192.168.0.5:9988/ws";
        QTest::newRow("localhost") << "localhost" << "ws://localhost/ws";
        QTest::newRow("https") << "https://exemplo.com" << "wss://exemplo.com/ws";
        QTest::newRow("outro esquema") << "ftp://exemplo.com" << "";
        QTest::newRow("vazio") << "" << "";
    }
    void completesTypedAddress()
    {
        QFETCH(QString, typed);
        QFETCH(QString, url);
        QCOMPARE(serverUrlFromInput(typed).toString(), url);
    }
};
QTEST_GUILESS_MAIN(TestCloudConnection)
#include "tst_cloudconnection.moc"
