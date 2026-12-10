#pragma once
#include <windows.h>

// Workspace commands shared by the toolbar, menus and keyboard dispatch.
enum
{
    CMD_NEW = 1000, CMD_EXPORT, CMD_SNAPSHOT, CMD_EXIT, CMD_CONFIG,
    CMD_BACK, CMD_FWD, CMD_UP, CMD_HOME, CMD_REFRESH, CMD_DETAIL_MINUS, CMD_DETAIL_PLUS,
    CMD_STYLE, CMD_FREE, CMD_UNKNOWN, CMD_MORE, CMD_LOG, CMD_HELP_FILTER, CMD_HELP_TAG,
    CMD_HELP_CLI, CMD_HELP_MCP, CMD_TAG1 = 1022, CMD_TAG2, CMD_TAG3, CMD_TAG4, CMD_TAG0, CMD_STOP,
    CMD_FILTERBAR, CMD_OPEN_FOLDER, CMD_OPEN_SNAPSHOT, CMD_CLOSE_TAB, CMD_COPY_PATH, CMD_HELP,
    CMD_FOCUS_FILTER, CMD_NEXT_TAB, CMD_PREV_TAB, CMD_FOCUS_SETTINGS
};

namespace ss::ui
{
// Zero means the focused control or Windows still owns the keystroke.
int WorkspaceShortcut(WPARAM key, bool ctrl, bool alt, bool shift, bool editing);
}
