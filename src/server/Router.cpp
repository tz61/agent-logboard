#include "Router.h"

#include "McpHandler.h"
#include "core/TaskApi.h"

#include <QJsonArray>
#include <QUrl>

namespace {

QString headerAgent(const HttpRequest &req)
{
    return QString::fromUtf8(req.header("x-logboard-agent")).trimmed();
}

// Parses an optional JSON object body. Empty body = {}.
bool parseBody(const HttpRequest &req, QJsonObject *out, HttpResponse *err)
{
    if (req.body.trimmed().isEmpty()) {
        *out = QJsonObject();
        return true;
    }
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(req.body, &pe);
    if (pe.error != QJsonParseError::NoError) {
        *err = HttpResponse::error(400, QStringLiteral("Body is not valid JSON: %1").arg(pe.errorString()));
        return false;
    }
    if (!d.isObject()) {
        *err = HttpResponse::error(400, QStringLiteral("Body must be a JSON object"));
        return false;
    }
    *out = d.object();
    return true;
}

QJsonObject queryArgs(const HttpRequest &req)
{
    QJsonObject o;
    const auto items = req.query.queryItems(QUrl::FullyDecoded);
    for (const auto &kv : items)
        if (kv.first != QLatin1String("token"))
            o[kv.first] = kv.second;
    return o;
}

bool isLoopbackHost(const QString &host)
{
    const QString h = host.toLower();
    return h == QLatin1String("localhost") || h == QLatin1String("127.0.0.1") || h == QLatin1String("::1")
           || h == QLatin1String("[::1]") || h.endsWith(QLatin1String(".localhost"));
}

bool constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

HttpResponse methodNotAllowed(const QByteArray &allow)
{
    HttpResponse r = HttpResponse::error(405, QStringLiteral("Method not allowed. Allowed: %1").arg(QString::fromLatin1(allow)));
    r.extraHeaders.append({QByteArrayLiteral("Allow"), allow});
    return r;
}

} // namespace

Router::Router(TaskApi *api, McpHandler *mcp, std::function<QString()> guide, Config cfg)
    : m_api(api), m_mcp(mcp), m_guide(std::move(guide)), m_cfg(std::move(cfg))
{
}

bool Router::originAllowed(const HttpRequest &req) const
{
    // Browsers always send Origin on cross-site requests. Refusing non-local origins stops web
    // pages (incl. DNS-rebinding attacks) from driving the API; CLI agents send no Origin.
    const QByteArray origin = req.header("origin");
    if (origin.isEmpty() || origin == "null")
        return origin.isEmpty();
    return isLoopbackHost(QUrl(QString::fromLatin1(origin)).host());
}

bool Router::authorized(const HttpRequest &req) const
{
    if (m_cfg.token.isEmpty())
        return true;
    const QByteArray want = m_cfg.token.toUtf8();
    QByteArray auth = req.header("authorization");
    if (auth.toLower().startsWith("bearer "))
        auth = auth.mid(7).trimmed();
    if (!auth.isEmpty() && constantTimeEquals(auth, want))
        return true;
    const QByteArray x = req.header("x-logboard-token");
    if (!x.isEmpty() && constantTimeEquals(x, want))
        return true;
    const QByteArray q = req.queryValue(QStringLiteral("token")).toUtf8();
    return !q.isEmpty() && constantTimeEquals(q, want);
}

HttpResponse Router::fromApi(const ApiResult &r) const
{
    HttpResponse resp = HttpResponse::json(r.status, r.body);
    if (r.isError()) {
        QJsonObject b = r.body;
        b[QStringLiteral("hint")] = QStringLiteral("API guide: %1/").arg(m_cfg.baseUrl);
        resp = HttpResponse::json(r.status, b);
    }
    return resp;
}

HttpResponse Router::index() const
{
    QJsonObject o;
    o[QStringLiteral("name")] = QStringLiteral("agent-logboard");
    o[QStringLiteral("version")] = m_cfg.version;
    o[QStringLiteral("guide")] = m_cfg.baseUrl + QStringLiteral("/");
    o[QStringLiteral("mcp")] = m_cfg.baseUrl + QStringLiteral("/mcp");
    o[QStringLiteral("auth_required")] = !m_cfg.token.isEmpty();
    o[QStringLiteral("statuses")] = QJsonArray::fromStringList(taskstatus::names());
    o[QStringLiteral("endpoints")] = QJsonArray{
        QStringLiteral("GET    /api/tasks?agent=&status=&parent_id=&search=&limit="),
        QStringLiteral("POST   /api/tasks"),
        QStringLiteral("GET    /api/tasks/{id}?log_limit="),
        QStringLiteral("PATCH  /api/tasks/{id}"),
        QStringLiteral("DELETE /api/tasks/{id}"),
        QStringLiteral("GET    /api/tasks/{id}/logs?limit="),
        QStringLiteral("POST   /api/tasks/{id}/logs"),
        QStringLiteral("POST   /mcp   (Model Context Protocol, Streamable HTTP)"),
    };
    return HttpResponse::json(200, o);
}

HttpResponse Router::handle(const HttpRequest &req)
{
    if (!originAllowed(req))
        return HttpResponse::error(403, QStringLiteral("Cross-origin requests are not allowed"));

    QString path = req.path;
    while (path.size() > 1 && path.endsWith(QLatin1Char('/')))
        path.chop(1);
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);

    // Public, read-only endpoints.
    if (path == QLatin1String("/") || path == QLatin1String("/docs") || path == QLatin1String("/guide")
        || path == QLatin1String("/llms.txt") || path == QLatin1String("/AGENT_GUIDE.md")) {
        if (req.method != "GET")
            return methodNotAllowed("GET, HEAD");
        return HttpResponse::text(200, m_guide().toUtf8(), "text/markdown; charset=utf-8");
    }
    if (path == QLatin1String("/api/health") || path == QLatin1String("/health")) {
        QJsonObject o;
        o[QStringLiteral("ok")] = true;
        o[QStringLiteral("name")] = QStringLiteral("agent-logboard");
        o[QStringLiteral("version")] = m_cfg.version;
        return HttpResponse::json(200, o);
    }
    if (path == QLatin1String("/api"))
        return index();

    if (!authorized(req)) {
        HttpResponse r = HttpResponse::error(401, QStringLiteral(
            "Missing or wrong token. Send 'Authorization: Bearer <token>' (token is shown in Agent Logboard > Connect agents)."));
        r.extraHeaders.append({QByteArrayLiteral("WWW-Authenticate"), QByteArrayLiteral("Bearer")});
        return r;
    }

    if (path == QLatin1String("/mcp")) {
        if (req.method == "POST" || req.method == "DELETE")
            return m_mcp->handle(req, headerAgent(req));
        // We do not offer a server-initiated SSE stream (allowed by the MCP spec).
        return methodNotAllowed("POST, DELETE");
    }

    if (parts.size() >= 2 && parts.at(0) == QLatin1String("api") && parts.at(1) == QLatin1String("tasks"))
        return handleTasks(req, parts);

    return HttpResponse::error(404, QStringLiteral("Not found: %1. See %2/ for the API guide.").arg(req.path, m_cfg.baseUrl));
}

HttpResponse Router::handleTasks(const HttpRequest &req, const QStringList &parts)
{
    QJsonObject body;
    HttpResponse err;
    const bool writes = req.method == "POST" || req.method == "PATCH" || req.method == "PUT";
    if (writes && !parseBody(req, &body, &err))
        return err;

    // /api/tasks
    if (parts.size() == 2) {
        if (req.method == "GET")
            return fromApi(m_api->listTasks(queryArgs(req)));
        if (req.method == "POST") {
            QString agent = headerAgent(req);
            return fromApi(m_api->createTask(body, agent));
        }
        return methodNotAllowed("GET, POST");
    }

    const QString idPart = parts.at(2);
    // /api/tasks/{id}
    if (parts.size() == 3) {
        if (req.method == "GET") {
            QJsonObject a = queryArgs(req);
            a[QStringLiteral("id")] = idPart;
            return fromApi(m_api->getTask(a));
        }
        if (writes) {
            body[QStringLiteral("id")] = idPart;
            return fromApi(m_api->updateTask(body));
        }
        if (req.method == "DELETE") {
            QJsonObject a;
            a[QStringLiteral("id")] = idPart;
            return fromApi(m_api->deleteTask(a));
        }
        return methodNotAllowed("GET, PATCH, PUT, POST, DELETE");
    }

    // /api/tasks/{id}/logs
    if (parts.size() == 4 && parts.at(3) == QLatin1String("logs")) {
        if (req.method == "POST") {
            body[QStringLiteral("id")] = idPart;
            return fromApi(m_api->addLog(body));
        }
        if (req.method == "GET") {
            QJsonObject a;
            a[QStringLiteral("id")] = idPart;
            const QString limit = req.queryValue(QStringLiteral("limit"));
            a[QStringLiteral("log_limit")] = limit.isEmpty() ? QStringLiteral("all") : limit;
            const ApiResult r = m_api->getTask(a);
            if (r.isError())
                return fromApi(r);
            QJsonObject o;
            const QJsonObject task = r.body.value(QStringLiteral("task")).toObject();
            o[QStringLiteral("task_id")] = task.value(QStringLiteral("id"));
            o[QStringLiteral("logs")] = task.value(QStringLiteral("logs"));
            if (r.body.contains(QStringLiteral("user_notes")))
                o[QStringLiteral("user_notes")] = r.body.value(QStringLiteral("user_notes"));
            return HttpResponse::json(200, o);
        }
        return methodNotAllowed("GET, POST");
    }
    return HttpResponse::error(404, QStringLiteral("Not found: %1").arg(req.path));
}
