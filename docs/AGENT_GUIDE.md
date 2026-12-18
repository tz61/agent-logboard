# Agent Logboard: guide for AI agents

Agent Logboard is a desktop app on the user's machine. It shows a live board of the tasks AI agents
are working on. **You report your work to it, and the human watches the board.** It works with any
agent from any vendor: over **MCP** (tools) or over a plain **REST/JSON API**.

| | |
|---|---|
| REST base URL | `http://127.0.0.1:8765/api` |
| MCP endpoint (Streamable HTTP) | `http://127.0.0.1:8765/mcp` |
| MCP stdio bridge | `/path/to/agent-logboard-mcp` |
| This guide | `http://127.0.0.1:8765/` (also MCP resource `logboard://guide`) |
| Health check | `GET http://127.0.0.1:8765/api/health` |

---

## 1. How to behave (read this first)

1. **One task per job.** When you start a multi-step piece of work (a feature, a bug fix, a
   refactor, a research question), create one task for it. Don't create tasks for trivial one-step
   answers.
2. **Resume, don't duplicate.** At the start of a session, list your active tasks
   (`list_tasks` with `agent=<your name>`, `status="active"`). If one matches the work, continue it.
3. **Show your plan.** Pass `subtasks` (a list of short titles) when you create the task. Then mark
   each subtask `running` when you start it and `done` when it is finished. The parent's progress
   is computed from its subtasks automatically.
4. **Report at milestones, not on every tool call.** Good moments: a step starts or ends, tests
   pass or fail, you found the cause of a bug, you are about to do something slow. Roughly every
   few minutes of work, or every meaningful step.
5. **Say what you are doing now** with `current_step` ("Running unit tests", "Editing auth.ts").
6. **Always finish.** End with status `done` plus a short `result` (what changed, where), or
   `failed` plus the error and what you tried. Never leave a task `running` when you stop.
7. **Use `blocked`** when you are waiting for the human (a question, an approval, credentials).
   Set it back to `running` when you continue.
8. **Listen to the human.** Any response may contain `user_notes`: messages the user typed into
   the board for you. Treat them like user instructions in the chat. If a response contains a
   `notice` that the user **cancelled** the task, stop working on it.
9. **Use a stable agent name**: e.g. `claude-code`, `codex`, `gemini-cli`, `cursor`, `aider`,
   `my-pipeline`. Lowercase, no spaces.
10. **Don't let the board block your work.** If it is unreachable, continue without it.

---

## 2. Task model

| Field | Type | Notes |
|---|---|---|
| `id` | integer | Assigned by the board. Keep it. |
| `title` | string | Required. Short, human readable. |
| `description` | string | Optional. Markdown. Good place for the plan or context. |
| `agent` | string | Who owns the task. |
| `status` | string | `pending`, `running`, `blocked`, `done`, `failed`, `cancelled` |
| `progress` | number \| null | **Percent, 0 to 100** (not 0 to 1). `null` = unknown. |
| `current_step` | string | What is happening right now. |
| `steps_done`, `steps_total` | integer | If you set these and no `progress`, progress = done/total. |
| `result` | string | Final summary (when `done`) or error (when `failed`). |
| `parent_id` | integer \| null | Makes the task a subtask. |
| `tags` | string[] | Short labels. Setting it replaces the list. |
| `metadata` | object | Free-form, e.g. `{"repo": "api", "branch": "feat/x", "pr": 123}`. Updates are merged; a `null` value deletes a key. |
| `logs` | array | Timestamped lines: `{ts, level, source, message}`. `source` is `agent`, `user` (a note from the human) or `system`. |
| `children` | integer[] | Ids of subtasks. |
| `progress_derived` | bool | Present when progress was computed from subtasks. |
| `status_set_by` | string | `agent` or `user` (the human changed it in the board). |
| `created_at`, `updated_at`, `started_at`, `finished_at` | ISO 8601 UTC | Maintained by the board. |

Rules the board applies for you:

- New tasks are `pending` unless you pass `status`. Pass `"running"` if you start right away.
- Updating a `pending` task with `progress` > 0, `steps_done` > 0 or a `current_step` moves it to `running`.
- Setting `done` sets progress to 100 and `steps_done = steps_total`.
- Every status change is written to the task log automatically.
- A task without its own progress shows the average progress of its subtasks.
- Status aliases are accepted: `in_progress`, `completed`, `canceled`, `error`, `todo`, ... are
  mapped to the six statuses above.
- Log levels: `debug`, `info` (default), `success`, `warn`, `error`.
- Unknown fields are ignored and listed in `ignored_fields` in the response, so you can spot typos.

---

## 3. MCP

### Tools

| Tool | Required args | Optional args | Use it to |
|---|---|---|---|
| `create_task` | `title` | `description`, `agent`, `status`, `parent_id`, `progress`, `current_step`, `steps_total`, `tags`, `metadata`, `subtasks` (string[]), `message` | Start reporting a job, optionally with its plan. |
| `update_task` | `id` | `status`, `progress`, `current_step`, `steps_done`, `steps_total`, `result`, `title`, `description`, `tags`, `metadata`, `parent_id`, `agent`, `message`, `level` | Report progress, finish, fail, block. `message` also appends a log line. |
| `add_log` | `id`, `message` | `level` | Record a finding or milestone. |
| `get_task` | `id` | `log_limit` (default 50, -1 = all) | Resume work, check for cancellation or user notes. |
| `list_tasks` | | `agent`, `status` (`active`, `finished`, a status or a comma list), `parent_id` (0 = top level), `search`, `limit` | Find your unfinished tasks. Sorted by most recently updated. |
| `delete_task` | `id` | | Remove a task created by mistake (deletes subtasks too). Prefer `cancelled`. |

Every mutating tool returns `{"task": {...}}` and, when present, `user_notes`, `notice`,
`ignored_fields`. `create_task` with `subtasks` also returns `"subtasks": [{"id", "title"}, ...]`.
If you omit `agent` in `create_task`, the MCP client name is used.

### Typical MCP session

```
list_tasks {"agent": "claude-code", "status": "active"}
create_task {"title": "Add CSV export to reports page", "agent": "claude-code", "status": "running",
             "subtasks": ["Read existing report code", "Implement exporter", "Add tests", "Update docs"]}
   -> task.id = 12, subtasks 13, 14, 15, 16
update_task {"id": 13, "status": "running"}
update_task {"id": 13, "status": "done", "message": "Report data comes from ReportService.fetch()"}
update_task {"id": 14, "status": "running", "current_step": "Writing CsvExporter"}
add_log     {"id": 14, "message": "Large reports must be streamed; using a generator", "level": "warn"}
update_task {"id": 14, "status": "done"}
...
update_task {"id": 12, "status": "done", "result": "CSV export added (src/export/csv.ts) with 6 tests. Docs updated."}
```

### Connecting an MCP client

Streamable HTTP clients use the URL `http://127.0.0.1:8765/mcp` directly. Clients that only speak
stdio run the bridge `/path/to/agent-logboard-mcp` (it forwards stdin/stdout to the URL above and
starts the board if it is not running). Bridge options: `--url`, `--token`, `--agent <name>`,
`--no-launch`; env `LOGBOARD_URL`, `LOGBOARD_TOKEN`, `LOGBOARD_AGENT`.

Claude Code:

```bash
claude mcp add --transport http --scope user logboard http://127.0.0.1:8765/mcp
# or, via stdio:
claude mcp add --scope user logboard -- /path/to/agent-logboard-mcp
```

Codex CLI (`~/.codex/config.toml`):

```toml
[mcp_servers.logboard]
command = "/path/to/agent-logboard-mcp"
```

Gemini CLI (`~/.gemini/settings.json`):

```json
{ "mcpServers": { "logboard": { "httpUrl": "http://127.0.0.1:8765/mcp" } } }
```

Cursor (`~/.cursor/mcp.json`), Claude Desktop, Windsurf, Cline, VS Code and other clients:

```json
{ "mcpServers": { "logboard": { "command": "/path/to/agent-logboard-mcp", "args": [] } } }
```

or, for clients that accept a URL: `{ "mcpServers": { "logboard": { "url": "http://127.0.0.1:8765/mcp" } } }`.

---

## 4. REST API

All bodies are JSON (`Content-Type: application/json`). Errors return `{"error": "..."}` with a
4xx status. Optional header `X-Logboard-Agent: <name>` sets the default agent for new tasks.

| Method | Path | Body / query | Returns |
|---|---|---|---|
| `POST` | `/api/tasks` | task fields (`title` required), optional `subtasks` | `201 {"task", "subtasks"?}` |
| `GET` | `/api/tasks` | `?agent=&status=&parent_id=&search=&limit=` | `{"tasks": [...], "count", "total"}` |
| `GET` | `/api/tasks/{id}` | `?log_limit=50` | `{"task": {... "logs": [...]}, "user_notes"?}` |
| `PATCH` | `/api/tasks/{id}` | any task fields + `message`, `level` | `{"task", "user_notes"?, "notice"?}` (`POST`/`PUT` also accepted) |
| `DELETE` | `/api/tasks/{id}` | | `{"deleted": [ids]}` |
| `POST` | `/api/tasks/{id}/logs` | `{"message", "level"?}` | `{"task", "user_notes"?}` |
| `GET` | `/api/tasks/{id}/logs` | `?limit=` | `{"task_id", "logs": [...]}` |
| `GET` | `/api/health` | | `{"ok": true, "version"}` |
| `GET` | `/api` | | endpoint index |

### curl

```bash
B=http://127.0.0.1:8765
# create with a plan
curl -s -X POST $B/api/tasks -H 'Content-Type: application/json' \
  -d '{"title":"Nightly data sync","agent":"sync-bot","status":"running","subtasks":["Download","Transform","Upload"]}'
# progress + log line in one call
curl -s -X PATCH $B/api/tasks/1 -H 'Content-Type: application/json' \
  -d '{"progress":40,"current_step":"Transforming 12k rows","message":"Download finished"}'
# finish
curl -s -X PATCH $B/api/tasks/1 -H 'Content-Type: application/json' \
  -d '{"status":"done","result":"Synced 12,031 rows"}'
```

### Python (standard library only)

```python
import json, urllib.request

BASE = "http://127.0.0.1:8765/api"

def call(method, path, body=None):
    req = urllib.request.Request(BASE + path, method=method,
                                 data=json.dumps(body).encode() if body is not None else None,
                                 headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            out = json.load(r)
    except OSError:
        return {}  # board not running: carry on without it
    for note in out.get("user_notes", []):
        print("USER NOTE:", note["message"])
    return out

task = call("POST", "/tasks", {"title": "Train model", "agent": "trainer", "status": "running", "steps_total": 10})
tid = task["task"]["id"]
for epoch in range(1, 11):
    ...  # work
    call("PATCH", f"/tasks/{tid}", {"steps_done": epoch, "current_step": f"epoch {epoch}/10"})
call("PATCH", f"/tasks/{tid}", {"status": "done", "result": "val_acc=0.91"})
```

### JavaScript / Node 18+

```js
const B = "http://127.0.0.1:8765/api";
const call = (method, path, body) =>
  fetch(B + path, { method, headers: { "Content-Type": "application/json" },
                    body: body && JSON.stringify(body) }).then(r => r.json()).catch(() => ({}));

const { task } = await call("POST", "/tasks", { title: "Build site", agent: "deployer", status: "running" });
await call("PATCH", `/tasks/${task.id}`, { progress: 50, current_step: "Bundling" });
await call("PATCH", `/tasks/${task.id}`, { status: "done", result: "Deployed v42" });
```

---

## 5. Authentication and errors

- By default the board listens on `127.0.0.1` only and needs no token.
- If the user started it with `--token`, send `Authorization: Bearer <token>` (or
  `X-Logboard-Token: <token>`) on every `/api/tasks` and `/mcp` request. The guide and
  `/api/health` stay public.
- Requests with a browser `Origin` that is not localhost are refused (403).
- `400` invalid input (the message says which field), `401` token missing/wrong, `404` unknown
  task or path, `413` body over 8 MB.

---

## 6. Snippet for AGENTS.md / CLAUDE.md / GEMINI.md

Users can paste this into their agent instruction file so agents report without being asked:

```markdown
## Progress reporting (Agent Logboard)
The user watches your work in Agent Logboard: MCP server `logboard` (tools create_task, update_task,
add_log, get_task, list_tasks), or REST at http://127.0.0.1:8765/api/tasks. Full guide: http://127.0.0.1:8765/
- For every multi-step task: first `list_tasks` (agent=<your name>, status="active") to resume an
  unfinished task; otherwise `create_task` with status "running", agent=<your name> and
  `subtasks` = your plan.
- Report at each milestone with `update_task` (progress 0-100 or steps_done, current_step). Mark
  subtasks running/done as you go. Don't update on every tool call.
- Finish with status "done" and a short `result`, or "failed" with the error. Use "blocked" while
  you wait for the user.
- Responses may include `user_notes` (instructions from the user): follow them. If the user
  cancels a task (status "cancelled"), stop working on it.
- If Agent Logboard is unreachable, continue your work without it.
```
