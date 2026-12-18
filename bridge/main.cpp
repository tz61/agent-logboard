// agent-logboard-mcp: stdio <-> HTTP bridge for MCP clients that only speak stdio.
//
// Reads newline-delimited JSON-RPC messages on stdin, forwards each one to the Agent Logboard
// MCP endpoint (POST /mcp) and writes the responses to stdout, one per line. If the board is not
// running it is started (unless --no-launch) and the request is retried.
//
// stdout carries protocol messages only; diagnostics go to stderr.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QQueue>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <iostream>
#include <string>

#ifndef LOGBOARD_VERSION
#define LOGBOARD_VERSION "0.0.0"
#endif

namespace {

void writeLine(const QByteArray &json)
{
    std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void logErr(const QString &msg)
{
    std::fprintf(stderr, "agent-logboard-mcp: %s\n", qPrintable(msg));
    std::fflush(stderr);
}

QJsonObject rpcError(const QJsonValue &id, int code, const QString &message)
{
    QJsonObject err;
    err[QStringLiteral("code")] = code;
    err[QStringLiteral("message")] = message;
    QJsonObject o;
    o[QStringLiteral("jsonrpc")] = QStringLiteral("2.0");
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("error")] = err;
    return o;
}

// Ids of the requests (not notifications) in a message or batch; used to report failures.
QList<QJsonValue> requestIds(const QByteArray &body)
{
    QList<QJsonValue> ids;
    const QJsonDocument d = QJsonDocument::fromJson(body);
    auto take = [&ids](const QJsonObject &o) {
        if (o.contains(QStringLiteral("method")) && o.contains(QStringLiteral("id")))
            ids.append(o.value(QStringLiteral("id")));
    };
    if (d.isObject())
        take(d.object());
    else if (d.isArray())
        for (const QJsonValue &v : d.array())
            take(v.toObject());
    return ids;
}

class Bridge : public QObject
{
public:
    Bridge(QUrl url, QByteArray token, QString agent, bool autoLaunch)
        : m_url(std::move(url)), m_token(std::move(token)), m_agent(std::move(agent)), m_autoLaunch(autoLaunch)
    {
        m_nam.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }

    void enqueue(const QByteArray &line)
    {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty())
            return;
        m_queue.enqueue(trimmed);
        pump();
    }

    void stdinClosed()
    {
        m_eof = true;
        if (!m_busy && m_queue.isEmpty())
            QCoreApplication::quit();
    }

private:
    void pump()
    {
        if (m_busy)
            return;
        if (m_queue.isEmpty()) {
            if (m_eof)
                QCoreApplication::quit();
            return;
        }
        m_busy = true;
        send(m_queue.dequeue(), 0);
    }

    void done()
    {
        m_busy = false;
        pump();
    }

    void send(const QByteArray &body, int attempt)
    {
        QJsonParseError pe;
        QJsonDocument::fromJson(body, &pe);
        if (pe.error != QJsonParseError::NoError) {
            writeLine(QJsonDocument(rpcError(QJsonValue(QJsonValue::Null), -32700,
                                             QStringLiteral("Parse error: %1").arg(pe.errorString())))
                          .toJson(QJsonDocument::Compact));
            done();
            return;
        }

        QNetworkRequest req(m_url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
        req.setRawHeader("Accept", "application/json, text/event-stream");
        req.setRawHeader("User-Agent", "agent-logboard-mcp/" LOGBOARD_VERSION);
        if (!m_session.isEmpty())
            req.setRawHeader("Mcp-Session-Id", m_session);
        if (!m_token.isEmpty())
            req.setRawHeader("Authorization", "Bearer " + m_token);
        if (!m_agent.isEmpty())
            req.setRawHeader("X-Logboard-Agent", m_agent.toUtf8());
        req.setTransferTimeout(30000);

        QNetworkReply *reply = m_nam.post(req, body);
        connect(reply, &QNetworkReply::finished, this, [this, reply, body, attempt] {
            reply->deleteLater();
            const QNetworkReply::NetworkError err = reply->error();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

            if (err == QNetworkReply::ConnectionRefusedError || err == QNetworkReply::HostNotFoundError
                || (err != QNetworkReply::NoError && status == 0)) {
                if (attempt == 0)
                    maybeLaunch();
                if (attempt < 40 && (m_launched || attempt < 3)) {
                    QTimer::singleShot(250, this, [this, body, attempt] { send(body, attempt + 1); });
                    return;
                }
                failAll(body, QStringLiteral("Agent Logboard is not reachable at %1 (%2). Start the "
                                             "'agent-logboard' app, then retry.")
                                  .arg(m_url.toString(), reply->errorString()));
                done();
                return;
            }

            const QByteArray sid = reply->rawHeader("Mcp-Session-Id");
            if (!sid.isEmpty())
                m_session = sid;

            const QByteArray payload = reply->readAll();
            if (status == 202 || (status >= 200 && status < 300 && payload.trimmed().isEmpty())) {
                done(); // notification accepted, nothing to write
                return;
            }
            const QByteArray ctype = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray().toLower();
            if (ctype.contains("text/event-stream")) {
                // Not produced by Agent Logboard, but handle it for completeness.
                for (const QByteArray &line : payload.split('\n')) {
                    if (line.startsWith("data:")) {
                        const QJsonDocument d = QJsonDocument::fromJson(line.mid(5).trimmed());
                        if (!d.isNull())
                            writeLine(d.toJson(QJsonDocument::Compact));
                    }
                }
                done();
                return;
            }
            const QJsonDocument d = QJsonDocument::fromJson(payload);
            const bool isRpc = (d.isObject() && d.object().contains(QStringLiteral("jsonrpc"))) || d.isArray();
            if (isRpc) {
                writeLine(d.toJson(QJsonDocument::Compact));
            } else {
                QString msg = d.isObject() ? d.object().value(QStringLiteral("error")).toString() : QString();
                if (msg.isEmpty())
                    msg = QString::fromUtf8(payload.left(300));
                failAll(body, QStringLiteral("Agent Logboard returned HTTP %1: %2").arg(status).arg(msg));
            }
            done();
        });
    }

    void failAll(const QByteArray &body, const QString &message)
    {
        logErr(message);
        for (const QJsonValue &id : requestIds(body))
            writeLine(QJsonDocument(rpcError(id, -32000, message)).toJson(QJsonDocument::Compact));
    }

    void maybeLaunch()
    {
        if (!m_autoLaunch || m_launched)
            return;
        const QString host = m_url.host();
        if (host != QLatin1String("127.0.0.1") && host != QLatin1String("localhost") && host != QLatin1String("::1"))
            return;
        m_launched = true;
#ifdef Q_OS_WIN
        const QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/agent-logboard.exe");
#else
        const QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/agent-logboard");
#endif
        if (!QFileInfo(exe).isExecutable()) {
            logErr(QStringLiteral("board not running and %1 not found; not starting it").arg(exe));
            return;
        }
        QStringList args{QStringLiteral("--background")};
        if (m_url.port(8765) != 8765)
            args << QStringLiteral("--port") << QString::number(m_url.port());
        if (!m_token.isEmpty())
            args << QStringLiteral("--token") << QString::fromUtf8(m_token);
        logErr(QStringLiteral("board not running; starting %1").arg(exe));
        // The board must not inherit our stdio: stdout is the MCP channel, and a child holding it
        // open would keep the client from ever seeing EOF.
        QProcess proc;
        proc.setProgram(exe);
        proc.setArguments(args);
        proc.setWorkingDirectory(QDir::homePath());
        proc.setStandardInputFile(QProcess::nullDevice());
        proc.setStandardOutputFile(QProcess::nullDevice());
        proc.setStandardErrorFile(QProcess::nullDevice());
        if (!proc.startDetached())
            logErr(QStringLiteral("failed to start %1").arg(exe));
    }

    QNetworkAccessManager m_nam;
    QUrl m_url;
    QByteArray m_token;
    QString m_agent;
    bool m_autoLaunch;
    bool m_launched = false;
    QByteArray m_session;
    QQueue<QByteArray> m_queue;
    bool m_busy = false;
    bool m_eof = false;
};

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("agent-logboard-mcp"));
    QCoreApplication::setApplicationVersion(QStringLiteral(LOGBOARD_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "stdio MCP bridge for Agent Logboard. Configure your MCP client to run this command."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption urlOpt(QStringLiteral("url"), QStringLiteral("MCP endpoint (default http://127.0.0.1:8765/mcp, env LOGBOARD_URL)."), QStringLiteral("url"));
    QCommandLineOption tokenOpt(QStringLiteral("token"), QStringLiteral("Bearer token, if the board requires one (env LOGBOARD_TOKEN)."), QStringLiteral("token"));
    QCommandLineOption agentOpt(QStringLiteral("agent"), QStringLiteral("Default agent name for tasks created through this bridge (env LOGBOARD_AGENT)."), QStringLiteral("name"));
    QCommandLineOption noLaunchOpt(QStringLiteral("no-launch"), QStringLiteral("Do not start the board if it is not running."));
    parser.addOptions({urlOpt, tokenOpt, agentOpt, noLaunchOpt});
    parser.process(app);

    auto pick = [&parser](const QCommandLineOption &o, const char *env, const QString &def) {
        if (parser.isSet(o))
            return parser.value(o);
        const QByteArray v = qgetenv(env);
        return v.isEmpty() ? def : QString::fromLocal8Bit(v);
    };
    QString urlStr = pick(urlOpt, "LOGBOARD_URL", QStringLiteral("http://127.0.0.1:8765/mcp"));
    QUrl url(urlStr);
    if (url.path().isEmpty() || url.path() == QLatin1String("/"))
        url.setPath(QStringLiteral("/mcp"));
    if (!url.isValid() || url.scheme().isEmpty()) {
        logErr(QStringLiteral("invalid --url '%1'").arg(urlStr));
        return 2;
    }

    Bridge bridge(url, pick(tokenOpt, "LOGBOARD_TOKEN", QString()).toUtf8(),
                  pick(agentOpt, "LOGBOARD_AGENT", QString()), !parser.isSet(noLaunchOpt));

    // Blocking stdin reads happen on a worker thread; lines are handed to the event loop.
    QThread *reader = QThread::create([&bridge] {
        std::string line;
        while (std::getline(std::cin, line)) {
            const QByteArray data = QByteArray::fromStdString(line);
            QMetaObject::invokeMethod(&bridge, [&bridge, data] { bridge.enqueue(data); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(&bridge, [&bridge] { bridge.stdinClosed(); }, Qt::QueuedConnection);
    });
    reader->start();

    const int rc = app.exec();
    reader->wait(1000);
    return rc;
}
