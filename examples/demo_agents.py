#!/usr/bin/env python3
"""Simulates a few agents from different vendors reporting to Agent Logboard over REST.

    python3 examples/demo_agents.py [--url http://127.0.0.1:8765] [--fast]

Standard library only. Run it with the board open to see tasks appear and progress live.
"""
import argparse
import json
import random
import threading
import time
import urllib.request

parser = argparse.ArgumentParser()
parser.add_argument("--url", default="http://127.0.0.1:8765")
parser.add_argument("--fast", action="store_true", help="no delays (just populate the board)")
args = parser.parse_args()
API = args.url.rstrip("/") + "/api"


def call(method, path, body=None):
    req = urllib.request.Request(API + path, method=method, headers={"Content-Type": "application/json"},
                                 data=None if body is None else json.dumps(body).encode())
    with urllib.request.urlopen(req, timeout=5) as r:
        out = json.load(r)
    for note in out.get("user_notes", []):
        print(f"[{path}] note from user: {note['message']}")
    return out


def pause(a, b):
    if not args.fast:
        time.sleep(random.uniform(a, b))


def coder():
    r = call("POST", "/tasks", {
        "title": "Add OAuth2 login to the web app", "agent": "claude-code", "status": "running",
        "description": "Replace the session-cookie login with OAuth2 (GitHub + Google).\n\n"
                       "**Plan**\n1. Read current auth flow\n2. Add provider config\n3. Callback handler\n4. Tests",
        "tags": ["backend", "auth"], "metadata": {"repo": "webapp", "branch": "feat/oauth2"},
        "subtasks": ["Read current auth flow", "Add provider config", "Implement callback handler", "Write tests"]})
    subs = [s["id"] for s in r["subtasks"]]
    msgs = [["auth/session.ts owns login; middleware in server/auth.ts"],
            ["Added GITHUB_CLIENT_ID / GOOGLE_CLIENT_ID to config schema"],
            ["Callback validates state param", "Token exchange done, storing refresh tokens encrypted"],
            ["14 tests added", "All tests pass"]]
    for i, sid in enumerate(subs):
        out = call("PATCH", f"/tasks/{sid}", {"status": "running"})
        if out["task"]["status"] == "cancelled":
            return
        for m in msgs[i]:
            pause(1.5, 3)
            call("POST", f"/tasks/{sid}/logs", {"message": m, "level": "success" if "pass" in m else "info"})
        if args.fast and i == 2:
            call("PATCH", f"/tasks/{sid}", {"current_step": "Handling token refresh edge cases", "progress": 60})
            return
        call("PATCH", f"/tasks/{sid}", {"status": "done"})
    call("PATCH", f"/tasks/{r['task']['id']}", {"status": "done", "result": "OAuth2 login with GitHub and Google. 14 new tests."})


def trainer():
    r = call("POST", "/tasks", {"title": "Fine-tune classifier on support tickets", "agent": "codex",
                                "status": "running", "steps_total": 12, "tags": ["ml"],
                                "metadata": {"gpu": "A100", "dataset": "tickets-v3"}})
    tid = r["task"]["id"]
    for epoch in range(1, 13):
        pause(1, 2)
        loss = 1.2 * (0.8 ** epoch)
        call("PATCH", f"/tasks/{tid}", {"steps_done": epoch, "current_step": f"Epoch {epoch}/12 (loss {loss:.3f})"})
        if epoch == 7:
            call("POST", f"/tasks/{tid}/logs", {"message": "Validation loss plateaued; lowering LR", "level": "warn"})
            if args.fast:
                return


def researcher():
    r = call("POST", "/tasks", {"title": "Compare vector databases for RAG", "agent": "gemini-cli", "status": "running",
                                "current_step": "Reading benchmarks"})
    tid = r["task"]["id"]
    pause(3, 5)
    call("PATCH", f"/tasks/{tid}", {"status": "blocked", "current_step": "Waiting for user",
                                    "message": "Need to know: self-hosted only, or is a managed service OK?", "level": "warn"})


def failing_ci():
    r = call("POST", "/tasks", {"title": "Release v2.4.0", "agent": "ci-bot", "status": "running", "steps_total": 3,
                                "current_step": "Building"})
    tid = r["task"]["id"]
    pause(2, 3)
    call("PATCH", f"/tasks/{tid}", {"steps_done": 1, "current_step": "Running integration tests"})
    pause(2, 3)
    call("PATCH", f"/tasks/{tid}", {"status": "failed", "result": "integration test test_checkout_flow timed out after 300s",
                                    "message": "test_checkout_flow: timeout", "level": "error"})


def done_task():
    r = call("POST", "/tasks", {"title": "Update dependencies", "agent": "cursor", "status": "running"})
    pause(1, 2)
    call("PATCH", f"/tasks/{r['task']['id']}", {"status": "done", "result": "Bumped 23 packages, no breaking changes."})


threads = [threading.Thread(target=f) for f in (done_task, failing_ci, researcher, trainer, coder)]
for t in threads:
    t.start()
    if args.fast:
        t.join()
for t in threads:
    t.join()
print("demo finished")
