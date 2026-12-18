#pragma once

#include "AppInfo.h"

#include <QDialog>

// Shows copy-paste snippets for connecting agents (MCP clients, REST, agent instructions).
class ConnectDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ConnectDialog(const ServerInfo &info, QWidget *parent = nullptr);

    // The text users paste into AGENTS.md / CLAUDE.md / GEMINI.md so agents report progress.
    static QString agentInstructions(const ServerInfo &info);
};
