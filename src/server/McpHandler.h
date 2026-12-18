#pragma once

#include "HttpServer.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

#include <functional>

class TaskApi;

// Model Context Protocol server over "Streamable HTTP" (JSON responses, no SSE streams).
// Implements: initialize, ping, tools/list, tools/call, resources/list, resources/read.
class McpHandler
{
public:
    McpHandler(TaskApi *api, std::function<QString()> guide, QString version);

    // `headerAgent` is the X-Logboard-Agent header (may be empty).
    HttpResponse handle(const HttpRequest &req, const QString &headerAgent);

    static QString serverInstructions(const QString &baseUrl);
    void setBaseUrl(const QString &url) { m_baseUrl = url; }

private:
    struct Session {
        QString clientName;
        QString protocolVersion;
    };

    QJsonValue handleMessage(const QJsonObject &msg, QString *sessionId, const QString &headerAgent);
    QJsonObject callTool(const QString &name, const QJsonObject &args, const QString &defaultAgent,
                         const QString &protocolVersion, bool *unknownTool);
    QJsonArray toolDefinitions() const;

    TaskApi *m_api;
    std::function<QString()> m_guide;
    QString m_version;
    QString m_baseUrl;
    QHash<QString, Session> m_sessions;
    mutable QJsonArray m_toolsCache;
};
