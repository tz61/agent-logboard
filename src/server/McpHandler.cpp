#include "McpHandler.h"

#include "core/TaskApi.h"

#include <QJsonDocument>
#include <QUuid>

namespace {

const QStringList kSupportedVersions = {
    QStringLiteral("2025-11-25"),
    QStringLiteral("2025-06-18"),
    QStringLiteral("2025-03-26"),
    QStringLiteral("2024-11-05"),
};
const QString kDefaultVersion = QStringLiteral("2025-06-18");
const QString kGuideUri = QStringLiteral("logboard://guide");

// Tool definitions, written for the model that will read them.
const char kToolsJson[] = R"JSON([
{
  "name": "create_task",
  "title": "Create task",
  "description": "Create a task on the user's Agent Logboard so the human can watch your progress. Call this when you start any multi-step piece of work. Pass status 'running' if you start immediately. Optionally pass 'subtasks' (your plan) to create pending child tasks in one call. Returns the task with its id; keep the id for update_task / add_log.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "title": {"type": "string", "description": "Short human-readable title, e.g. 'Migrate auth module to OAuth2'."},
      "description": {"type": "string", "description": "Optional longer description or plan (Markdown)."},
      "agent": {"type": "string", "description": "Your agent name, e.g. 'claude-code', 'codex', 'gemini-cli', 'cursor'. Defaults to the MCP client name."},
      "status": {"type": "string", "enum": ["pending", "running", "blocked", "done", "failed", "cancelled"], "description": "Initial status. Default 'pending'."},
      "parent_id": {"type": "integer", "description": "Create this task as a subtask of an existing task."},
      "progress": {"type": "number", "minimum": 0, "maximum": 100, "description": "Percent complete, 0-100."},
      "current_step": {"type": "string", "description": "What you are doing right now."},
      "steps_total": {"type": "integer", "minimum": 0, "description": "Number of steps, if known. Progress is then computed from steps_done."},
      "tags": {"type": "array", "items": {"type": "string"}, "description": "Short labels, e.g. ['backend', 'refactor']."},
      "metadata": {"type": "object", "description": "Free-form key/values, e.g. {\"repo\": \"api\", \"branch\": \"feat/x\"}."},
      "subtasks": {"type": "array", "items": {"type": "string"}, "description": "Titles of subtasks (your plan); created as pending children of this task."},
      "message": {"type": "string", "description": "Optional first log line."}
    },
    "required": ["title"]
  },
  "annotations": {"readOnlyHint": false, "destructiveHint": false, "idempotentHint": false, "openWorldHint": false}
},
{
  "name": "update_task",
  "title": "Update task",
  "description": "Report progress on a task: change status, progress percent, current step, step counts, title/description or the final result. Include 'message' to also append a log line in the same call. Set status 'done' (with 'result') or 'failed' (with the error in 'result') when finished, 'blocked' when you wait for the human. Updating a pending task with progress/current_step starts it automatically. The response may contain 'user_notes' (instructions from the human: follow them) and 'notice' (e.g. the user cancelled the task: stop).",
  "inputSchema": {
    "type": "object",
    "properties": {
      "id": {"type": "integer", "description": "Task id returned by create_task."},
      "status": {"type": "string", "enum": ["pending", "running", "blocked", "done", "failed", "cancelled"]},
      "progress": {"type": "number", "minimum": 0, "maximum": 100, "description": "Percent complete, 0-100."},
      "current_step": {"type": "string", "description": "What you are doing right now, e.g. 'Running unit tests'."},
      "steps_done": {"type": "integer", "minimum": 0},
      "steps_total": {"type": "integer", "minimum": 0},
      "result": {"type": "string", "description": "Final summary (when done) or error (when failed)."},
      "title": {"type": "string"},
      "description": {"type": "string"},
      "tags": {"type": "array", "items": {"type": "string"}, "description": "Replaces the tag list."},
      "metadata": {"type": "object", "description": "Merged into existing metadata; a null value removes a key."},
      "parent_id": {"type": "integer", "description": "Move under another task (0 = top level)."},
      "agent": {"type": "string", "description": "Reassign the task to another agent name."},
      "message": {"type": "string", "description": "Also append this line to the task log."},
      "level": {"type": "string", "enum": ["debug", "info", "success", "warn", "error"], "description": "Level for 'message'. Default 'info'."}
    },
    "required": ["id"]
  },
  "annotations": {"readOnlyHint": false, "destructiveHint": false, "idempotentHint": false, "openWorldHint": false}
},
{
  "name": "add_log",
  "title": "Add log line",
  "description": "Append a timestamped line to a task's log (a milestone, a finding, a warning). Keep lines short and meaningful; do not log every tool call. The response may contain 'user_notes' from the human.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "id": {"type": "integer", "description": "Task id."},
      "message": {"type": "string", "description": "The log line."},
      "level": {"type": "string", "enum": ["debug", "info", "success", "warn", "error"], "description": "Default 'info'."}
    },
    "required": ["id", "message"]
  },
  "annotations": {"readOnlyHint": false, "destructiveHint": false, "idempotentHint": false, "openWorldHint": false}
},
{
  "name": "get_task",
  "title": "Get task",
  "description": "Get one task with its recent log lines and child ids. Use it to resume work, check whether the user cancelled the task, or read notes the user left for you.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "id": {"type": "integer", "description": "Task id."},
      "log_limit": {"type": "integer", "description": "How many of the latest log lines to return. Default 50; -1 = all."}
    },
    "required": ["id"]
  },
  "annotations": {"readOnlyHint": true, "openWorldHint": false}
},
{
  "name": "list_tasks",
  "title": "List tasks",
  "description": "List tasks on the board, most recently updated first, without logs. Filter by agent, status, or parent. Use it at the start of a session to find and resume your unfinished tasks instead of creating duplicates.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "agent": {"type": "string", "description": "Only tasks of this agent (case-insensitive)."},
      "status": {"type": "string", "description": "A status, a comma-separated list, 'active' (pending, running, blocked) or 'finished'."},
      "parent_id": {"type": "integer", "description": "Only direct children of this task; 0 = top-level tasks only."},
      "search": {"type": "string", "description": "Substring to find in title or description."},
      "limit": {"type": "integer", "description": "Maximum number of tasks. Default 100, max 1000."}
    }
  },
  "annotations": {"readOnlyHint": true, "openWorldHint": false}
},
{
  "name": "delete_task",
  "title": "Delete task",
  "description": "Permanently delete a task and all of its subtasks. Prefer update_task with status 'cancelled' or 'done'; delete only tasks you created by mistake or that the user asked you to remove.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "id": {"type": "integer", "description": "Task id."}
    },
    "required": ["id"]
  },
  "annotations": {"readOnlyHint": false, "destructiveHint": true, "idempotentHint": true, "openWorldHint": false}
}
])JSON";

QJsonObject rpcResult(const QJsonValue &id, const QJsonObject &result)
{
    QJsonObject o;
    o[QStringLiteral("jsonrpc")] = QStringLiteral("2.0");
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("result")] = result;
    return o;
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

QJsonObject textContent(const QString &text)
{
    QJsonObject c;
    c[QStringLiteral("type")] = QStringLiteral("text");
    c[QStringLiteral("text")] = text;
    return c;
}

} // namespace

McpHandler::McpHandler(TaskApi *api, std::function<QString()> guide, QString version)
    : m_api(api), m_guide(std::move(guide)), m_version(std::move(version))
{
}

QString McpHandler::serverInstructions(const QString &baseUrl)
{
    return QStringLiteral(
               "Agent Logboard is a live task board on the user's desktop that shows the human what "
               "coding/AI agents are doing. Use it for any multi-step job:\n"
               "1. At the start, call list_tasks (agent=<you>, status='active') to resume an unfinished "
               "task instead of creating a duplicate; otherwise create_task with status 'running', your "
               "agent name and, optionally, 'subtasks' (your plan).\n"
               "2. While working, call update_task with progress (0-100) or steps_done, and current_step, "
               "at meaningful milestones (not every tool call). Use add_log for notable findings.\n"
               "3. Finish with update_task status 'done' and a one-paragraph 'result', or 'failed' with "
               "the error. Use 'blocked' when you are waiting for the human.\n"
               "4. Responses can contain 'user_notes' (instructions typed by the human on the board: "
               "follow them) and 'notice' (e.g. the user cancelled the task: stop working on it).\n"
               "Full guide: resource logboard://guide or %1/")
        .arg(baseUrl);
}

QJsonArray McpHandler::toolDefinitions() const
{
    if (m_toolsCache.isEmpty()) {
        QJsonParseError pe;
        const QJsonDocument d = QJsonDocument::fromJson(QByteArray(kToolsJson), &pe);
        if (pe.error != QJsonParseError::NoError)
            qFatal("agent-logboard: invalid built-in tool JSON: %s", qPrintable(pe.errorString()));
        m_toolsCache = d.array();
    }
    return m_toolsCache;
}

HttpResponse McpHandler::handle(const HttpRequest &req, const QString &headerAgent)
{
    QString sessionId = QString::fromLatin1(req.header("mcp-session-id"));

    if (req.method == "DELETE") {
        m_sessions.remove(sessionId);
        return HttpResponse::empty(200);
    }

    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(req.body, &pe);
    if (pe.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isArray()))
        return HttpResponse::json(400, rpcError(QJsonValue(QJsonValue::Null), -32700,
                                                QStringLiteral("Parse error: %1").arg(pe.errorString())));

    const QString incomingSession = sessionId;
    HttpResponse resp;
    if (doc.isArray()) {
        QJsonArray out;
        for (const QJsonValue &v : doc.array()) {
            if (!v.isObject()) {
                out.append(rpcError(QJsonValue(QJsonValue::Null), -32600, QStringLiteral("Invalid Request")));
                continue;
            }
            const QJsonValue r = handleMessage(v.toObject(), &sessionId, headerAgent);
            if (!r.isUndefined())
                out.append(r);
        }
        resp = out.isEmpty() ? HttpResponse::empty(202) : HttpResponse::jsonDoc(200, QJsonDocument(out));
    } else {
        const QJsonValue r = handleMessage(doc.object(), &sessionId, headerAgent);
        resp = r.isUndefined() ? HttpResponse::empty(202) : HttpResponse::json(200, r.toObject());
    }
    if (sessionId != incomingSession && !sessionId.isEmpty())
        resp.extraHeaders.append({QByteArrayLiteral("Mcp-Session-Id"), sessionId.toLatin1()});
    return resp;
}

QJsonValue McpHandler::handleMessage(const QJsonObject &m, QString *sessionId, const QString &headerAgent)
{
    const QString method = m.value(QStringLiteral("method")).toString();
    const bool hasId = m.contains(QStringLiteral("id"));
    const QJsonValue id = m.value(QStringLiteral("id"));

    if (method.isEmpty()) {
        // A response to a server->client request (we never send any) or garbage.
        if (hasId && !m.contains(QStringLiteral("result")) && !m.contains(QStringLiteral("error")))
            return rpcError(id, -32600, QStringLiteral("Invalid Request: missing 'method'"));
        return QJsonValue(QJsonValue::Undefined);
    }
    if (!hasId)
        return QJsonValue(QJsonValue::Undefined); // notification (e.g. notifications/initialized)

    const QJsonObject params = m.value(QStringLiteral("params")).toObject();
    const Session session = m_sessions.value(*sessionId);

    if (method == QLatin1String("initialize")) {
        const QString requested = params.value(QStringLiteral("protocolVersion")).toString();
        const QString version = kSupportedVersions.contains(requested) ? requested : kDefaultVersion;
        Session s;
        s.clientName = params.value(QStringLiteral("clientInfo")).toObject().value(QStringLiteral("name")).toString();
        s.protocolVersion = version;
        *sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_sessions.insert(*sessionId, s);
        // Bound the session table; sessions are only used for default agent names.
        if (m_sessions.size() > 500)
            m_sessions.erase(m_sessions.begin());

        QJsonObject tools;
        tools[QStringLiteral("listChanged")] = false;
        QJsonObject resources;
        resources[QStringLiteral("listChanged")] = false;
        resources[QStringLiteral("subscribe")] = false;
        QJsonObject caps;
        caps[QStringLiteral("tools")] = tools;
        caps[QStringLiteral("resources")] = resources;
        QJsonObject info;
        info[QStringLiteral("name")] = QStringLiteral("agent-logboard");
        info[QStringLiteral("title")] = QStringLiteral("Agent Logboard");
        info[QStringLiteral("version")] = m_version;
        QJsonObject result;
        result[QStringLiteral("protocolVersion")] = version;
        result[QStringLiteral("capabilities")] = caps;
        result[QStringLiteral("serverInfo")] = info;
        result[QStringLiteral("instructions")] = serverInstructions(m_baseUrl);
        return rpcResult(id, result);
    }
    if (method == QLatin1String("ping"))
        return rpcResult(id, QJsonObject());
    if (method == QLatin1String("tools/list")) {
        QJsonObject r;
        r[QStringLiteral("tools")] = toolDefinitions();
        return rpcResult(id, r);
    }
    if (method == QLatin1String("tools/call")) {
        const QString name = params.value(QStringLiteral("name")).toString();
        const QJsonValue argv = params.value(QStringLiteral("arguments"));
        if (!argv.isUndefined() && !argv.isNull() && !argv.isObject())
            return rpcError(id, -32602, QStringLiteral("'arguments' must be an object"));
        QString agent = headerAgent;
        if (agent.isEmpty())
            agent = session.clientName;
        bool unknown = false;
        const QJsonObject result = callTool(name, argv.toObject(), agent,
                                            session.protocolVersion.isEmpty() ? kDefaultVersion : session.protocolVersion,
                                            &unknown);
        if (unknown)
            return rpcError(id, -32602, QStringLiteral("Unknown tool: %1").arg(name));
        return rpcResult(id, result);
    }
    if (method == QLatin1String("resources/list")) {
        QJsonObject res;
        res[QStringLiteral("uri")] = kGuideUri;
        res[QStringLiteral("name")] = QStringLiteral("agent-guide");
        res[QStringLiteral("title")] = QStringLiteral("Agent Logboard guide");
        res[QStringLiteral("description")] = QStringLiteral("How agents should report task progress to Agent Logboard (REST + MCP).");
        res[QStringLiteral("mimeType")] = QStringLiteral("text/markdown");
        QJsonObject r;
        r[QStringLiteral("resources")] = QJsonArray{res};
        return rpcResult(id, r);
    }
    if (method == QLatin1String("resources/read")) {
        const QString uri = params.value(QStringLiteral("uri")).toString();
        if (uri != kGuideUri)
            return rpcError(id, -32002, QStringLiteral("Resource not found: %1").arg(uri));
        QJsonObject c;
        c[QStringLiteral("uri")] = kGuideUri;
        c[QStringLiteral("mimeType")] = QStringLiteral("text/markdown");
        c[QStringLiteral("text")] = m_guide();
        QJsonObject r;
        r[QStringLiteral("contents")] = QJsonArray{c};
        return rpcResult(id, r);
    }
    if (method == QLatin1String("resources/templates/list")) {
        QJsonObject r;
        r[QStringLiteral("resourceTemplates")] = QJsonArray();
        return rpcResult(id, r);
    }
    if (method == QLatin1String("prompts/list")) {
        QJsonObject r;
        r[QStringLiteral("prompts")] = QJsonArray();
        return rpcResult(id, r);
    }
    if (method == QLatin1String("logging/setLevel"))
        return rpcResult(id, QJsonObject());

    return rpcError(id, -32601, QStringLiteral("Method not found: %1").arg(method));
}

QJsonObject McpHandler::callTool(const QString &name, const QJsonObject &args, const QString &defaultAgent,
                                 const QString &protocolVersion, bool *unknownTool)
{
    *unknownTool = false;
    ApiResult r;
    if (name == QLatin1String("create_task"))
        r = m_api->createTask(args, defaultAgent);
    else if (name == QLatin1String("update_task"))
        r = m_api->updateTask(args);
    else if (name == QLatin1String("add_log"))
        r = m_api->addLog(args);
    else if (name == QLatin1String("get_task"))
        r = m_api->getTask(args);
    else if (name == QLatin1String("list_tasks"))
        r = m_api->listTasks(args);
    else if (name == QLatin1String("delete_task"))
        r = m_api->deleteTask(args);
    else {
        *unknownTool = true;
        return {};
    }

    QJsonObject out;
    QJsonArray content;
    if (r.isError()) {
        content.append(textContent(QStringLiteral("Error: %1").arg(r.errorMessage())));
        out[QStringLiteral("content")] = content;
        out[QStringLiteral("isError")] = true;
        return out;
    }

    // Put anything the human said first so the model does not miss it.
    const QJsonArray notes = r.body.value(QStringLiteral("user_notes")).toArray();
    if (!notes.isEmpty()) {
        QStringList lines;
        for (const QJsonValue &n : notes)
            lines << QStringLiteral("- ") + n.toObject().value(QStringLiteral("message")).toString();
        const qint64 tid = qint64(r.body.value(QStringLiteral("task")).toObject().value(QStringLiteral("id")).toDouble());
        content.append(textContent(QStringLiteral("NOTE FROM THE USER on task #%1 (typed in Agent Logboard):\n%2")
                                       .arg(tid)
                                       .arg(lines.join(QLatin1Char('\n')))));
    }
    const QString notice = r.body.value(QStringLiteral("notice")).toString();
    if (!notice.isEmpty())
        content.append(textContent(QStringLiteral("NOTICE: ") + notice));
    content.append(textContent(QString::fromUtf8(QJsonDocument(r.body).toJson(QJsonDocument::Compact))));

    out[QStringLiteral("content")] = content;
    out[QStringLiteral("isError")] = false;
    if (protocolVersion >= QLatin1String("2025-06-18"))
        out[QStringLiteral("structuredContent")] = r.body;
    return out;
}
