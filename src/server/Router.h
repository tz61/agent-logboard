#pragma once

#include "HttpServer.h"

#include <functional>

class TaskApi;
class McpHandler;
struct ApiResult;

// Maps HTTP requests to the REST API, the MCP endpoint and the agent guide.
class Router
{
public:
    struct Config {
        QString token;   // empty = no auth
        QString baseUrl; // e.g. http://127.0.0.1:8765
        QString version;
    };

    Router(TaskApi *api, McpHandler *mcp, std::function<QString()> guide, Config cfg);

    HttpResponse handle(const HttpRequest &req);

private:
    bool originAllowed(const HttpRequest &req) const;
    bool authorized(const HttpRequest &req) const;
    HttpResponse handleTasks(const HttpRequest &req, const QStringList &parts);
    HttpResponse fromApi(const ApiResult &r) const;
    HttpResponse index() const;

    TaskApi *m_api;
    McpHandler *m_mcp;
    std::function<QString()> m_guide;
    Config m_cfg;
};
