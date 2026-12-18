#!/usr/bin/env python3
"""End-to-end smoke test: starts a headless board on a free port with a temp data file and
exercises the REST API, the MCP endpoint (HTTP) and the stdio bridge.

Usage: python3 tests/smoke_test.py [build_dir]     (default: ./build)
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

BUILD = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build")
BOARD = os.path.join(BUILD, "agent-logboard")
BRIDGE = os.path.join(BUILD, "agent-logboard-mcp")

failures = 0


def check(cond, what):
    global failures
    print(("  ok   " if cond else "  FAIL ") + what)
    if not cond:
        failures += 1


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def http(method, url, body=None, headers=None):
    data = None if body is None else (body if isinstance(body, bytes) else json.dumps(body).encode())
    h = {"Content-Type": "application/json"}
    h.update(headers or {})
    req = urllib.request.Request(url, data=data, method=method, headers=h)
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            raw = r.read()
            try:
                return r.status, dict(r.headers), json.loads(raw)
            except ValueError:
                return r.status, dict(r.headers), raw
    except urllib.error.HTTPError as e:
        raw = e.read()
        try:
            return e.code, dict(e.headers), json.loads(raw)
        except ValueError:
            return e.code, dict(e.headers), raw


def start_board(port, data, extra=()):
    p = subprocess.Popen([BOARD, "--headless", "--port", str(port), "--data", data, *extra],
                         stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    for _ in range(50):
        try:
            http("GET", f"http://127.0.0.1:{port}/api/health")
            return p
        except OSError:
            time.sleep(0.1)
    raise SystemExit("board did not start")


def main():
    tmp = tempfile.mkdtemp(prefix="logboard-test-")
    data = os.path.join(tmp, "tasks.json")
    port = free_port()
    B = f"http://127.0.0.1:{port}"
    board = start_board(port, data)
    try:
        print("REST")
        st, _, body = http("GET", B + "/")
        check(st == 200 and b"Agent Logboard" in body and f"127.0.0.1:{port}".encode() in body, "guide served with real URL")
        st, _, body = http("POST", B + "/api/tasks", {"title": "Parent", "agent": "tester", "status": "running",
                                                      "subtasks": ["A", {"title": "B", "description": "bee"}]})
        check(st == 201 and body["task"]["status"] == "running" and len(body["subtasks"]) == 2, "create with subtasks")
        pid = body["task"]["id"]
        a, b = body["subtasks"][0]["id"], body["subtasks"][1]["id"]
        st, _, body = http("PATCH", f"{B}/api/tasks/{a}", {"status": "completed", "bogus": 1})
        check(st == 200 and body["task"]["status"] == "done" and body["task"]["progress"] == 100, "status alias + done=100%")
        check(body.get("ignored_fields") == ["bogus"], "unknown fields reported")
        st, _, body = http("GET", f"{B}/api/tasks/{pid}")
        check(body["task"]["progress"] == 50 and body["task"].get("progress_derived"), "parent progress derived from subtasks")
        st, _, body = http("PATCH", f"{B}/api/tasks/{b}", {"current_step": "working"})
        check(body["task"]["status"] == "running", "current_step implicitly starts pending task")
        st, _, body = http("PATCH", f"{B}/api/tasks/{b}", {"steps_total": 4, "steps_done": 1, "message": "1 of 4", "level": "warning"})
        check(body["task"]["progress"] == 25, "progress from steps")
        st, _, body = http("GET", f"{B}/api/tasks/{b}/logs")
        check(body["logs"][-1]["message"] == "1 of 4" and body["logs"][-1]["level"] == "warn", "log via update message")
        st, _, body = http("POST", f"{B}/api/tasks/{b}/logs", {"message": "found it", "level": "success"})
        check(st == 200 and body["task"]["log_count"] >= 3, "add log")
        st, _, body = http("PATCH", f"{B}/api/tasks/{b}", {"progress": "abc"})
        check(st == 400 and "progress" in body["error"], "validation error")
        st, _, body = http("PATCH", f"{B}/api/tasks/{pid}", {"parent_id": a})
        check(st == 400 and "cycle" in body["error"], "cycle prevented")
        st, _, body = http("GET", f"{B}/api/tasks/999")
        check(st == 404, "404 for unknown task")
        st, _, body = http("GET", f"{B}/api/tasks?agent=TESTER&status=active")
        check(st == 200 and body["count"] == 2, "list filter agent+active")
        st, _, body = http("GET", f"{B}/api/tasks?parent_id={pid}")
        check(body["count"] == 2, "list children")
        st, _, _ = http("POST", B + "/api/tasks", {"title": "x"}, {"Origin": "http://evil.example"})
        check(st == 403, "foreign Origin refused")
        st, _, body = http("POST", B + "/api/tasks", b'{"title": "chunk me"}', {"Transfer-Encoding": "chunked"})
        check(st == 201 and body["task"]["agent"] == "unknown", "chunked body accepted")
        st, _, body = http("POST", B + "/api/tasks", {"title": "big", "description": "x" * 5000}, {"X-Logboard-Agent": "hdr-agent"})
        check(st == 201 and body["task"]["agent"] == "hdr-agent", "X-Logboard-Agent header + large body")

        print("MCP over HTTP")
        st, hdr, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "smoke-client", "version": "1"}}})
        sid = hdr.get("Mcp-Session-Id")
        check(st == 200 and body["result"]["serverInfo"]["name"] == "agent-logboard" and sid, "initialize + session id")
        check("create_task" in body["result"]["instructions"], "server instructions present")
        H = {"Mcp-Session-Id": sid}
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "method": "notifications/initialized"}, H)
        check(st == 202, "notification -> 202")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 2, "method": "tools/list"}, H)
        names = [t["name"] for t in body["result"]["tools"]]
        check(names == ["create_task", "update_task", "add_log", "get_task", "list_tasks", "delete_task"], "tools/list")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {
            "name": "create_task", "arguments": {"title": "MCP task", "status": "running"}}}, H)
        res = body["result"]
        mid = res["structuredContent"]["task"]["id"]
        check(not res["isError"] and res["structuredContent"]["task"]["agent"] == "smoke-client", "create_task defaults agent to client name")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {
            "name": "update_task", "arguments": {"id": mid, "status": "nope"}}}, H)
        check(body["result"]["isError"] and "invalid status" in body["result"]["content"][0]["text"], "tool error -> isError")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 5, "method": "tools/call", "params": {"name": "nope"}}, H)
        check(body["error"]["code"] == -32602, "unknown tool -> -32602")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 6, "method": "resources/read", "params": {"uri": "logboard://guide"}}, H)
        check("Agent Logboard" in body["result"]["contents"][0]["text"], "guide resource")
        st, _, body = http("POST", B + "/mcp", [{"jsonrpc": "2.0", "id": 7, "method": "ping"},
                                                 {"jsonrpc": "2.0", "method": "notifications/x"}], H)
        check(isinstance(body, list) and len(body) == 1 and body[0]["id"] == 7, "batch")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 8, "method": "foo/bar"}, H)
        check(body["error"]["code"] == -32601, "unknown method -> -32601")

        print("stdio bridge")
        msgs = [
            {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-03-26", "capabilities": {}, "clientInfo": {"name": "bridge-client", "version": "1"}}},
            {"jsonrpc": "2.0", "method": "notifications/initialized"},
            {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "create_task", "arguments": {"title": "via bridge"}}},
            {"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "list_tasks", "arguments": {"search": "bridge"}}},
        ]
        out = subprocess.run([BRIDGE, "--url", B + "/mcp", "--no-launch"], input="\n".join(json.dumps(m) for m in msgs) + "\n",
                             capture_output=True, text=True, timeout=20)
        lines = [json.loads(l) for l in out.stdout.splitlines() if l.strip()]
        check([l.get("id") for l in lines] == [1, 2, 3], "bridge answers requests only, in order")
        check(lines[0]["result"]["protocolVersion"] == "2025-03-26", "version negotiation")
        created = json.loads(lines[1]["result"]["content"][-1]["text"])
        check(created["task"]["agent"] == "bridge-client" and "structuredContent" not in lines[1]["result"],
              "bridge keeps session (agent name) / no structuredContent for old protocol")
        check(json.loads(lines[2]["result"]["content"][-1]["text"])["count"] == 1, "list via bridge")

        dead = free_port()
        out = subprocess.run([BRIDGE, "--url", f"http://127.0.0.1:{dead}/mcp", "--no-launch"],
                             input=json.dumps(msgs[0]) + "\n", capture_output=True, text=True, timeout=20)
        err = json.loads(out.stdout.strip() or "{}")
        check(err.get("error", {}).get("code") == -32000 and err.get("id") == 1, "board down -> JSON-RPC error")

        print("user notes, cancellation, auth, persistence")
        # Simulate a note typed in the GUI by editing the data file is not possible while running;
        # deliver via the store through a second board instance below.
        st, _, body = http("DELETE", f"{B}/api/tasks/{pid}")
        check(sorted(body["deleted"]) == sorted([a, b, pid]), "delete removes subtree")
    finally:
        board.terminate()
        board.wait(5)

    # Persistence + user note delivery: write a note into the saved file, restart, update.
    with open(data) as f:
        saved = json.load(f)
    check(any(t["title"] == "MCP task" for t in saved["tasks"]), "data saved on SIGTERM")
    t = next(t for t in saved["tasks"] if t["title"] == "MCP task")
    t["logs"].append({"ts": "2026-01-01T00:00:00.000Z", "level": "info", "source": "user", "message": "also update README", "delivered": False})
    t["status"], t["status_set_by"] = "cancelled", "user"
    with open(data, "w") as f:
        json.dump(saved, f)
    board = start_board(port, data, ["--token", "s3cret"])
    try:
        st, _, _ = http("GET", f"{B}/api/tasks")
        check(st == 401, "token required")
        st, _, body = http("GET", f"{B}/api/health")
        check(st == 200, "health stays public")
        st, _, body = http("POST", B + "/mcp", {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {
            "name": "add_log", "arguments": {"id": t["id"], "message": "progress"}}}, {"Authorization": "Bearer s3cret"})
        texts = [c["text"] for c in body["result"]["content"]]
        check(any("also update README" in x for x in texts) and any("NOTICE" in x for x in texts), "user note + cancel notice delivered via MCP")
        st, _, body = http("GET", f"{B}/api/tasks/{t['id']}", headers={"Authorization": "Bearer s3cret"})
        check("user_notes" not in body, "note delivered only once")
    finally:
        board.terminate()
        board.wait(5)

    print(f"\n{'ALL PASSED' if failures == 0 else f'{failures} FAILED'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
