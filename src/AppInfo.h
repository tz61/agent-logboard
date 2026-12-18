#pragma once

#include <QString>

#ifndef LOGBOARD_VERSION
#define LOGBOARD_VERSION "0.0.0"
#endif

// Facts about the running instance, shown in the GUI and substituted into the agent guide.
struct ServerInfo {
    QString baseUrl;    // http://127.0.0.1:8765
    QString mcpUrl;     // http://127.0.0.1:8765/mcp
    QString bridgePath; // absolute path of agent-logboard-mcp
    QString dataFile;
    QString token;      // empty = no auth
    quint16 port = 0;
    bool defaultPort = true;
};
