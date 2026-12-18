#include "ConnectDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {

struct Snippet {
    QString caption;
    QString code;
};

QWidget *codeBlock(const QString &code, QWidget *parent)
{
    auto *box = new QWidget(parent);
    auto *lay = new QHBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *edit = new QPlainTextEdit(code, box);
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    const int lines = code.count(QLatin1Char('\n')) + 1;
    const int h = edit->fontMetrics().lineSpacing() * qMin(lines, 14) + 18;
    edit->setFixedHeight(h + (lines > 1 ? 4 : 8));
    auto *copy = new QPushButton(QObject::tr("Copy"), box);
    copy->setAutoDefault(false);
    QObject::connect(copy, &QPushButton::clicked, copy, [copy, code] {
        QApplication::clipboard()->setText(code);
        copy->setText(QObject::tr("Copied"));
        QTimer::singleShot(1500, copy, [copy] { copy->setText(QObject::tr("Copy")); });
    });
    lay->addWidget(edit, 1);
    lay->addWidget(copy, 0, Qt::AlignTop);
    return box;
}

QWidget *page(const QString &intro, const QList<Snippet> &snippets, QWidget *parent)
{
    auto *scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget(scroll);
    auto *lay = new QVBoxLayout(inner);
    lay->setContentsMargins(12, 12, 12, 12);
    lay->setSpacing(8);
    if (!intro.isEmpty()) {
        auto *l = new QLabel(intro, inner);
        l->setWordWrap(true);
        l->setTextFormat(Qt::RichText);
        l->setOpenExternalLinks(true);
        l->setTextInteractionFlags(Qt::TextBrowserInteraction);
        lay->addWidget(l);
    }
    for (const Snippet &s : snippets) {
        if (!s.caption.isEmpty()) {
            auto *l = new QLabel(s.caption, inner);
            l->setWordWrap(true);
            l->setTextFormat(Qt::RichText);
            l->setContentsMargins(0, 6, 0, 0);
            lay->addWidget(l);
        }
        lay->addWidget(codeBlock(s.code, inner));
    }
    lay->addStretch(1);
    scroll->setWidget(inner);
    return scroll;
}

QString jsonEscape(const QString &s)
{
    QString o = s;
    o.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
    o.replace(QLatin1Char('"'), QLatin1String("\\\""));
    return o;
}

} // namespace

QString ConnectDialog::agentInstructions(const ServerInfo &info)
{
    return QStringLiteral(
               "## Progress reporting (Agent Logboard)\n"
               "The user watches your work in Agent Logboard: MCP server `logboard` (tools create_task, "
               "update_task, add_log, get_task, list_tasks), or REST at %1/api/tasks. Full guide: %1/\n"
               "- For every multi-step task: first `list_tasks` (agent=<your name>, status=\"active\") to "
               "resume an unfinished task; otherwise `create_task` with status \"running\", agent=<your "
               "name> and `subtasks` = your plan.\n"
               "- Report at each milestone with `update_task` (progress 0-100 or steps_done, current_step). "
               "Mark subtasks running/done as you go. Don't update on every tool call.\n"
               "- Finish with status \"done\" and a short `result`, or \"failed\" with the error. Use "
               "\"blocked\" while you wait for the user.\n"
               "- Responses may include `user_notes` (instructions from the user): follow them. If the user "
               "cancels a task (status \"cancelled\"), stop working on it.\n"
               "- If Agent Logboard is unreachable, continue your work without it.\n")
        .arg(info.baseUrl);
}

ConnectDialog::ConnectDialog(const ServerInfo &info, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Connect agents"));
    resize(760, 560);

    const bool tok = !info.token.isEmpty();
    const QString bearer = QStringLiteral("Bearer ") + info.token;
    auto *tabs = new QTabWidget(this);

    // --- Claude Code
    {
        QString http = QStringLiteral("claude mcp add --transport http --scope user logboard %1").arg(info.mcpUrl);
        if (tok)
            http += QStringLiteral(" --header \"Authorization: %1\"").arg(bearer);
        QString stdio = QStringLiteral("claude mcp add --scope user logboard -- \"%1\"").arg(info.bridgePath);
        if (tok)
            stdio = QStringLiteral("claude mcp add --scope user -e LOGBOARD_TOKEN=%1 logboard -- \"%2\"").arg(info.token, info.bridgePath);
        tabs->addTab(page(tr("Run once in a terminal. <code>--scope user</code> makes the board available in every project."),
                          {{tr("Streamable HTTP (recommended):"), http},
                           {tr("Or through the stdio bridge (starts the board automatically if it is not running):"), stdio}},
                          tabs),
                     QStringLiteral("Claude Code"));
    }
    // --- Codex CLI
    {
        QString toml = QStringLiteral("[mcp_servers.logboard]\ncommand = \"%1\"\n").arg(jsonEscape(info.bridgePath));
        if (!info.defaultPort)
            toml += QStringLiteral("args = [\"--url\", \"%1\"]\n").arg(info.mcpUrl);
        if (tok)
            toml += QStringLiteral("env = { LOGBOARD_TOKEN = \"%1\" }\n").arg(info.token);
        tabs->addTab(page(tr("Add to <code>~/.codex/config.toml</code>:"), {{QString(), toml}}, tabs),
                     QStringLiteral("Codex CLI"));
    }
    // --- Gemini CLI
    {
        QString json = QStringLiteral("{\n  \"mcpServers\": {\n    \"logboard\": {\n      \"httpUrl\": \"%1\"").arg(info.mcpUrl);
        if (tok)
            json += QStringLiteral(",\n      \"headers\": { \"Authorization\": \"%1\" }").arg(bearer);
        json += QStringLiteral("\n    }\n  }\n}");
        tabs->addTab(page(tr("Merge into <code>~/.gemini/settings.json</code>:"), {{QString(), json}}, tabs),
                     QStringLiteral("Gemini CLI"));
    }
    // --- Generic
    {
        QString cmd = QStringLiteral("{\n  \"mcpServers\": {\n    \"logboard\": {\n      \"command\": \"%1\",\n      \"args\": [")
                          .arg(jsonEscape(info.bridgePath));
        if (!info.defaultPort)
            cmd += QStringLiteral("\"--url\", \"%1\"").arg(info.mcpUrl);
        cmd += QStringLiteral("]");
        if (tok)
            cmd += QStringLiteral(",\n      \"env\": { \"LOGBOARD_TOKEN\": \"%1\" }").arg(info.token);
        cmd += QStringLiteral("\n    }\n  }\n}");
        QString url = QStringLiteral("{\n  \"mcpServers\": {\n    \"logboard\": {\n      \"url\": \"%1\"").arg(info.mcpUrl);
        if (tok)
            url += QStringLiteral(",\n      \"headers\": { \"Authorization\": \"%1\" }").arg(bearer);
        url += QStringLiteral("\n    }\n  }\n}");
        tabs->addTab(page(tr("Any MCP client (Cursor <code>~/.cursor/mcp.json</code>, Claude Desktop, Windsurf, Cline, "
                             "VS Code, ...). Most clients accept one of these two forms."),
                          {{tr("stdio (works everywhere):"), cmd},
                           {tr("Streamable HTTP (clients that support remote/URL servers):"), url},
                           {tr("Endpoint:"), info.mcpUrl}},
                          tabs),
                     tr("Other MCP clients"));
    }
    // --- REST
    {
        const QString auth = tok ? QStringLiteral(" -H 'Authorization: %1'").arg(bearer) : QString();
        const QString create = QStringLiteral(
            "curl -s -X POST %1/api/tasks%2 -H 'Content-Type: application/json' \\\n"
            "  -d '{\"title\":\"Build release\",\"agent\":\"my-agent\",\"status\":\"running\",\"steps_total\":3}'")
                                   .arg(info.baseUrl, auth);
        const QString update = QStringLiteral(
            "curl -s -X PATCH %1/api/tasks/1%2 -H 'Content-Type: application/json' \\\n"
            "  -d '{\"steps_done\":2,\"current_step\":\"Packaging\",\"message\":\"Tests passed\"}'")
                                   .arg(info.baseUrl, auth);
        const QString finish = QStringLiteral(
            "curl -s -X PATCH %1/api/tasks/1%2 -H 'Content-Type: application/json' \\\n"
            "  -d '{\"status\":\"done\",\"result\":\"Release 1.2.0 built\"}'")
                                   .arg(info.baseUrl, auth);
        tabs->addTab(page(tr("Any program can report progress over plain HTTP + JSON. Full reference: "
                             "<a href=\"%1/\">%1/</a>").arg(info.baseUrl),
                          {{tr("Create a task:"), create}, {tr("Report progress (and log a line):"), update},
                           {tr("Finish:"), finish}},
                          tabs),
                     QStringLiteral("REST / curl"));
    }
    // --- Instructions for agents
    {
        tabs->addTab(page(tr("Paste this into your project's <code>AGENTS.md</code>, <code>CLAUDE.md</code> or "
                             "<code>GEMINI.md</code> (or a global one) so agents report their work without being asked:"),
                          {{QString(), agentInstructions(info)}}, tabs),
                     tr("Agent instructions"));
    }

    auto *header = new QLabel(this);
    header->setTextFormat(Qt::RichText);
    header->setTextInteractionFlags(Qt::TextBrowserInteraction);
    header->setOpenExternalLinks(true);
    header->setWordWrap(true);
    QString h = tr("<b>REST:</b> <code>%1/api</code> &nbsp; <b>MCP:</b> <code>%2</code> &nbsp; "
                   "<b>Agent guide:</b> <a href=\"%1/\">%1/</a>")
                    .arg(info.baseUrl, info.mcpUrl);
    if (tok)
        h += tr("<br><b>Token:</b> <code>%1</code>").arg(info.token.toHtmlEscaped());
    header->setText(h);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *lay = new QVBoxLayout(this);
    lay->addWidget(header);
    lay->addWidget(tabs, 1);
    lay->addWidget(buttons);
}
