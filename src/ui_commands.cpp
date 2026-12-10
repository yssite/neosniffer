#include "ui_commands.h"

namespace ss::ui
{
int WorkspaceShortcut(WPARAM key, bool ctrl, bool alt, bool shift, bool editing)
{
    if (alt)
    {
        if (ctrl || shift) return 0;
        switch (key)
        {
            case VK_LEFT:   return CMD_BACK;
            case VK_RIGHT:  return CMD_FWD;
            case VK_UP:     return CMD_UP;
            case VK_DOWN:   return CMD_MORE;
            default:        return 0;
        }
    }
    if (ctrl)
    {
        if (key == VK_TAB) return shift ? CMD_PREV_TAB : CMD_NEXT_TAB;
        if (!shift)
        {
            switch (key)
            {
                case 'N':           return CMD_NEW;
                case 'O':           return CMD_OPEN_FOLDER;
                case 'W':           return CMD_CLOSE_TAB;
                case 'F':           return CMD_FOCUS_FILTER;
                case 'L':           return CMD_FILTERBAR;
                case VK_OEM_COMMA:  return CMD_CONFIG;
            }
        }
        // Leave editing, clipboard and text navigation keys with the EDIT control.
        if (editing) return 0;
        if (key == VK_OEM_PLUS || key == VK_ADD) return CMD_DETAIL_PLUS;
        if (key == VK_OEM_MINUS || key == VK_SUBTRACT) return CMD_DETAIL_MINUS;
        if (shift) return key == 'F' ? CMD_FREE : 0;
        switch (key)
        {
            case 'C':       return CMD_COPY_PATH;
            case 'T':       return CMD_STYLE;
            case 'U':       return CMD_UNKNOWN;
            case '0':       return CMD_TAG0;
            case '1':       return CMD_TAG1;
            case '2':       return CMD_TAG2;
            case '3':       return CMD_TAG3;
            case '4':       return CMD_TAG4;
            case VK_HOME:   return CMD_HOME;
            default:        return 0;
        }
    }
    if (shift) return 0;
    switch (key)
    {
        case VK_F1:     return editing ? CMD_HELP_FILTER : CMD_HELP;
        case VK_F5:     return editing ? 0 : CMD_REFRESH;
        case VK_F6:     return CMD_FOCUS_SETTINGS;
        case VK_BACK:   return editing ? 0 : CMD_BACK;
        case VK_ESCAPE: return editing ? 0 : CMD_STOP;
        default:        return 0;
    }
}
}
