/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by Martin Vorländer
 * Copyright (C) 2026 by gdwnldsKSC
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * Although this is not required, the author would appreciate being notified of,
 * and receiving any modifications you may make to the source code that might serve
 * the general public.
 *
 */

#if defined(_WIN32) && !defined(HAVE_CONFIG_H)
// Set the API baseline before PCap or curses can include Windows headers.
#include "config_win32.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <locale.h>

#include <string>
#include <vector>
#include <algorithm>

using namespace std;

#if defined(_WIN32) && !defined(__MINGW32__)
// Visual Studio: PDCursesMod provides curses and panel, NetBSD libform/libmenu provide form and menu
#include <stdarg.h>
#include <curses.h>
#include <panel.h>
#include <menu.h>
// NetBSD form.h declares the TYPE_* field types outside its own extern "C" block.
extern "C" {
#include <form.h>
}

// Drop the unused PDCurses macro before StdAfx.h includes the Win32 console flags.
#undef MOUSE_MOVED

// NetBSD libform keeps the caller's TYPE_ENUM list pointer
// Keep the shared choice storage alive and translate the flags.
template <typename... Args>
inline int es40_set_field_type(FIELD *field, FIELDTYPE *type, Args... args)
{
    return set_field_type(field, type, args...);
}

template <typename C, typename U>
inline int es40_set_field_type(FIELD *field, FIELDTYPE *type, const char **list, C checkcase, U checkunique)
{
    if (type != TYPE_ENUM)
        return set_field_type(field, type, list, checkcase, checkunique);

    // Choices are owned by the shared field descriptors for the entire form lifetime.
    return set_field_type(field, TYPE_ENUM, list, checkcase ? FALSE : TRUE, TRUE);
}

template <typename C, typename U>
inline int es40_set_field_type(FIELD *field, FIELDTYPE *type, char **list, C checkcase, U checkunique)
{
    return es40_set_field_type(field, type, (const char **)list, checkcase, checkunique);
}

#define set_field_type es40_set_field_type

// NetBSD libform's REQ_END_LINE is bad, puts cursor one beyond. Fix here. 
inline int es40_form_driver(FORM *form, int c)
{
    if (c != REQ_END_LINE && c != REQ_END_FIELD)
        return form_driver(form, c);

    int status = form_driver(form, REQ_BEG_LINE);
    for (int i = 0; i < 1024 && form_driver(form, REQ_NEXT_CHAR) == E_OK; ++i)
        ;
    return status;
}

#define form_driver es40_form_driver
#elif defined(__MINGW32__)
// compile with -DNCURSES_STATIC to be able to link
#include <ncurses/ncurses.h>
#include <ncurses/panel.h>
#include <ncurses/menu.h>
#include <ncurses/form.h>
#else
#include <ncurses.h>
#include <panel.h>
#include <menu.h>
#include <form.h>
#endif

#include "StdAfx.h"
#include "ConfigEditor.h"

// es40_banner: Time to wait for a keypress
#define WAITSEC 5

// curses: y,x for menus
#define MENU_1ST_LEVEL 1, 4
#define MENU_2ND_LEVEL 4, 7
#define MENU_3RD_LEVEL 7, 10
#define MENU_4TH_LEVEL 10, 13

// curses: action keys
#define MYKEY_HELP KEY_F(1)
#define MYKEY_EXIT KEY_F(2)
#define MYKEY_QUIT KEY_F(3)
#define MYKEY_HELP_STR "F1"
#define MYKEY_EXIT_STR "F2"
#define MYKEY_QUIT_STR "F3"

// curses: "normal" Keys
#define MYKEY_TAB 9
#define MYKEY_RETURN 10
#define MYKEY_DEL 127


int scrh, scrw;
void show_text(const char *, const char *);

/**
 * Allow two columns of padding and return the unpadded width for positioning.
 **/
inline size_t set_min_width(size_t *c, const char *s)
{
    if (s == NULL)
        return 0;
    const size_t width = std::min<size_t>(strlen(s), scrw);
    *c = (std::max)(*c, width + 2);
    return width;
}

/**
 * curses: Display 'text' in row 'y' of window 'win'
 * centered within the window border.
 **/
void mvwprintw_center(WINDOW *win, int y, const char *text)
{
    const int maxw = getmaxx(win) - 2;
    if (maxw <= 2) return;
    const int len = static_cast<int>(std::min<size_t>(strlen(text), maxw - 2));
    mvwaddnstr(win, y, (maxw - len + 1) / 2, text, len);
}

/**
 * curses: Create a new window of 'nLines' rows and at least 'nCols' columns
 * with the upper left at 'begin_y', 'begin_x'.
 * Draw a border around it with 'title' in the first row,
 * and 'helptext' in the last row.
 *
 * Widens the window by increasing 'nCols' to accomodate 'title' and 'helptext'.
 * If 'begin_x' and 'begin_y' are both -1, center the window on the screen.
 **/
WINDOW *create_window(
    int nLines, size_t width,
    int begin_y, int begin_x,
    const char *title,
    const char *helptext)
{
    set_min_width(&width, title);
    const size_t help_width = set_min_width(&width, helptext);
    const int nCols = static_cast<int>(std::min<size_t>(width, (std::max)(0, scrw - 2)));

    if (nLines > scrh)
        nLines = scrh - 2;

    if (begin_y == -1 && begin_x == -1)
    {
        begin_y = (scrh - nLines - 2) / 2;
        begin_x = (scrw - nCols - 2) / 2;
    }
    else
        begin_x = (std::min)(begin_x, scrw - nCols - 2);

    WINDOW *my_win = newwin(nLines + 2, nCols + 2, begin_y, begin_x);
    box(my_win, 0, 0);
    keypad(my_win, TRUE);

    if (title != NULL)
        mvwprintw_center(my_win, 0, title);
    if (help_width && nCols > 1)
    {
        const int len = static_cast<int>(std::min<size_t>(help_width, nCols - 1));
        mvwaddnstr(my_win, nLines + 1, nCols - len, helptext, len);
    }

    return my_win;
}

/**
 * curses: Display a centered window with a 'title' containing the 'text'.
 * Wait for a key, then close the window.
 *
 * 'text' may be multiple lines, separated by '\n'.
 **/
void tui_text(const char *title, const char *text)
{
    if (text == NULL)
        return;

    vector<string> lines;
    size_t nCols = 1;
    const size_t width = (std::max)(1, scrw - 4);
    do
    {
        size_t len = 0;
        while (len < width && text[len] && text[len] != '\n') ++len;
        lines.emplace_back(text, len);
        set_min_width(&nCols, lines.back().c_str());
        text += len;
        if (*text == '\n') ++text;
    } while (*text);

    const int nLines = (std::min)(scrh - 2, (int)lines.size());
    const int last = (int)lines.size() - nLines;
    const char *helptext = last ? "PgUp/PgDn: scroll, other key: close" : "Any key to close";
    WINDOW *my_win = create_window(nLines, nCols, -1, -1, title, helptext);
    PANEL *my_panel = new_panel(my_win);
    int first = 0;
    for (;;)
    {
        for (int i = 0; i < nLines; ++i)
            mvwprintw(my_win, i + 1, 1, "%-*s", getmaxx(my_win) - 2, lines[first + i].c_str());
        update_panels();
        doupdate();
        const int key = wgetch(my_win);
        if (last && key == KEY_NPAGE) first = (std::min)(last, first + nLines);
        else if (last && key == KEY_PPAGE) first = (std::max)(0, first - nLines);
        else break;
    }

    // Clean up
    del_panel(my_panel);
    wclear(my_win);
    wrefresh(my_win);
    delwin(my_win);
    update_panels();
    doupdate();
}

static void show_help(const char *title)
{
    const char *text[] = {
        "The program consists of menus and forms.",
        "",
        "In menus, the following keys can be used:",
        "<UP>, <DOWN>: go to previous/next item, wrapping around",
        "<ENTER>: select item",
        "<" MYKEY_HELP_STR ">: Display item description",
        "<" MYKEY_EXIT_STR ">: save and exit from the main menu, or leave a submenu.",
        "<" MYKEY_QUIT_STR ">: quit without saving from the main menu, or leave a submenu.",
        "",
        "Before saving results at program exit, the consistency of data is checked.",
        "",
        "Forms contain labels and entry fields, which can have various types.",
        "The following keys are recognized:",
        "<UP> / <DOWN>, <ENTER>: go to previous/next field, wrapping around",
        "<TAB>, <RIGHT> / <LEFT>: in choice fields, go to next/previous choice",
        "<" MYKEY_HELP_STR ">: Display field description",
        "<" MYKEY_EXIT_STR ">: apply changes and exit form.",
        "<" MYKEY_QUIT_STR ">: quit form without saving results.",
        "Any other printable character is entered in the current field.",
        "",
        "On leaving a form field, the validity of data entered into the field may be checked.",
        "On leaving a form via <" MYKEY_EXIT_STR ">, the validity of data may be checked."};
    string body;
    for (const char *line : text) { body += line; body += '\n'; }
    tui_text(title, body.c_str());
}

/**
 * Display a menu of 'num_entries' menu 'entry's in a window
 * with upper left corner at row 'begin_y', column 'begin_x'.
 *
 * React to keys pressed:
 * <UP>, <DOWN>: go to previous/next item, wrapping around
 * <ENTER>: if item callback is NULL: exit menu,
 *          else call its callback
 * <F1>: Display item description
 * <F2>: exit menu
 * <F3>: quit menu
 *
 * Returns the selected index, MENU_SEL_EXIT for F2 or MENU_SEL_QUIT for F3.
 **/
size_t tui_menu(
    const char *title,
    MenuEntry_t entry[], size_t num_entries,
    int begin_y, int begin_x)
{
    if (!num_entries) return MENU_SEL_QUIT;
    const char *helptext = MYKEY_HELP_STR ": help, " MYKEY_EXIT_STR ": exit";
    char dashes[80] = "";

    size_t nCols = 0;

    set_min_width(&nCols, title);
    set_min_width(&nCols, helptext);
    for (size_t i = 0; i < num_entries; ++i)
        set_min_width(&nCols, entry[i].text);

    nCols = std::min<size_t>(nCols, (std::max)(1, scrw - 2));

    ITEM **my_item = (ITEM **)calloc(num_entries + 1, sizeof(ITEM *));
    for (size_t i = 0; i < num_entries; ++i)
        if (entry[i].text != NULL)
            my_item[i] = new_item((char *)entry[i].text, NULL); // NetBSD libmenu takes non-const char *
        else
        {
            if (dashes[0] == '\0')
            {
                size_t len = nCols;
                if (len > sizeof(dashes))
                    len = sizeof(dashes);
                memset(dashes, '-', len);
                dashes[len - 1] = '\0';
            }
            my_item[i] = new_item(dashes, NULL);
            item_opts_off(my_item[i], O_SELECTABLE);
        }
    my_item[num_entries] = (ITEM *)NULL;

    MENU *my_menu = new_menu(my_item);
    // Leave room for the border even with a full SCSI bus or a long component list.
    const int nLines = (std::min)(item_count(my_menu), scrh - 2);
    begin_y = (std::min)(begin_y, scrh - nLines - 2);
    WINDOW *my_win = create_window(nLines, nCols, begin_y, begin_x, title, helptext);
    PANEL *my_panel = new_panel(my_win);
    update_panels();

    set_menu_grey(my_menu, A_NORMAL); // No multi-select, but unselectable items
    set_menu_win(my_menu, my_win);
    set_menu_sub(my_menu, derwin(my_win, nLines, getmaxx(my_win) - 2, 1, 1));
    // Scroll longer lists and keep NetBSD libmenu from blank-filling past the subwindow.
    set_menu_format(my_menu, nLines, 1);
    post_menu(my_menu);
    update_panels();
    doupdate();

    bool stay_in_loop = TRUE;
    size_t cur_idx = 0;
    while (stay_in_loop)
    {
        ITEM *cur = current_item(my_menu);
        cur_idx = item_index(cur);
#if defined(_WIN32)
        // NetBSD libmenu draws into the derwin() without syncing it; PDCurses only refreshes touched windows.
        touchwin(my_win);
        wcursyncup(menu_sub(my_menu));
#endif
        switch (wgetch(my_win))
        {
        case MYKEY_HELP:
            show_text(entry[cur_idx].text, entry[cur_idx].description);
            break;
        case MYKEY_QUIT:
            cur_idx = MENU_SEL_QUIT;
            stay_in_loop = FALSE;
            break;
        case MYKEY_EXIT:
            cur_idx = MENU_SEL_EXIT;
            stay_in_loop = FALSE;
            break;
        case KEY_DOWN:
            if (cur_idx == num_entries - 1)
                menu_driver(my_menu, REQ_FIRST_ITEM);
            else
                menu_driver(my_menu, REQ_DOWN_ITEM);
            break;
        case KEY_UP:
            if (cur_idx == 0)
                menu_driver(my_menu, REQ_LAST_ITEM);
            else
                menu_driver(my_menu, REQ_UP_ITEM);
            break;
        case MYKEY_RETURN:
            if ((item_opts(cur) & O_SELECTABLE) != 0)
            {
                SelectFuncPtr callback = entry[cur_idx].select_callback;
                if (callback == NULL)
                    stay_in_loop = FALSE;
                else
                {
                    callback(item_name(cur));
                    pos_menu_cursor(my_menu);
                }
            }
            break;
        default:
            break;
        }
    }

    // Clean up
#if defined(_WIN32)
    // PDCurses' delwin() refuses a window that still has subwindows (and asserts in Debug builds).
    WINDOW *my_sub = menu_sub(my_menu);
#endif
    unpost_menu(my_menu);
    free_menu(my_menu);
    del_panel(my_panel);
    wclear(my_win);
    wrefresh(my_win);
#if defined(_WIN32)
    delwin(my_sub);
#endif
    delwin(my_win);
    update_panels();
    doupdate();

    for (size_t i = 0; i < num_entries; ++i)
        free_item(my_item[i]);
    free(my_item);

    return cur_idx;
}

/**
 * Display a form of 'num_entries' form 'entry's
 * in a centered window with a 'title'.
 * Fill in the fields from 'preset'.
 *
 * React to keys pressed:
 * <UP> / <DOWN>, <ENTER>: go to previous/next field, wrapping around
 * <TAB>, <RIGHT> / Shift-<TAB>, <LEFT>: in enum fields, go to next/previous choice
 * <TAB> / Shift-<TAB>: also cycle suggestions in editable choice fields
 * <F1>: Display field description
 * <F2>: exit form
 * <F3>: quit form
 * any other printable character is entered in the current field
 *
 * When the form is exited, call 'check_callback' (if not NULL).
 * If this returns FALSE, stay in the form.
 *
 * The entered values are returned in a 'num_entries' wide array.
 * The calling routine is responsible for freeing values' storage,
 * except when leaving via <F3>. In that case, NULL is returned
 *
 **/
bool tui_form(const char *title, FormEntry_t entry[], vector<EditorField>& fields)
{
    const size_t count = fields.size();
    if (!count) return false;
    const size_t available = (std::max)(0, scrh - 2);
    if (count > available)
        FAILURE_1(Runtime, "Screen is too small for form, need %zu lines", count + 2);
    // Keep long forms usable on a 24-line terminal by putting labels beside the fields.
    const bool compact = count > available / 2;
    const int row_height = compact ? 1 : 2;
    const int nCols = scrw - (compact ? 4 : 20);
    size_t label_width = 1;
    if (compact)
        for (size_t i = 0; i < count; ++i)
            set_min_width(&label_width, entry[i].label);
    if (nCols <= 0 || label_width >= static_cast<size_t>(nCols))
        FAILURE_1(Runtime, "Screen is too narrow for form, need %zu columns", scrw - nCols + label_width + 1);
    const int field_x = static_cast<int>(label_width);
    int nLines = 0;
    vector<FIELD *> native(count + 1, nullptr);
    vector<string> initial(count);
    // NetBSD libform retains TYPE_ENUM pointers. Keep them alive through free_field().
    vector<vector<char *>> choices(count);
    for (size_t i = 0; i < count; ++i)
    {
        auto& rule = fields[i];
        nLines += row_height;
        FIELD *f = native[i] = new_field(1, nCols - field_x, nLines - 1, field_x, 0, 0);
        // Allow scrolling before loading a path wider than the visible field.
        field_opts_off(f, O_AUTOSKIP | O_STATIC);
        set_max_field(f, (std::max)(256, (int)rule.value.size()));
        set_field_buffer(f, 0, rule.value.c_str());
        set_field_pad(f, ' ');
        if (rule.type == EditorField::Type::Text || rule.type == EditorField::Type::Shortcut)
            initial[i] = field_buffer(f, 0);
        switch (rule.type)
        {
        case EditorField::Type::Choice:
            for (auto& choice : rule.choices)
                choices[i].push_back(const_cast<char *>(choice.c_str()));
            choices[i].push_back(nullptr);
            set_field_type(f, TYPE_ENUM, choices[i].data(), FALSE, TRUE);
            break;
        case EditorField::Type::Integer:
            set_field_type(f, TYPE_INTEGER, rule.precision, (long)rule.minimum, (long)rule.maximum);
            field_opts_off(f, O_NULLOK);
            break;
        case EditorField::Type::Number:
            set_field_type(f, TYPE_NUMERIC, rule.precision, rule.minimum, rule.maximum);
            field_opts_off(f, O_NULLOK);
            break;
        case EditorField::Type::Pattern:
            set_field_type(f, TYPE_REGEXP, rule.pattern.c_str());
            break;
        default: break;
        }
        set_field_back(f, rule.type == EditorField::Type::Choice ? A_NORMAL : A_UNDERLINE);
        set_field_status(f, TRUE);
    }
    FORM *form = new_form(native.data());
    WINDOW *win = create_window(nLines, nCols + 1, -1, -1, title,
                               "F1: help, F2: apply, F3: cancel");
    PANEL *panel = new_panel(win);
    WINDOW *sub = derwin(win, nLines, nCols, 1, 1);
    set_form_win(form, win);
    set_form_sub(form, sub);
    post_form(form);
    int label_y = 1;
    for (size_t i = 0; i < count; ++i, label_y += row_height)
        mvwprintw(win, label_y, 1, "%s", entry[i].label);
    form_driver(form, REQ_FIRST_FIELD);
    form_driver(form, REQ_END_FIELD);
    auto cycle_editable_choice = [&](size_t idx, int direction)
    {
        const auto& options = fields[idx].choices;
        if (options.empty() || form_driver(form, REQ_VALIDATION) != E_OK) return;
        string value = field_buffer(native[idx], 0);
        while (!value.empty() && value.back() == ' ') value.pop_back();
        auto found = find(options.begin(), options.end(), value);
        const size_t index = found - options.begin();
        const size_t last = options.size() - 1;
        const size_t selected = direction > 0 ? (index < last ? index + 1 : 0) : (index ? index - 1 : last);
        set_field_buffer(native[idx], 0, options[selected].c_str());
        form_driver(form, REQ_END_FIELD);
    };
    bool apply = false, done = false;
    while (!done)
    {
        update_panels();
        doupdate();
#ifdef _WIN32
        touchwin(win);
        wcursyncup(sub);
#endif
        FIELD *f = current_field(form);
        const size_t idx = field_index(f);
        const bool choice = fields[idx].type == EditorField::Type::Choice;
        int key = wgetch(win);
        switch (key)
        {
        case MYKEY_HELP: show_text(entry[idx].label, entry[idx].description); break;
        case MYKEY_QUIT: done = true; break;
        case MYKEY_EXIT:
            if (form_driver(form, REQ_VALIDATION) == E_OK) { apply = true; done = true; }
            else show_text("Error", "Field validation failed");
            break;
        case KEY_DOWN: case MYKEY_RETURN:
            form_driver(form, idx + 1 == count ? REQ_FIRST_FIELD : REQ_NEXT_FIELD);
            form_driver(form, REQ_END_FIELD); break;
        case KEY_UP:
            form_driver(form, idx == 0 ? REQ_LAST_FIELD : REQ_PREV_FIELD);
            form_driver(form, REQ_END_FIELD); break;
        case MYKEY_TAB: case KEY_STAB:
#if defined(KEY_BTAB) && KEY_BTAB != KEY_STAB
        case KEY_BTAB:
#endif
            if (fields[idx].type == EditorField::Type::EditableChoice)
                cycle_editable_choice(idx, key == MYKEY_TAB ? 1 : -1);
            else
                form_driver(form, choice ? (key == MYKEY_TAB ? REQ_NEXT_CHOICE : REQ_PREV_CHOICE)
                                         : (key == MYKEY_TAB ? REQ_END_FIELD : REQ_BEG_FIELD));
            break;
        case KEY_RIGHT:
            form_driver(form, choice ? REQ_NEXT_CHOICE : REQ_NEXT_CHAR); break;
        case KEY_LEFT:
            form_driver(form, choice ? REQ_PREV_CHOICE : REQ_PREV_CHAR); break;
        case KEY_BACKSPACE: case MYKEY_DEL:
#ifdef _WIN32
        case 0x08:
#endif
            if (!choice) form_driver(form, REQ_DEL_PREV);
            break;
        default:
            if (!choice && key >= 0 && key <= UCHAR_MAX && isprint(key)) form_driver(form, key);
            break;
        }
    }
    if (apply)
        for (size_t i = 0; i < count; ++i)
        {
            // Padding and trailing spaces are indistinguishable in a form buffer.
            if (!initial[i].empty() && initial[i] == field_buffer(native[i], 0)) continue;
            fields[i].value = field_buffer(native[i], 0);
            while (!fields[i].value.empty() && fields[i].value.back() == ' ')
                fields[i].value.pop_back();
        }
    unpost_form(form);
    free_form(form);
    del_panel(panel);
    delwin(sub);
    delwin(win);
    for (size_t i = 0; i < count; ++i) free_field(native[i]);
    update_panels();
    doupdate();
    return apply;
}

/**
 * Display the ES40 banner in a centered window,
 * then wait at most WAITSEC seconds for a keypress.
 **/
void es40_banner(const char *title)
{
    const char *text[] = {
        title,
        "Version " VERSION,
        "",
        "Copyright (C) 2007-2025 by the ES40 Emulator Project & Others",
        "Website: https://github.com/ES40-Emu/es40/",
        "",
        "This program is free software; you can redistribute it and/or",
        "modify it under the terms of the GNU General Public License",
        "as published by the Free Software Foundation; either version 2",
        "of the License, or (at your option) any later version."};
    int num_entries = (int)(sizeof(text) / sizeof(text[0]));
    const char *helptext = "Any key to continue";

    int nLines = num_entries;
    size_t nCols = 0;

    for (int i = 0; i < num_entries; ++i)
        set_min_width(&nCols, text[i]);

    string helptext_dur = string(helptext) + " (" + to_string(WAITSEC) + ")";
    WINDOW *my_win = create_window(nLines, nCols, -1, -1, NULL, helptext_dur.c_str());
    PANEL *my_panel = new_panel(my_win);

    for (int i = 0; i < num_entries; ++i)
        mvwprintw_center(my_win, i + 1, text[i]);

    update_panels();
    doupdate();

    const int factor = 10;
#if !defined(_WIN32)
    const timespec req = {0, 1000L * 1000 * 1000 / factor}; // = 100,000,000 ns = 0.1 seconds
#endif
    int count = WAITSEC * factor;
    int maxx, maxy;
    getmaxyx(my_win, maxy, maxx);
    nodelay(my_win, TRUE);
    while (--count > 0 && wgetch(my_win) == ERR)
    {
#if defined(_WIN32)
        Sleep(1000 / factor);
#else
        nanosleep(&req, NULL);
#endif
        if (count % factor == 0)
        {
            // No idea why the coordinates need offsets...
            mvwprintw(my_win, maxy - 1, maxx - 2 - 3, "(%1d)", count / factor);
            update_panels();
            doupdate();
        }
    }
    nodelay(my_win, FALSE);

    // Clean up
    del_panel(my_panel);
    wclear(my_win);
    wrefresh(my_win);
    delwin(my_win);
    update_panels();
    doupdate();
}

class TuiUI final : public EditorUI
{
public:
    void initialize() override
    {
        setlocale(LC_ALL, "");
#ifndef _WIN32
        setenv("NCURSES_NO_PADDING", "1", FALSE);
#endif
        initscr(); cbreak(); noecho(); noqiflush(); keypad(stdscr, TRUE);
        getmaxyx(stdscr, scrh, scrw);
    }
    void shutdown() override { endwin(); }
    void banner() override { es40_banner("ES40-Emu DEC Alpha Virtualization Platform configuration utility"); }
    void text(const char *title, const char *body) override { tui_text(title, body); }
    size_t menu(const char *title, MenuEntry_t entry[], size_t count, int y, int x) override
    {
        if (strcmp(title, "Main menu") != 0)
            return tui_menu(title, entry, count, y, x);

        vector<MenuEntry_t> items(entry, entry + count);
        auto add = [&](MenuEntry_t item) {
            items.push_back(item);
            return items.size() - 1;
        };
        add({nullptr, nullptr, nullptr});
        add({"Help", "Help with program usage", show_help});
        const size_t quit = add({"Quit", "Quit without saving changes", nullptr});
        const size_t exit = add({"Exit", "Save changes and exit", nullptr});

        const size_t selected = tui_menu(title, items.data(), items.size(), y, x);
        if (selected == quit) return MENU_SEL_QUIT;
        if (selected == exit) return MENU_SEL_EXIT;
        return selected;
    }
    bool form(const char *title, FormEntry_t entry[], vector<EditorField>& fields) override
    { return tui_form(title, entry, fields); }
};

int main(int argc, char **argv)
{
    TuiUI ui;
    return run_config_editor(argc, argv, ui);
}
