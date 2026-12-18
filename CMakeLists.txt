cmake_minimum_required(VERSION 3.16)

project(AgentLogboard
    VERSION 0.1.0
    DESCRIPTION "Local task board that AI agents report progress to (REST + MCP)"
    HOMEPAGE_URL "https://github.com/tz61/agent-logboard"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Qt 6 preferred, Qt 5.15 supported. -DLOGBOARD_QT_VERSION=5 (or 6) forces one.
set(LOGBOARD_QT_VERSION "" CACHE STRING "Qt major version to use: 5, 6, or empty for 6-then-5")
if(LOGBOARD_QT_VERSION)
    set(_logboard_qt_names Qt${LOGBOARD_QT_VERSION})
else()
    set(_logboard_qt_names Qt6 Qt5)
endif()
find_package(QT NAMES ${_logboard_qt_names} REQUIRED COMPONENTS Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Network Widgets)
if(QT_VERSION_MAJOR EQUAL 5 AND Qt5Core_VERSION VERSION_LESS 5.15)
    message(FATAL_ERROR "Qt 5.15 or Qt 6 is required (found ${Qt5Core_VERSION})")
endif()
message(STATUS "Building Agent Logboard with Qt ${QT_VERSION}")

# ---------------------------------------------------------------- GUI + server
# Everything except main() lives in an object library so tools can reuse it.
add_library(logboard_app OBJECT
    src/AppInfo.h
    src/core/Task.h
    src/core/Task.cpp
    src/core/TaskStore.h
    src/core/TaskStore.cpp
    src/core/TaskApi.h
    src/core/TaskApi.cpp
    src/server/HttpServer.h
    src/server/HttpServer.cpp
    src/server/McpHandler.h
    src/server/McpHandler.cpp
    src/server/Router.h
    src/server/Router.cpp
    src/gui/Style.h
    src/gui/Style.cpp
    src/gui/ConnectDialog.h
    src/gui/ConnectDialog.cpp
    src/gui/MainWindow.h
    src/gui/MainWindow.cpp
    resources/resources.qrc
)
target_include_directories(logboard_app PUBLIC src)
target_compile_definitions(logboard_app PUBLIC LOGBOARD_VERSION="${PROJECT_VERSION}")
target_link_libraries(logboard_app PUBLIC
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Widgets)

add_executable(agent-logboard src/main.cpp)
target_link_libraries(agent-logboard PRIVATE logboard_app)
set_target_properties(agent-logboard PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE OFF)

# Renders the main window off-screen to a PNG (for docs/screenshots). Not installed.
option(LOGBOARD_BUILD_TOOLS "Build developer tools (logboard-screenshot)" OFF)
if(LOGBOARD_BUILD_TOOLS)
    add_executable(logboard-screenshot tools/screenshot.cpp)
    target_link_libraries(logboard-screenshot PRIVATE logboard_app)
endif()

# ---------------------------------------------------------------- stdio MCP bridge
add_executable(agent-logboard-mcp bridge/main.cpp)
target_compile_definitions(agent-logboard-mcp PRIVATE LOGBOARD_VERSION="${PROJECT_VERSION}")
target_link_libraries(agent-logboard-mcp PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Network)

foreach(t logboard_app agent-logboard agent-logboard-mcp)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${t} PRIVATE -Wall -Wextra)
    endif()
endforeach()

# ---------------------------------------------------------------- install
include(GNUInstallDirs)
set(LOGBOARD_DOCDIR ${CMAKE_INSTALL_DATADIR}/doc/agent-logboard)
install(TARGETS agent-logboard agent-logboard-mcp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES docs/AGENT_GUIDE.md README.md DESTINATION ${LOGBOARD_DOCDIR})
if(UNIX AND NOT APPLE)
    install(FILES resources/agent-logboard.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(DIRECTORY resources/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
    install(FILES LICENSE DESTINATION ${LOGBOARD_DOCDIR} RENAME copyright)
else()
    install(FILES LICENSE DESTINATION ${LOGBOARD_DOCDIR})
endif()

# ---------------------------------------------------------------- packaging (cpack -G DEB)
# Build the .deb against the distribution's Qt (e.g. -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=ON on
# Ubuntu 22.04) so dpkg-shlibdeps can turn the Qt libraries into apt dependencies.
set(CPACK_PACKAGE_NAME "agent-logboard")
set(CPACK_PACKAGE_VENDOR "Agent Logboard contributors")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Live task board that AI agents report progress to (MCP + REST)")
set(CPACK_PACKAGE_HOMEPAGE_URL ${PROJECT_HOMEPAGE_URL})
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE)
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_GENERATOR DEB)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Agent Logboard contributors <tz61@users.noreply.github.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION devel)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE ${PROJECT_HOMEPAGE_URL})
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "A desktop app that shows what AI agents (Claude Code, Codex, Gemini CLI, Cursor,
custom scripts, ...) are working on. Agents create tasks, report progress and
log lines over MCP (Streamable HTTP or the bundled stdio bridge
agent-logboard-mcp) or a plain REST/JSON API on 127.0.0.1:8765. The user can
leave notes for agents and cancel tasks from the window.")
include(CPack)
