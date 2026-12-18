#pragma once

#include "TaskStore.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

struct ApiResult {
    int status = 200; // HTTP-style status code
    QJsonObject body;

    bool isError() const { return status >= 400; }
    QString errorMessage() const { return body.value(QStringLiteral("error")).toString(); }

    static ApiResult ok(const QJsonObject &body, int status = 200);
    static ApiResult error(int status, const QString &message);
};

// The single JSON-in / JSON-out implementation of every operation. REST and MCP are thin
// adapters over this class, so both protocols behave identically.
class TaskApi
{
public:
    explicit TaskApi(TaskStore *store);

    ApiResult createTask(const QJsonObject &args, const QString &defaultAgent);
    ApiResult updateTask(const QJsonObject &args);
    ApiResult addLog(const QJsonObject &args);
    ApiResult getTask(const QJsonObject &args);
    ApiResult listTasks(const QJsonObject &args);
    ApiResult deleteTask(const QJsonObject &args);

    // logLimit: 0 = no logs, < 0 = all logs, n = last n logs.
    QJsonObject taskJson(const Task &t, int logLimit) const;

    TaskStore *store() const { return m_store; }

private:
    QString applyFields(Task &t, const QJsonObject &a, bool isCreate) const;
    bool resolveId(const QJsonObject &a, qint64 *id, ApiResult *err) const;
    QJsonArray deliverUserNotes(qint64 id);
    ApiResult mutationResponse(qint64 id, const QJsonObject &args, const QSet<QString> &known, int status = 200);

    TaskStore *m_store;
};
