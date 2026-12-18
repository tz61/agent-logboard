# Agent Logboard

[![build](https://github.com/tz61/agent-logboard/actions/workflows/build.yml/badge.svg)](https://github.com/tz61/agent-logboard/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/tz61/agent-logboard)](https://github.com/tz61/agent-logboard/releases)

一个本地桌面任务看板(C++ / Qt / CMake)。**任何厂商的 AI agent**(Claude Code、Codex、Gemini CLI、
Cursor、自己写的脚本……)都可以通过 **MCP** 或 **REST/JSON** 接口在上面创建任务、汇报进度、写日志、
结束任务；你在窗口里实时看到所有 agent 在干什么，还可以反过来给 agent 留言或取消任务。

![screenshot](docs/screenshot.png)

## 功能

- **任务树**:任务 → 子任务(agent 一次调用就能把计划作为子任务建好),父任务进度自动按子任务汇总
- **状态**:`pending / running / blocked / done / failed / cancelled`,也接受各家 agent 的常见叫法
  (`in_progress`、`completed`、`canceled`……)
- **进度**:百分比，或 `steps_done / steps_total` 自动换算；`current_step` 显示"现在在做什么"
- **活动日志**:每个任务带时间线(debug/info/success/warn/error),状态变化自动记录
- **双向沟通**:你在窗口里给任务写 *note*,agent 下一次更新时会在返回结果里收到 `user_notes`;
  你在窗口里把任务设为 *cancelled*,agent 会收到 `notice` 让它停下
- **提醒**:任务变成 blocked / failed 时任务栏闪烁提示;运行中但超过 10 分钟没更新的任务标橙色
- **接口**:REST API + MCP(Streamable HTTP)+ stdio 桥接程序(给只支持 stdio 的 MCP 客户端)
- **给 agent 的文档**:内置并通过 `GET /` 和 MCP 资源 `logboard://guide` 提供,URL/路径会自动替换成本机实际值
- **持久化**:JSON 文件(`~/.local/share/agent-logboard/tasks.json`),原子写入
- **Headless 模式**:没有桌面时也能只跑服务(`--headless`)

## 安装(.deb)

从 [Releases](https://github.com/tz61/agent-logboard/releases) 下载 `agent-logboard_<版本>_amd64.deb`,然后：

```bash
sudo apt install ./agent-logboard_0.1.0_amd64.deb
```

装好后在应用菜单里搜 **Agent Logboard** 打开(可以固定到 Dock)。包里有：

| 路径 | 内容 |
|---|---|
| `/usr/bin/agent-logboard` | 看板窗口 + HTTP 服务(REST + MCP)。重复打开只会把已有窗口调到前面 |
| `/usr/bin/agent-logboard-mcp` | stdio ↔ HTTP 的 MCP 桥接；看板没开时会自动把它拉起来 |
| `/usr/share/applications/agent-logboard.desktop` | 应用菜单入口 |
| `/usr/share/icons/hicolor/*/apps/agent-logboard.png` | 图标 |
| `/usr/share/doc/agent-logboard/` | README、AGENT_GUIDE、copyright |

deb 是用发行版自带的 Qt 5.15 编译的,apt 会自动装好 Qt 运行库。在 Ubuntu 22.04 上测试过。
卸载：`sudo apt remove agent-logboard`(任务数据在 `~/.local/share/agent-logboard/`,不会被删除)。

## 从源码构建

需要 CMake ≥ 3.16、C++17 编译器、Qt 6(推荐)或 Qt 5.15,只用到 Core / Network / Widgets 模块。

```bash
# Qt 6(例如官方安装器装在 ~/Qt/6.11.3/gcc_64)
cmake -S . -B build -DCMAKE_PREFIX_PATH=$HOME/Qt/6.11.3/gcc_64
cmake --build build -j
```

```bash
# 或者用系统自带的 Qt 5.15(sudo apt install qtbase5-dev)
cmake -S . -B build -DLOGBOARD_QT_VERSION=5
cmake --build build -j
```

自己打 deb(要用发行版的 Qt 编译，这样依赖才能自动生成):

```bash
cmake -S . -B build-deb -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DLOGBOARD_QT_VERSION=5
cmake --build build-deb -j
cd build-deb && cpack -G DEB
```

推送 `v*` tag 时,GitHub Actions 会在 Ubuntu 22.04 上编译、跑测试、打 deb 并挂到对应的 Release 上。

## 运行

```bash
agent-logboard          # 装了 deb
./build/agent-logboard  # 源码构建
```

默认监听 `http://127.0.0.1:8765`(只监听本机)。

| 参数 | 环境变量 | 默认 |
|---|---|---|
| `--port` | `LOGBOARD_PORT` | `8765` |
| `--host` | `LOGBOARD_HOST` | `127.0.0.1` |
| `--token` | `LOGBOARD_TOKEN` | 无(设置后 API/MCP 需要 `Authorization: Bearer <token>`) |
| `--data` | `LOGBOARD_DATA` | `~/.local/share/agent-logboard/tasks.json` |
| `--headless` | | 不开窗口，只提供服务 |

## 接入 agent

窗口里 **Board › Connect agents…**(Ctrl+K)会给出带本机真实路径、可一键复制的配置。常见几种:

**Claude Code**

```bash
claude mcp add --transport http --scope user logboard http://127.0.0.1:8765/mcp
```

**Codex CLI**(`~/.codex/config.toml`)

```toml
[mcp_servers.logboard]
command = "/usr/bin/agent-logboard-mcp"
```

**Gemini CLI**(`~/.gemini/settings.json`)

```json
{ "mcpServers": { "logboard": { "httpUrl": "http://127.0.0.1:8765/mcp" } } }
```

**Cursor / Claude Desktop / 其他 MCP 客户端**

```json
{ "mcpServers": { "logboard": { "command": "/usr/bin/agent-logboard-mcp" } } }
```

**不支持 MCP 的程序**:直接用 REST:

```bash
curl -s -X POST http://127.0.0.1:8765/api/tasks -H 'Content-Type: application/json' \
  -d '{"title":"Nightly sync","agent":"sync-bot","status":"running","steps_total":3}'
curl -s -X PATCH http://127.0.0.1:8765/api/tasks/1 -H 'Content-Type: application/json' \
  -d '{"steps_done":2,"current_step":"Uploading","message":"Transform finished"}'
```

### 让 agent 主动汇报

接好 MCP 后，agent 能看到工具和服务器自带的使用说明，但想让它**每次都主动汇报**,最好把
[docs/AGENT_GUIDE.md](docs/AGENT_GUIDE.md) 第 6 节那段 snippet 粘到项目(或全局)的
`AGENTS.md` / `CLAUDE.md` / `GEMINI.md` 里。窗口菜单 **Board › Copy agent instructions** 可以一键复制。

## 给 agent 的文档

[docs/AGENT_GUIDE.md](docs/AGENT_GUIDE.md) 是写给 agent 看的完整说明(英文，各家模型都读得最准):
行为约定、任务字段、6 个 MCP 工具、REST 端点、curl / Python / Node 示例、鉴权和错误码。
它会被编进程序里，运行时可以通过下面几种方式拿到：

- `GET http://127.0.0.1:8765/`(也可以用 `/docs`、`/llms.txt`)
- MCP 资源 `logboard://guide`
- MCP `initialize` 返回的 `instructions` 里有精简版

MCP 工具：`create_task`、`update_task`、`add_log`、`get_task`、`list_tasks`、`delete_task`。

## 测试与演示

```bash
python3 tests/smoke_test.py build                  # 端到端测试:REST、MCP、stdio 桥接、鉴权、持久化
python3 examples/demo_agents.py                    # 模拟 5 个不同厂商的 agent 往看板上汇报
```

`tests/smoke_test.py` 会在随机端口、临时数据文件上起一个 headless 实例，不影响你正在用的看板。

开发用截图工具(不在窗口里截屏，用 Qt offscreen 渲染):

```bash
cmake -S . -B build -DLOGBOARD_BUILD_TOOLS=ON && cmake --build build -j
QT_QPA_PLATFORM=offscreen ./build/logboard-screenshot ~/.local/share/agent-logboard/tasks.json out.png [task-id]
```

## 结构

```
src/core/      Task 模型、TaskStore(内存 + JSON 持久化)、TaskApi(REST 和 MCP 共用的 JSON 操作层)
src/server/    HttpServer(基于 QTcpServer 的精简 HTTP/1.1)、Router(REST 路由)、McpHandler(MCP JSON-RPC)
src/gui/       MainWindow(任务树 + 详情 + 日志 + 留言)、ConnectDialog、Style
bridge/        agent-logboard-mcp(stdio 桥接)
docs/          AGENT_GUIDE.md(给 agent 的文档，编译进程序)
resources/     .desktop、hicolor 图标、Qt 资源
tests/ examples/ tools/
.github/       CI:编译 + 测试 + 打 deb + 发布 Release
```

REST 和 MCP 都只是 `TaskApi` 的薄封装，所以两种协议的行为完全一致。

## 许可

MIT,见 [LICENSE](LICENSE)。Qt 以 LGPL v3 动态链接。

## 安全

- 默认只监听 `127.0.0.1`。如果用 `--host 0.0.0.0` 暴露到局域网，请同时加 `--token`。
- 浏览器发来的、`Origin` 不是 localhost 的请求一律拒绝(防止网页通过 DNS rebinding 操作看板)。
- 请求体上限 8 MB,每个任务最多保留 2000 条日志。
