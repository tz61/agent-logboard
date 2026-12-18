#include "AppInfo.h"
#include "core/TaskApi.h"
#include "core/TaskStore.h"
#include "gui/MainWindow.h"
#include "server/HttpServer.h"
#include "server/McpHandler.h"
#include "server/Router.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QStandardPaths>

#include <cstdio>
#include <cstring>
#include <memory>

#ifdef Q_OS_UNIX
#include <QSocketNotifier>
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

namespace {
int g_sigFd[2] = {-1, -1};

void onSignal(int)
{
    const char c = 1;
    const ssize_t r = ::write(g_sigFd[0], &c, 1);
    (void)r;
}

// Turn SIGINT/SIGTERM into a clean quit so pending task data is flushed to disk.
void installSignalHandlers()
{
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_sigFd) != 0)
        return;
    auto *sn = new QSocketNotifier(g_sigFd[1], QSocketNotifier::Read, qApp);
    QObject::connect(sn, &QSocketNotifier::activated, qApp, [sn] {
        sn->setEnabled(false);
        char c;
        const ssize_t r = ::read(g_sigFd[1], &c, 1);
        (void)r;
        QCoreApplication::quit();
    });
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}
} // namespace
#else
namespace {
void installSignalHandlers() {}
} // namespace
#endif

namespace {

bool hasFlag(int argc, char **argv, const char *flag)
{
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], flag) == 0)
            return true;
    return false;
}

QString envOr(const char *name, const QString &fallback)
{
    const QByteArray v = qgetenv(name);
    return v.isEmpty() ? fallback : QString::fromLocal8Bit(v);
}

QString loadGuideTemplate()
{
    QFile f(QStringLiteral(":/AGENT_GUIDE.md"));
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("# Agent Logboard\n\nGuide resource missing from this build.\n");
    return QString::fromUtf8(f.readAll());
}

} // namespace

int main(int argc, char *argv[])
{
    const bool headless = hasFlag(argc, argv, "--headless");
    std::unique_ptr<QCoreApplication> app(headless ? new QCoreApplication(argc, argv) : new QApplication(argc, argv));
    QCoreApplication::setOrganizationName(QStringLiteral("agent-logboard"));
    QCoreApplication::setApplicationName(QStringLiteral("agent-logboard"));
    QCoreApplication::setApplicationVersion(QStringLiteral(LOGBOARD_VERSION));
    if (!headless)
        QGuiApplication::setDesktopFileName(QStringLiteral("agent-logboard")); // match the .desktop entry

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "Agent Logboard: a local task board that AI agents report progress to (REST + MCP)."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption hostOpt(QStringLiteral("host"), QStringLiteral("Address to listen on (default 127.0.0.1, env LOGBOARD_HOST)."), QStringLiteral("address"));
    QCommandLineOption portOpt(QStringLiteral("port"), QStringLiteral("Port to listen on (default 8765, env LOGBOARD_PORT)."), QStringLiteral("port"));
    QCommandLineOption tokenOpt(QStringLiteral("token"), QStringLiteral("Require this bearer token for API/MCP calls (env LOGBOARD_TOKEN)."), QStringLiteral("token"));
    QCommandLineOption dataOpt(QStringLiteral("data"), QStringLiteral("Task data file (env LOGBOARD_DATA)."), QStringLiteral("file"));
    QCommandLineOption headlessOpt(QStringLiteral("headless"), QStringLiteral("Run the API/MCP server without a window."));
    QCommandLineOption bgOpt(QStringLiteral("background"), QStringLiteral("Exit silently if the port is already taken (used by agent-logboard-mcp)."));
    parser.addOptions({hostOpt, portOpt, tokenOpt, dataOpt, headlessOpt, bgOpt});
    parser.process(*app);

    const QString host = parser.isSet(hostOpt) ? parser.value(hostOpt) : envOr("LOGBOARD_HOST", QStringLiteral("127.0.0.1"));
    const QString portStr = parser.isSet(portOpt) ? parser.value(portOpt) : envOr("LOGBOARD_PORT", QStringLiteral("8765"));
    const QString token = parser.isSet(tokenOpt) ? parser.value(tokenOpt) : envOr("LOGBOARD_TOKEN", QString());
    const QString defaultData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                                + QStringLiteral("/agent-logboard/tasks.json");
    const QString dataFile = QDir::cleanPath(parser.isSet(dataOpt) ? parser.value(dataOpt) : envOr("LOGBOARD_DATA", defaultData));

    bool portOk = false;
    const uint port = portStr.toUInt(&portOk);
    if (!portOk || port == 0 || port > 65535) {
        std::fprintf(stderr, "agent-logboard: invalid port '%s'\n", qPrintable(portStr));
        return 2;
    }
    QHostAddress address;
    if (host == QLatin1String("localhost"))
        address = QHostAddress(QHostAddress::LocalHost);
    else if (!address.setAddress(host)) {
        std::fprintf(stderr, "agent-logboard: invalid host address '%s'\n", qPrintable(host));
        return 2;
    }
    const bool anyAddress = address == QHostAddress::Any || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6;
    if (!address.isLoopback() && token.isEmpty())
        std::fprintf(stderr, "agent-logboard: WARNING: listening on %s without --token; anyone on the network can change tasks.\n",
                     qPrintable(host));

    // Single instance per user and port: launching again just brings the window forward.
    const QString instanceKey = QStringLiteral("agent-logboard-%1-%2")
                                    .arg(QString::fromLocal8Bit(qgetenv("USER")))
                                    .arg(port);
    if (!headless) {
        QLocalSocket probe;
        probe.connectToServer(instanceKey);
        if (probe.waitForConnected(500)) {
            if (!parser.isSet(bgOpt)) {
                probe.write("show\n");
                probe.waitForBytesWritten(500);
            }
            return 0;
        }
    }

    ServerInfo info;
    QString urlHost = (anyAddress || address.isLoopback()) ? QStringLiteral("127.0.0.1") : address.toString();
    if (address.protocol() == QAbstractSocket::IPv6Protocol && !anyAddress && !address.isLoopback())
        urlHost = QLatin1Char('[') + urlHost + QLatin1Char(']');
    info.port = quint16(port);
    info.defaultPort = port == 8765;
    info.baseUrl = QStringLiteral("http://%1:%2").arg(urlHost).arg(port);
    info.mcpUrl = info.baseUrl + QStringLiteral("/mcp");
    info.token = token;
    info.dataFile = dataFile;
#ifdef Q_OS_WIN
    info.bridgePath = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + QStringLiteral("/agent-logboard-mcp.exe"));
#else
    info.bridgePath = QCoreApplication::applicationDirPath() + QStringLiteral("/agent-logboard-mcp");
#endif

    // The guide is a template: substitute this instance's real URLs and paths.
    const QString guide = [&] {
        QString g = loadGuideTemplate();
        g.replace(QStringLiteral("http://127.0.0.1:8765"), info.baseUrl);
        g.replace(QStringLiteral("/path/to/agent-logboard-mcp"), info.bridgePath);
        return g;
    }();
    auto guideFn = [guide] { return guide; };

    TaskStore store(dataFile);
    QString loadError;
    const bool loaded = store.load(&loadError);

    TaskApi api(&store);
    McpHandler mcp(&api, guideFn, QStringLiteral(LOGBOARD_VERSION));
    mcp.setBaseUrl(info.baseUrl);
    Router router(&api, &mcp, guideFn, Router::Config{token, info.baseUrl, QStringLiteral(LOGBOARD_VERSION)});
    HttpServer server([&router](const HttpRequest &req) { return router.handle(req); });

    if (!server.listen(address, quint16(port))) {
        const QString msg = QStringLiteral("Cannot listen on %1:%2 (%3).\nIs another Agent Logboard already running? "
                                           "Use --port to pick another port.")
                                .arg(host).arg(port).arg(server.errorString());
        if (parser.isSet(bgOpt))
            return 0;
        std::fprintf(stderr, "agent-logboard: %s\n", qPrintable(msg));
        if (!headless)
            QMessageBox::critical(nullptr, QStringLiteral("Agent Logboard"), msg);
        return 1;
    }
    std::fprintf(stderr, "agent-logboard %s: REST %s/api  MCP %s  guide %s/  data %s\n", LOGBOARD_VERSION,
                 qPrintable(info.baseUrl), qPrintable(info.mcpUrl), qPrintable(info.baseUrl), qPrintable(dataFile));
    if (!loaded)
        std::fprintf(stderr, "agent-logboard: %s\n", qPrintable(loadError));

    installSignalHandlers();

    std::unique_ptr<MainWindow> window;
    if (!headless) {
        window.reset(new MainWindow(&store, info));
        window->show();
        if (!loaded)
            QMessageBox::warning(window.get(), QStringLiteral("Agent Logboard"), loadError);
    }

    QLocalServer instanceServer;
    if (window) {
        QLocalServer::removeServer(instanceKey); // stale socket left by a crash
        if (instanceServer.listen(instanceKey)) {
            QObject::connect(&instanceServer, &QLocalServer::newConnection, &instanceServer, [&] {
                while (QLocalSocket *s = instanceServer.nextPendingConnection()) {
                    QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                    window->showNormal();
                    window->raise();
                    window->activateWindow();
                }
            });
        }
    }

    const int rc = app->exec();
    instanceServer.close();
    window.reset();
    store.saveNow();
    return rc;
}
