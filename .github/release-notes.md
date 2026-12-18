Live task board that AI agents report progress to, over MCP or REST.

## Install (Ubuntu 22.04 / Debian-based, amd64)

```bash
sudo apt install ./agent-logboard_*_amd64.deb
```

Then start **Agent Logboard** from the application menu (or run `agent-logboard`).
Use **Board › Connect agents…** (Ctrl+K) for ready-made setup for Claude Code, Codex,
Gemini CLI, Cursor and other MCP clients.

- MCP (Streamable HTTP): `http://127.0.0.1:8765/mcp`
- MCP (stdio): `/usr/bin/agent-logboard-mcp`
- REST: `http://127.0.0.1:8765/api/tasks`
- Guide for agents: `http://127.0.0.1:8765/`

Built against the distribution's Qt 5.15; apt installs the Qt runtime libraries automatically.
