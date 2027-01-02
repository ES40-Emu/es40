/* ES40 emulator -- native Windows configuration editor frontend.
 * Copyright (C) 2026 by the ES40 Emulator Project
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS AND CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "ConfigEditor.h"
#include "gui/win32_dpi.h"
#include "gui/win32_session.h"
#include "Win32EditorText.h"
#include "Win32HardwareTree.h"
#include "Win32FileDialog.h"

#if defined(_MSC_VER)
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

constexpr wchar_t editor_window_class[] = L"ES40.ConfigEditor.Win32";
constexpr wchar_t form_window_class[] = L"ES40.ConfigEditor.Form";
// Stable control IDs also permit testing the real frontend with Win32 messages.
constexpr int id_quit = 1003, id_help = 1004, id_menu = 1100, id_tree = 1101, id_field = 2000, id_browse = 4000;
constexpr int id_tabs = 1102, id_host = 1103;
constexpr int id_edit = 1005, id_advanced = 1006, id_add = 1007, id_remove = 1008;
constexpr int pending_action = INT_MIN, help_action = 10, refresh_action = 11;

using win32_editor::combo_edit;
using win32_editor::control_text;
using win32_editor::narrow;
using win32_editor::wide;
using win32_editor::window_text;

static HWND create_control(HFONT font, HWND parent, const wchar_t* type, const std::wstring& text, DWORD style, int id, DWORD extended = 0)
{
    HWND control = CreateWindowExW(extended, type, text.c_str(), WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (!control) throw std::runtime_error("Unable to create a native settings control.");
    SendMessageW(control, WM_SETFONT, (WPARAM)font, TRUE);
    return control;
}

/** The host owns the viewport and its child controls. **/
class Win32Form
{
    struct form_row { HWND label, input, browse; int position; };
    const FormEntry_t* entries;
    std::vector<EditorField>& fields;
    std::vector<std::wstring> drafts;
    std::vector<form_row> rows;
    HWND viewport = nullptr, description = nullptr;
    size_t current = 0;
    int content_height = 0;
    std::wstring inspector;
    int dpi = 96, offset = 0;
    bool compact = false;
    size_t window_system = SIZE_MAX;
    const char *backend = nullptr;

    bool enabled(size_t index) const
    {
        return index <= window_system || host_field(entries[index], backend);
    }

    int px(int value) const { return MulDiv(value, dpi, 96); }
    int row_height() const { return compact ? 52 : 76; }
    int row_top(size_t index) const { return px((compact ? 4 : 10) + rows[index].position); }
    int height() const { return px(content_height + (compact ? 4 : 12)); }

    void place(form_row& row)
    {
        row.position = content_height;
        content_height += row.label ? row_height() : 26;
    }

    std::wstring value(size_t index) const
    {
        const HWND input = rows[index].input;
        if (!input) return drafts[index];
        if (!rows[index].label) return SendMessageW(input, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"yes" : L"no";
        return window_text(fields[index].type == EditorField::Type::EditableChoice ? combo_edit(input) : input);
    }

    void reveal_field(size_t index)
    {
        current = index;
        RECT bounds; GetClientRect(viewport, &bounds);
        const int top = row_top(index), bottom = top + px(!rows[index].label ? 24 : compact ? 44 : 58);
        if (top < offset) offset = top;
        else if (bottom > offset + bounds.bottom) offset = bottom - bounds.bottom;
        layout();
        SetWindowTextW(description, (control_text(entries[index].description) + inspector).c_str());
    }

    void layout(HFONT replacement = nullptr)
    {
        RECT bounds; GetClientRect(viewport, &bounds);
        const int total = height();
        const int maximum = std::max(0, total - (int)bounds.bottom);
        offset = std::max(0, std::min(offset, maximum));
        SCROLLINFO scroll = { sizeof(scroll), SIF_RANGE | SIF_PAGE | SIF_POS };
        scroll.nMin = 0; scroll.nMax = std::max(0, total - 1);
        scroll.nPage = (UINT)bounds.bottom; scroll.nPos = offset;
        SetScrollInfo(viewport, SB_VERT, &scroll, TRUE);
        GetClientRect(viewport, &bounds);
        const int left = px(compact ? 0 : 12), width = std::max(1, (int)bounds.right - px(compact ? 8 : 28));
        const int input_height = px(compact ? 24 : 28), browse_width = px(compact ? 80 : 100);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const auto& row = rows[i];
            if (!row.input) continue;
            const int top = row_top(i) - offset;
            if (!row.label)
            {
                MoveWindow(row.input, left, top, width, px(24), TRUE);
                continue;
            }
            const int input_top = top + px(compact ? 18 : 26);
            MoveWindow(row.label, left, top, width, px(compact ? 17 : 22), TRUE);
            const auto& field = fields[i];
            const bool choice = field.is_choice();
            HWND edit = field.type == EditorField::Type::EditableChoice ? combo_edit(row.input) : nullptr;
            const std::wstring draft = edit ? window_text(edit) : L"";
            DWORD start = 0, end = 0;
            if (edit) SendMessageW(edit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
            int input_width = width;
            if (HWND browse = row.browse)
            {
                input_width -= browse_width + px(8);
                MoveWindow(browse, left + width - browse_width, top + px(compact ? 17 : 26),
                    browse_width, px(compact ? 26 : 28), TRUE);
            }
            // Both font changes and resizing can replace a typed combo value.
            if (edit && replacement) SendMessageW(row.input, WM_SETFONT, (WPARAM)replacement, FALSE);
            MoveWindow(row.input, left, input_top, std::max(1, input_width), choice ? px(280) : input_height, TRUE);
            if (edit)
            {
                if (window_text(edit) != draft) SetWindowTextW(edit, draft.c_str());
                SendMessageW(edit, EM_SETSEL, start, end);
            }
        }
    }

    void browse_file(size_t index)
    {
        HWND window = GetParent(viewport);
        try
        {
            const auto file = fields[index].file;
            const bool allow_new = editor_file_can_create(file, entries, fields.size(),
                [&](size_t i) { return narrow(value(i)); });
            const auto initial = editor_file_location(value(index));
            const auto title = L"Choose " + wide(entries[index].label);
            const auto path = win32_choose_editor_file(window, title, initial, allow_new);
            if (path.empty()) return;
            const auto selection = editor_file_selection(path, file);
            win32_editor::set_file_selection(rows[index].input, selection.native());
        }
        catch (const std::exception& error)
        {
            MessageBoxW(window, wide(error.what()).c_str(), L"Choose file", MB_OK | MB_ICONWARNING);
        }
        SetFocus(rows[index].input);
    }

public:
    Win32Form(const FormEntry_t* entries, std::vector<EditorField>& fields)
        : entries(entries), fields(fields)
    {
        for (const auto& field : fields) drafts.push_back(wide(field.value));
    }

    bool select_backend(const EditorMachine& machine)
    {
        window_system = machine.host.front().first;
        backend = machine.window_system(narrow(value(window_system)));
        return host_field(entries[window_system], backend);
    }

    std::vector<std::string> host_keys() const
    {
        std::vector<std::string> keys;
        for (size_t i = window_system + 1; i < fields.size(); ++i)
            if (enabled(i) || value(i) != wide(fields[i].value)) keys.emplace_back(entries[i].name);
        return keys;
    }

    // Advanced can edit dormant settings on an unavailable backend.
    void reload_host(const EditorMachine& machine)
    {
        for (size_t i = window_system + 1; i < fields.size(); ++i)
            if (!enabled(i) && drafts[i] == wide(fields[i].value))
            {
                fields[i] = machine.host_value(entries[i]);
                drafts[i] = wide(fields[i].value);
            }
    }

    void change_dpi(int value, HFONT replacement = nullptr)
    {
        if (viewport && replacement) layout(replacement);
        offset = MulDiv(offset, value, dpi);
        dpi = value;
    }

    void create(HWND parent, HWND help, HFONT font, int value, bool machine, bool inline_rows)
    {
        compact = machine;
        change_dpi(value);
        viewport = parent;
        description = help;
        rows.assign(fields.size(), {});
        if (!inline_rows) create_rows(0, fields.size(), font);
    }

    // Build inline controls only when their page is first shown.
    void create_rows(size_t first, size_t count, HFONT font)
    {
        static const std::map<std::string, const wchar_t*> captions = {
            {"rom.srm", L"SRM firmware file"}, {"rom.flash", L"Flash image"},
            {"rom.dpr", L"Dual-port RAM image"}, {"rom.toy", L"Clock and settings memory"},
            {"memory.bits", L"Memory size"}, {"time", L"Fixed date"},
            {"arc_year_compat", L"Windows-compatible year"}, {"exit_on_pal_halt", L"Close when the guest powers off"},
            {"keyboard.use_mapping", L"Use a keyboard map"}, {"keyboard.map", L"Keyboard map"},
            {"hotkey.media", L"Open removable media"}, {"hotkey.ctrl_alt_delete", L"Send Ctrl+Alt+Delete"},
            {"mouse.speed", L"Mouse speed"}, {"mouse.invert_x", L"Reverse left and right"},
            {"mouse.invert_y", L"Reverse up and down"}, {"mouse.absolute", L"Absolute pointer input"},
            {"mouse.capture_on_click", L"Capture input on click"}, {"hotkey.mouse_capture", L"Toggle input capture"},
            {"hotkey.release_input", L"Release input"}, {"video.linear", L"Smooth scaling"},
            {"video.scale_ratio", L"Window scale"}, {"video.scale_change_enable", L"Allow scale shortcuts"},
            {"hotkey.scale_up", L"Larger picture"}, {"hotkey.scale_down", L"Smaller picture"},
            {"hotkey.reset_window", L"Reset the window size"}, {"video.fit", L"Picture size"},
            {"video.renderer", L"Renderer"}, {"workstation", L"Manager at startup"}
        };
        content_height = 0;
        for (size_t i = first; i < first + count; ++i)
        {
            const int control = (int)i;
            const auto& field = fields[i];
            std::wstring label = wide(entries[i].label ? entries[i].label : "");
            if (window_system != SIZE_MAX && entries[i].name)
            {
                const auto caption = captions.find(entries[i].name);
                if (caption != captions.end()) label = caption->second;
            }
            // Keep unfamiliar values in a combo so they survive an unchanged save.
            if (compact && field.type == EditorField::Type::Choice && field.choices.size() == 2 &&
                field.choices[0] == "no" && field.choices[1] == "yes" && (drafts[i] == L"no" || drafts[i] == L"yes"))
            {
                if (!label.empty() && label.back() == L'?') label.pop_back();
                HWND input = create_control(font, viewport, L"BUTTON", label,
                    WS_TABSTOP | BS_AUTOCHECKBOX | BS_NOTIFY, id_field + control);
                SendMessageW(input, BM_SETCHECK, drafts[i] == L"yes" ? BST_CHECKED : BST_UNCHECKED, 0);
                rows[i] = {nullptr, input, nullptr};
                place(rows[i]);
                continue;
            }
            if (field.type == EditorField::Type::Integer || field.type == EditorField::Type::Number)
            {
                std::wostringstream range;
                range.precision(10);
                range << L"  (" << field.minimum << L" to " << field.maximum << L")";
                label += range.str();
            }
            HWND caption = create_control(font, viewport, L"STATIC", label, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 3000 + control);
            const bool choice = field.is_choice();
            const DWORD combo_style = field.is_editable() ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST;
            HWND input = create_control(font, viewport, choice ? L"COMBOBOX" : L"EDIT", choice ? L"" : drafts[i],
                WS_TABSTOP | (choice ? combo_style | CBS_HASSTRINGS | WS_VSCROLL : ES_AUTOHSCROLL), id_field + control,
                choice ? 0 : WS_EX_CLIENTEDGE);
            if (field.type == EditorField::Type::ReadOnly) SendMessageW(input, EM_SETREADONLY, TRUE, 0);
            if (choice)
            {
                for (const auto& option : field.choices)
                { const std::wstring text = wide(option); SendMessageW(input, CB_ADDSTRING, 0, (LPARAM)text.c_str()); }
                if (field.is_editable())
                {
                    SendMessageW(input, CB_LIMITTEXT, 32767, 0);
                    // Use the edit child to preserve the exact spelling.
                    SetWindowTextW(combo_edit(input), drafts[i].c_str());
                }
                else
                {
                    LRESULT selected = SendMessageW(input, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)drafts[i].c_str());
                    if (selected == CB_ERR)
                        selected = SendMessageW(input, CB_ADDSTRING, 0, (LPARAM)drafts[i].c_str());
                    SendMessageW(input, CB_SETCURSEL, selected, 0);
                }
                SendMessageW(input, CB_SETMINVISIBLE, 12, 0);
            }
            else SendMessageW(input, EM_SETLIMITTEXT, 32767, 0);
            HWND browse = nullptr;
            if (field.file != EditorField::File::None)
                browse = create_control(font, viewport, L"BUTTON", L"Browse...", WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, id_browse + control);
            rows[i] = {caption, input, browse};
            place(rows[i]);
        }
    }

    // Keep the controls alive so navigating never commits or discards a draft.
    void show_rows(size_t first, size_t count, const std::wstring& details)
    {
        if (!rows[first].input) create_rows(first, count, (HFONT)SendMessageW(description, WM_GETFONT, 0, 0));
        inspector = details.empty() ? L"" : L"\r\n\r\n" + details;
        content_height = 0;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto& row = rows[i];
            const bool show = i >= first && i < first + count && enabled(i);
            if (show) place(row);
            for (HWND control : {row.label, row.input, row.browse})
                if (control) ShowWindow(control, show ? SW_SHOWNA : SW_HIDE);
        }
        if (current < first || current >= first + count) { current = first; offset = 0; }
        reveal_field(current);
    }

    void scroll(int request)
    {
        RECT bounds; GetClientRect(viewport, &bounds);
        SCROLLINFO info = { sizeof(info), SIF_TRACKPOS };
        switch (request)
        {
        case SB_LINEUP: offset -= px(row_height() / 2); break;
        case SB_LINEDOWN: offset += px(row_height() / 2); break;
        case SB_PAGEUP: offset -= bounds.bottom; break;
        case SB_PAGEDOWN: offset += bounds.bottom; break;
        case SB_TOP: offset = 0; break;
        case SB_BOTTOM: offset = height(); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION:
            if (GetScrollInfo(viewport, SB_VERT, &info)) offset = info.nTrackPos;
            break;
        default: return;
        }
        layout();
    }

    void wheel(int delta)
    {
        offset -= delta * px(row_height()) / WHEEL_DELTA;
        layout();
    }

    void resize()
    {
        if (IsChild(viewport, GetFocus())) reveal_field(current);
        else layout();
    }

    void focus(size_t index = SIZE_MAX)
    {
        reveal_field(index == SIZE_MAX ? current : index);
        SetFocus(rows[current].input);
    }

    bool empty() const { return fields.empty(); }
    const FormEntry_t& selected() const { return entries[current]; }

    bool dropdown_open() const
    {
        return !rows.empty() && rows[current].label && fields[current].is_choice() &&
            SendMessageW(rows[current].input, CB_GETDROPPEDSTATE, 0, 0);
    }

    bool input_focused() const
    {
        if (rows.empty()) return false;
        HWND input = rows[current].input;
        return GetFocus() == input || IsChild(input, GetFocus());
    }

    void command(int id, int notification)
    {
        const bool browse = id >= id_browse;
        const size_t index = id - (browse ? id_browse : id_field);
        if (index >= rows.size()) return;
        if (browse)
        {
            if (notification == BN_SETFOCUS) reveal_field(index);
            if (notification == BN_CLICKED && rows[index].browse) browse_file(index);
        }
        else if (notification == (!rows[index].label ? BN_SETFOCUS : fields[index].is_choice() ? CBN_SETFOCUS : EN_SETFOCUS))
            reveal_field(index);
    }

    bool browse_current()
    {
        if (rows.empty() || !rows[current].browse || GetFocus() != rows[current].input) return false;
        browse_file(current);
        return true;
    }

    bool changed() const
    {
        for (size_t i = 0; i < rows.size(); ++i)
            if (value(i) != drafts[i]) return true;
        return false;
    }

    // Help and device actions temporarily replace the form.
    void save_drafts(bool detach = false)
    {
        for (size_t i = 0; i < rows.size(); ++i) drafts[i] = value(i);
        if (detach)
            for (const auto& row : rows)
                for (HWND control : {row.label, row.input, row.browse})
                    if (control) DestroyWindow(control);
        rows.clear();
        viewport = description = nullptr;
    }

    /** Add validates only the selected device. Save validates the entire machine. **/
    bool collect(const std::function<void(size_t)>& on_error = {}, bool adding = false)
    {
        auto proposal = fields;
        for (size_t i = 0; i < proposal.size(); ++i)
        {
            if (!enabled(i) || (adding && !IsWindowVisible(rows[i].input))) continue;
            try
            {
                const auto text = value(i);
                if (text != wide(fields[i].value)) proposal[i].value = narrow(text);
                if (!validate_editor_field(proposal[i], &fields[i]))
                    throw std::runtime_error(std::string("Invalid value for ") + entries[i].label + ". Check the field help and permitted values.");
            }
            catch (const std::exception& error)
            {
                if (on_error) on_error(i);
                reveal_field(i); SetFocus(rows[i].input);
                MessageBoxW(GetParent(viewport), wide(error.what()).c_str(), L"Invalid setting", MB_OK | MB_ICONWARNING);
                SetFocus(rows[i].input); return false;
            }
        }
        fields = std::move(proposal);
        return true;
    }
};

/** A device editor owns its labels and help only while its callback runs. **/
struct Win32DeviceForm
{
    struct strings { std::string label, name, help; };
    std::vector<strings> text;
    std::vector<FormEntry_t> entries;
    std::vector<EditorField> fields;
    std::unique_ptr<Win32Form> form;
    Win32Form* shared = nullptr;
    std::string error;
    bool answered = false;

    bool exchange(FormEntry_t source[], std::vector<EditorField>& values)
    {
        if (!form)
        {
            if (values.empty()) return false;
            static const std::map<std::string, const char*> captions = {
                {"type", "Connect to"}, {"type (unavailable)", "Connect to (unavailable)"},
                {"adapter", "Host adapter"}, {"mac", "MAC address"}, {"queue", "Receive queue (frames)"},
                {"crc?", "Calculate frame checksums"}, {"trace packets?", "Log every packet"},
                {"rom file", "ROM file"}, {"dma?", "Bus master DMA"}, {"LPT Output", "Printer output"},
                {"Image format (auto, raw, qcow2)", "Image format"}, {"Autocreate format (raw, qcow2)", "Format of a new image"},
                {"Harddisk or CD-ROM", "Drive type"}, {"Disk model number", "Model number"},
                {"rom", "ROM file"}, {"rom_layout", "ROM layout"}, {"lpt.outfile", "Printer output"},
                {"vga_console", "Console on the display?"}, {"dma", "Bus master DMA"},
                {"crc", "Calculate frame checksums?"}, {"trace_packets", "Log every packet?"},
                {"network", "NAT network"}, {"gateway", "NAT gateway"}, {"dhcp_start", "First DHCP address"},
                {"dhcp_end", "Last DHCP address"}, {"dns", "DNS servers"}, {"dhcp_lease", "DHCP lease (seconds)"},
                {"model_number", "Model number"}, {"serial_number", "Serial number"}, {"rev_number", "Revision number"},
                {"format", "Image format"}, {"autocreate_format", "Format of a new image"},
                {"read_only", "Read-only?"}, {"cdrom", "CD-ROM drive?"}, {"offline", "Offline (failed disk)?"},
                {"speed", "Reported speed"}, {"graphics.multihead", "Multihead graphics?"}
            };
            text.resize(values.size());
            for (size_t i = 0; i < values.size(); ++i)
            {
                const auto& row = source[i];
                auto& copy = text[i];
                copy = {row.label ? row.label : "", row.name ? row.name : "", row.description ? row.description : ""};
                auto caption = captions.find(copy.label);
                if (caption != captions.end()) copy.label = caption->second;
                if (values[i].type == EditorField::Type::ReadOnly) copy.label += " (read-only)";
                entries.push_back({copy.label.c_str(), nullptr, row.name ? copy.name.c_str() : nullptr,
                    copy.help.c_str(), row.validation_callback});
            }
            fields = values;
            form = std::make_unique<Win32Form>(entries.data(), fields);
            return false;
        }
        // A second request means validation or a confirmation refused this edit.
        if (answered) { answered = false; return false; }
        if (values.size() != fields.size())
        {
            error = "The device fields have changed. Please reopen this device.";
            return false;
        }
        for (size_t i = 0; i < values.size(); ++i)
            values[i].value = fields[i].value;
        answered = true;
        return true;
    }
};

class Win32EditorUI final : public EditorUI
{
    enum class kind { menu, form, text };
    struct section
    {
        size_t node, first, count;
        const wchar_t* title;
    };
    struct page
    {
        kind type = kind::menu;
        std::string title;
        std::wstring body;
        const ConfigFileSnapshot* source = nullptr;
        UINT encoding = CP_ACP;
        MenuEntry_t* menu_entries = nullptr;
        Win32Form* surface = nullptr;
        const Win32HardwareTree* hardware = nullptr;
        EditorMachine* machine = nullptr;
        std::unique_ptr<Win32DeviceForm> device;
        bool advanced = false;
        std::vector<size_t> next_path;
        int resume = 0;
        EditorActions actions;
        Win32HardwareTree host_tree;
        size_t host_rows = 0, invalid_host = SIZE_MAX;
        std::vector<section> host_sections;
        std::vector<section> sections;
        const section* settings(size_t node, bool host = false) const
        {
            for (const auto& item : host ? host_sections : sections)
                if (item.node == node) return &item;
            return nullptr;
        }
        std::vector<size_t> menu_indices;
        size_t menu_current = 0;
        const std::vector<EditorDevice>* devices = nullptr;
        int action = pending_action;
        bool main_menu = false;
    };
    HWND owner = nullptr, window = nullptr, viewport = nullptr, list = nullptr;
    HWND heading = nullptr, subtitle = nullptr, description = nullptr;
    HFONT font = nullptr, title_font = nullptr, source_font = nullptr;
    HBRUSH background = nullptr;
    std::vector<HWND> controls;
    HWND tree = nullptr, host_tree = nullptr, tabs = nullptr;
    std::vector<HTREEITEM> nodes, hosts;
    size_t selected_node = 1, selected_host = 1;
    bool on_host = false;
    page* active = nullptr;
    std::exception_ptr failure;
    bool closed = false, building = false;
    int dpi = 96;
    std::wstring machine_name;

    int px(int value) const { return MulDiv(value, dpi, 96); }

    void update_fonts()
    {
        HFONT body = win32_create_font(px(machine ? 12 : 14), FW_NORMAL, L"Segoe UI");
        if (active && active->surface) active->surface->change_dpi(dpi, body);
        win32_replace_font(window, font, body);
        win32_replace_font(window, title_font, win32_create_font(px(machine ? 16 : 22), FW_SEMIBOLD, L"Segoe UI"));
        win32_replace_font(window, source_font, win32_create_font(px(14), FW_NORMAL, L"Consolas"));
        if (!font || !title_font || !source_font) throw std::runtime_error("Unable to create the settings fonts.");
    }

    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* ui = reinterpret_cast<Win32EditorUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            ui = static_cast<Win32EditorUI*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)ui);
        }
        if (!ui) return DefWindowProcW(hwnd, message, wparam, lparam);
        try { return ui->event(hwnd, message, wparam, lparam); }
        catch (...) { ui->failure = std::current_exception(); return 0; }
    }

    HWND add_control(const wchar_t* type, const std::wstring& text, DWORD style, int id, DWORD extended = 0)
    {
        HWND control = create_control(font, window, type, text, style, id, extended);
        controls.push_back(control);
        return control;
    }

    void destroy_controls()
    {
        building = true;
        for (HWND control : controls) DestroyWindow(control);
        controls.clear();
        tabs = host_tree = tree = viewport = list = heading = subtitle = description = nullptr;
        nodes.clear(); hosts.clear();
        building = false;
    }

    void close_device()
    {
        if (!active->device) return;
        building = true;
        active->surface->save_drafts(true);
        active->surface = active->device->shared;
        active->device.reset();
        active->surface->create(viewport, description, font, dpi, true, true);
        building = false;
    }

    // Run the same checked edit on departure and rebuild any affected bus groups.
    bool leave_device(size_t target, int command = 0)
    {
        if (!active->device || !active->surface->changed()) return true;
        if (!active->surface->collect()) return false;
        auto& device = *active->device;
        device.error.clear();
        device.answered = false;
        const auto& path = active->hardware->rows.at((on_host ? selected_node : target) - 1).device;
        active->next_path = path;
        if (active->advanced) active->actions.advanced();
        else active->machine->apply(active->actions.edit, active->next_path);
        if (!device.answered || !device.error.empty())
        {
            if (!device.error.empty())
                MessageBoxW(window, control_text(device.error.c_str()).c_str(), L"Device settings", MB_OK | MB_ICONWARNING);
            active->surface->focus();
            return false;
        }
        if (on_host)
        {
            device.shared->reload_host(*active->machine);
            return true;
        }
        // Groups and implicit controllers have no stable child index.
        if (target != selected_node && path.size() <= 1) active->next_path.clear();
        selected_node = target;
        active->resume = command;
        active->action = refresh_action;
        PostMessageW(window, WM_NULL, 0, 0);
        return true;
    }

    void select_device(size_t index, bool advanced = false)
    {
        close_device();
        (on_host ? selected_host : selected_node) = index;
        const auto& hardware = on_host ? active->host_tree : *active->hardware;
        const auto& row = hardware.rows.at(index - 1);
        const auto* settings = active->settings(index, on_host);
        if (on_host)
            active->actions = index == 1 ? active->machine->host_actions(active->surface->host_keys()) : EditorActions{};
        else active->actions = active->machine->actions(row.device, index == 1);
        const auto& actions = active->actions;
        const bool toggle = actions.advanced && (settings || actions.edit);
        active->advanced = actions.advanced && (advanced || !toggle);
        if (active->advanced || (!settings && actions.edit))
        {
            active->device = std::make_unique<Win32DeviceForm>();
            (active->advanced ? actions.advanced : actions.edit)();
            if (!active->device->form) active->device.reset();
            else
            {
                building = true;
                active->device->shared = active->surface;
                active->surface->save_drafts(true);
                active->surface = active->device->form.get();
                active->surface->create(viewport, description, font, dpi, true, true);
                building = false;
            }
        }
        EnableWindow(GetDlgItem(window, id_add), !!actions.add);
        EnableWindow(GetDlgItem(window, id_remove), !!actions.remove);
        ShowWindow(GetDlgItem(window, id_edit), actions.edit && !active->device ? SW_SHOWNA : SW_HIDE);
        SetDlgItemTextW(window, id_advanced, settings ? L"Show &advanced settings" : L"Show &every setting");
        CheckDlgButton(window, id_advanced, active->advanced ? BST_CHECKED : BST_UNCHECKED);
        ShowWindow(GetDlgItem(window, id_advanced), toggle ? SW_SHOWNA : SW_HIDE);
        SetWindowTextW(subtitle, settings && settings->title ? settings->title : row.label.c_str());
        if (viewport) ShowWindow(viewport, settings || active->device ? SW_SHOWNA : SW_HIDE);
        layout();
        if (active->device)
            active->surface->show_rows(0, active->device->fields.size(), L"");
        else if (settings)
            active->surface->show_rows(settings->first, settings->count, row.inspector);
        else SetWindowTextW(description, row.inspector.c_str());
    }

    void refresh_host()
    {
        const auto& machine = *active->machine;
        const bool graphical = active->surface->select_backend(machine);
        auto& rows = active->host_tree.rows;
        rows.resize(active->host_rows);
        active->host_sections.clear();
        for (const auto& item : machine.host)
        {
            const bool root = active->host_sections.empty();
            if (!root && !graphical) break;
            if (!root) rows.push_back({1, wide(item.label), L""});
            active->host_sections.push_back({root ? 1u : rows.size(), item.first, item.count, nullptr});
        }
        const bool previous = building;
        building = true;
        TreeView_DeleteAllItems(host_tree);
        hosts = active->host_tree.populate(host_tree);
        if (hosts.empty()) throw std::runtime_error("Unable to display the host settings.");
        if (selected_host >= hosts.size()) selected_host = 1;
        TreeView_SelectItem(host_tree, hosts.at(selected_host));
        building = previous;
    }

    void reveal_setting(size_t field)
    {
        if (!tree) return;
        const bool host = field >= active->machine->host.front().first;
        if (host != on_host) select_tab(host);
        for (const auto& item : host ? active->host_sections : active->sections)
            if (field >= item.first && field < item.first + item.count)
            {
                if (item.node == (host ? selected_host : selected_node)) select_device(item.node);
                else TreeView_SelectItem(host ? host_tree : tree, (host ? hosts : nodes).at(item.node));
                return;
            }
    }

    void select_tab(bool host)
    {
        if (host != on_host && !leave_device(selected_node))
        {
            TabCtrl_SetCurSel(tabs, on_host);
            return;
        }
        on_host = host;
        if (active->action == refresh_action) return;
        TabCtrl_SetCurSel(tabs, host);
        ShowWindow(tree, host ? SW_HIDE : SW_SHOWNA);
        ShowWindow(host_tree, host ? SW_SHOWNA : SW_HIDE);
        ShowWindow(GetDlgItem(window, id_add), host ? SW_HIDE : SW_SHOWNA);
        ShowWindow(GetDlgItem(window, id_remove), host ? SW_HIDE : SW_SHOWNA);
        select_device(host ? selected_host : selected_node);
    }

    void update_description()
    {
        if (!active || !description || active->type == kind::text) return;
        if (active->devices)
        {
            const auto& item = active->devices->at(active->menu_current);
            SetWindowTextW(subtitle, wide(item.label).c_str());
            SetWindowTextW(description, control_text(item.help).c_str());
            if (viewport)
            {
                const auto& section = active->sections.at(active->menu_current);
                ShowWindow(viewport, section.count ? SW_SHOWNA : SW_HIDE);
                if (section.count) active->surface->show_rows(section.first, section.count, wide(item.help));
            }
            layout();
            return;
        }
        const char* body = "";
        if (active->type == kind::menu && !active->menu_indices.empty())
            body = active->menu_entries[active->menu_indices[active->menu_current]].description;
        SetWindowTextW(description, control_text(body).c_str());
    }

    void layout_machine(int width, int height)
    {
        const int margin = px(12), top = px(40), bottom = height - px(50);
        const int left = width * 47 / 100, right = left + margin, content = width - margin - right;
        const int buttons = bottom - px(30), footer = height - px(37);
        auto button = [&](int id, int x, int y) {
            MoveWindow(GetDlgItem(window, id), x, y, px(88), px(26), TRUE);
        };
        MoveWindow(tabs, margin, margin, left - margin, px(26), TRUE);
        MoveWindow(on_host ? host_tree : tree, margin, top, left - margin,
            bottom - top - px(on_host ? 4 : 38), TRUE);
        button(id_add, left - px(184), buttons);
        button(id_remove, left - px(88), buttons);

        MoveWindow(subtitle, right, px(14), content, top - px(14), TRUE);
        const bool form = viewport && IsWindowVisible(viewport);
        HWND toggle = GetDlgItem(window, id_advanced);
        const int extra = IsWindowVisible(toggle) ? px(26) : 0;
        const int end = bottom - px(IsWindowVisible(GetDlgItem(window, id_edit)) ? 38 : 4);
        // Expand help once the form fits.
        const int help_height = std::clamp(end - top - extra - px(on_host ? 428 : 404), px(48), px(active->device ? 88 : 120));
        const int help = form ? std::max(top + px(48), end - help_height) : top;
        if (form) MoveWindow(viewport, right, top, content, help - top - px(8) - extra, TRUE);
        MoveWindow(toggle, right, help - extra, content, px(20), TRUE);
        MoveWindow(description, right, help, content, std::max(1, end - help), TRUE);
        button(id_edit, right, buttons);
        button(id_help, margin, footer);
        button(IDOK, width - margin - px(184), footer);
        button(IDCANCEL, width - margin - px(88), footer);
    }

    void layout()
    {
        if (!active || !subtitle || building) return;
        RECT bounds; GetClientRect(window, &bounds);
        const int width = bounds.right, height = bounds.bottom, margin = px(20);
        if (tree) return layout_machine(width, height);
        if (active->devices)
        {
            const int left = width / 3 + margin, right = width - margin, bottom = height - px(60);
            MoveWindow(heading, margin, margin, left - 2 * margin, px(32), TRUE);
            MoveWindow(list, margin, px(62), left - 2 * margin, bottom - px(76), TRUE);
            MoveWindow(subtitle, left, margin, right - left, px(32), TRUE);
            MoveWindow(description, left, px(62), right - left, px(94), TRUE);
            if (viewport) MoveWindow(viewport, left - px(12), px(168), right - left + px(28), bottom - px(182), TRUE);
            MoveWindow(GetDlgItem(window, IDOK), right - px(204), bottom + px(8), px(96), px(32), TRUE);
            MoveWindow(GetDlgItem(window, IDCANCEL), right - px(96), bottom + px(8), px(96), px(32), TRUE);
            return;
        }
        MoveWindow(heading, margin, px(16), width - margin * 2, px(32), TRUE);
        MoveWindow(subtitle, margin, px(52), width - margin * 2, px(26), TRUE);
        const bool wrap = GetDlgItem(window, id_quit) && width < px(610);
        int bottom = height - px(wrap ? 100 : 60);
        const int left = margin;
        const int content_width = width - left - margin;
        int top = px(94);
        if (list || (viewport && IsWindowVisible(viewport)))
        {
            const int content_height = std::max(px(90), bottom - px(250));
            MoveWindow(list ? list : viewport, left, top, content_width, content_height, TRUE);
            top += content_height + px(10);
        }
        MoveWindow(description, left, top, content_width, std::max(px(60), bottom - px(16) - top), TRUE);
        const int first = 144, second = 164;
        auto button = [&](int id, int x, int w) {
            if (HWND control = GetDlgItem(window, id)) MoveWindow(control, x, bottom + px(8), px(w), px(32), TRUE);
        };
        button(IDOK, margin, first - 12);
        button(IDCANCEL, margin + px(first), second - 12);
        button(id_help, margin + px(first + second), 116);
        if (wrap) bottom += px(40);
        button(id_quit, width - margin - px(132), 132);
    }

    void build_page(page& current)
    {
        building = true;
        if (!current.hardware)
        {
            heading = add_control(L"STATIC", current.source ? L"Edit configuration as text" : L"Machine settings", SS_LEFT, 101);
            SendMessageW(heading, WM_SETFONT, (WPARAM)title_font, TRUE);
        }
        subtitle = current.source ? add_control(L"STATIC", current.source->requested_path.wstring(), SS_PATHELLIPSIS | SS_NOPREFIX, 102) :
            add_control(L"STATIC", wide(current.title), SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 102);
        if (current.devices)
        {
            SetWindowTextW(heading, L"Add a device");
            SendMessageW(subtitle, WM_SETFONT, (WPARAM)title_font, TRUE);
        }
        if (current.type == kind::menu || current.devices)
        {
            list = add_control(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP,
                id_menu, WS_EX_CLIENTEDGE);
            if (current.devices)
                for (const auto& item : *current.devices)
                    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)wide(item.label).c_str());
            for (size_t index : current.menu_indices)
            {
                const auto& item = current.menu_entries[index];
                std::wstring label = wide(item.text);
                if (item.select_callback) label += L"  >";
                SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)label.c_str());
            }
            SendMessageW(list, LB_SETCURSEL, current.menu_current, 0);
        }
        if (current.hardware)
        {
            SendMessageW(subtitle, WM_SETFONT, (WPARAM)title_font, TRUE);
            tabs = add_control(WC_TABCONTROLW, L"", WS_TABSTOP, id_tabs);
            for (const auto* label : { L"Devices", L"Window and input" })
            {
                TCITEMW tab = { TCIF_TEXT };
                tab.pszText = const_cast<wchar_t*>(label);
                if (SendMessageW(tabs, TCM_INSERTITEMW, INT_MAX, (LPARAM)&tab) < 0)
                    throw std::runtime_error("Unable to create the settings tabs.");
            }
            const DWORD style = WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS;
            tree = add_control(WC_TREEVIEWW, L"", style, id_tree, WS_EX_CLIENTEDGE);
            host_tree = add_control(WC_TREEVIEWW, L"", style, id_host, WS_EX_CLIENTEDGE);
            add_control(L"BUTTON", L"A&dd...", WS_TABSTOP | BS_PUSHBUTTON, id_add);
            add_control(L"BUTTON", L"&Edit...", WS_TABSTOP | BS_PUSHBUTTON, id_edit);
            add_control(L"BUTTON", L"", WS_TABSTOP | BS_CHECKBOX, id_advanced);
            add_control(L"BUTTON", L"&Remove...", WS_TABSTOP | BS_PUSHBUTTON, id_remove);
            nodes = current.hardware->populate(tree);
            if (nodes.empty()) throw std::runtime_error("Unable to display the hardware tree.");
            TreeView_SelectItem(tree, nodes.at(selected_node));
        }
        if (current.surface)
        {
            const DWORD edge = current.devices || tree ? 0 : WS_EX_CLIENTEDGE;
            viewport = CreateWindowExW(WS_EX_CONTROLPARENT | edge, form_window_class, L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 1, 1, window, nullptr, GetModuleHandleW(nullptr), this);
            if (!viewport) throw std::runtime_error("Unable to create the settings form.");
            controls.push_back(viewport);
        }
        const DWORD style = current.source ? ES_WANTRETURN | ES_AUTOHSCROLL | WS_HSCROLL : ES_READONLY;
        if (current.devices)
            description = add_control(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 103);
        else
        {
            description = add_control(L"EDIT", L"",
                ES_MULTILINE | style | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 103, tree ? 0 : WS_EX_CLIENTEDGE);
            SendMessageW(description, EM_SETLIMITTEXT, current.source ? 0 : 1024 * 1024, 0);
        }
        if (current.surface) current.surface->create(viewport, description, font, dpi, !!machine, !!tree);
        const auto caption = current.devices ? L"&Add" : tree || current.source ? L"&Save" : current.type == kind::menu ? L"&Open" :
            current.type == kind::form ? L"&Apply" : L"&Close";
        add_control(L"BUTTON", caption, WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        if (current.source || current.devices) add_control(L"BUTTON", L"&Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
        else if (current.type != kind::text)
        {
            add_control(L"BUTTON", current.type == kind::form ? L"&Cancel" : current.main_menu ? L"&Save and close" : L"&Back",
                WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
            add_control(L"BUTTON", L"&Help (F1)", WS_TABSTOP | BS_PUSHBUTTON, id_help);
            if (!tree) add_control(L"BUTTON", L"Cancel &all", WS_TABSTOP | BS_PUSHBUTTON, id_quit);
        }
        building = false;
        if (tree)
        {
            refresh_host();
            select_tab(on_host);
        }
        else layout();
        // Let the control reach its final width before wrapping long values.
        if (current.type == kind::text)
        {
            if (current.source) SendMessageW(description, WM_SETFONT, (WPARAM)source_font, FALSE);
            if (!SetWindowTextW(description, current.body.c_str()) ||
                (current.source && window_text(description) != current.body))
                throw std::runtime_error("Unable to display the complete text.");
        }
        else if (list) update_description();
        InvalidateRect(window, nullptr, TRUE);
        if (tree)
        {
            if (current.invalid_host != SIZE_MAX)
            {
                reveal_setting(current.invalid_host);
                current.surface->focus(current.invalid_host);
                current.invalid_host = SIZE_MAX;
            }
            else SetFocus(on_host ? host_tree : tree);
        }
        else if (current.source) SetFocus(description);
        else if (list) SetFocus(list);
        else if (current.surface && !current.surface->empty()) current.surface->focus();
        else SetFocus(GetDlgItem(window, IDOK));
        UpdateWindow(window);
    }

    static void check_saved_session(const ConfigFileSnapshot& file)
    {
        for (const auto* path : { &file.requested_path, &file.path })
            if (std::filesystem::exists(std::filesystem::symlink_status(path->wstring() + L".suspend")))
                throw std::runtime_error("Resume or discard the saved session before editing this configuration.");
    }

    bool confirm_discard() const
    {
        return !active || !active->source || window_text(description) == active->body ||
            MessageBoxW(window, L"Discard your changes to this configuration?", L"Edit configuration as text",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
    }

    void save_text()
    {
        const auto& file = *active->source;
        const auto draft = window_text(description);
        if (draft == active->body) return;
        auto bytes = narrow(draft, active->encoding);
        if (wide(bytes, active->encoding) != draft)
            throw std::runtime_error("The edited text cannot be saved in the original encoding.");
        if (file.text.find('\r') == std::string::npos)
            bytes.erase(std::remove(bytes.begin(), bytes.end(), '\r'), bytes.end());
        else if (file.text.find('\n') == std::string::npos)
            bytes.erase(std::remove(bytes.begin(), bytes.end(), '\n'), bytes.end());
        if (active->encoding == CP_UTF8) bytes.insert(0, "\xef\xbb\xbf");
        ConfigDeviceInfo gui;
        inspect_editor_draft(bytes, gui);
        check_saved_session(file);
        save_config_file(file, bytes);
    }

    LRESULT event(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case WM_CLOSE: if (confirm_discard()) closed = true; return 0;
        case WM_DPICHANGED:
            if (hwnd == window && HIWORD(wparam) && lparam)
            {
                dpi = HIWORD(wparam);
                update_fonts();
                win32_set_dpi_bounds(window, *reinterpret_cast<const RECT*>(lparam));
                layout();
                if (viewport && active && active->surface) active->surface->resize();
                RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            }
            return 0;
        case WM_DISPLAYCHANGE:
            if (hwnd == window) win32_refit_window(window);
            break;
        case WM_SIZE:
            if (hwnd == window && wparam != SIZE_MINIMIZED) layout();
            else if (hwnd == viewport && active && active->surface && !building) active->surface->resize();
            return 0;
        case WM_GETMINMAXINFO:
            if (hwnd == window)
            {
                const RECT work = win32_work_area(window);
                reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = {
                    std::min<LONG>(px(780), work.right - work.left), std::min<LONG>(px(600), work.bottom - work.top) };
            }
            return 0;
        case WM_NOTIFY:
        {
            const auto* notice = reinterpret_cast<const NMHDR*>(lparam);
            if (building || !active || active->action != pending_action) break;
            if (tree && notice->hwndFrom == (on_host ? host_tree : tree) && active->device &&
                (notice->code == TVN_SELCHANGINGW || notice->code == TVN_SELCHANGINGA))
            {
                const size_t target = reinterpret_cast<const NMTREEVIEWW*>(lparam)->itemNew.lParam;
                return !target || !leave_device(target);
            }
            if (tabs && notice->hwndFrom == tabs && notice->code == TCN_SELCHANGE)
                select_tab(TabCtrl_GetCurSel(tabs) == 1);
            else if (tree && notice->hwndFrom == (on_host ? host_tree : tree) &&
                (notice->code == TVN_SELCHANGEDW || notice->code == TVN_SELCHANGEDA))
                select_device(reinterpret_cast<const NMTREEVIEWW*>(lparam)->itemNew.lParam);
            break;
        }
        case WM_COMMAND:
        {
            if (!active || building) return 0;
            const int id = LOWORD(wparam), notification = HIWORD(wparam);
            if (active->surface && id >= id_field)
            {
                if (tree && on_host && !active->device && id == id_field + active->machine->host.front().first &&
                    (notification == CBN_SELCHANGE || notification == CBN_CLOSEUP))
                {
                    refresh_host();
                    if (on_host) select_device(selected_host);
                }
                active->surface->command(id, notification);
                return 0;
            }
            if (id == id_menu)
            {
                const LRESULT selected = SendMessageW(list, LB_GETCURSEL, 0, 0);
                if (selected != LB_ERR) active->menu_current = selected;
                update_description();
                if (notification == LBN_DBLCLK) SendMessageW(window, WM_COMMAND, IDOK, 0);
                return 0;
            }
            if (id == id_quit) { closed = true; return 0; }
            if (id == id_help && active->device)
            {
                const auto& field = active->surface->selected();
                MessageBoxW(window, control_text(field.description).c_str(), wide(field.label).c_str(), MB_OK);
                return 0;
            }
            if (id == id_help) { active->action = help_action; return 0; }
            if (id == id_advanced && active->actions.advanced)
            {
                const auto index = on_host ? selected_host : selected_node;
                const bool show = !active->advanced;
                if (leave_device(index, show ? id_advanced : 0) && active->action != refresh_action)
                    select_device(index, show);
                return 0;
            }
            if (active->device && (id == IDOK || (id == id_add && active->actions.add) ||
                (id == id_remove && active->actions.remove)))
            {
                if (!leave_device(selected_node, id) || active->action == refresh_action) return 0;
                close_device();
            }
            if ((id == id_add && active->actions.add) || (id == id_edit && !active->device && active->actions.edit) ||
                (id == id_remove && active->actions.remove))
            { active->action = id; return 0; }
            if (id == IDCANCEL) { if (confirm_discard()) active->action = IDCANCEL; return 0; }
            if (id == IDOK)
            {
                if (active->source)
                {
                    try { save_text(); active->action = IDOK; }
                    catch (const std::exception& error)
                    {
                        MessageBoxW(window, wide(error.what()).c_str(), L"Cannot save configuration", MB_OK | MB_ICONERROR);
                        SetFocus(description);
                    }
                    return 0;
                }
                auto reveal = [&](size_t field) { reveal_setting(field); };
                if (!active->surface || (active->devices && !IsWindowVisible(viewport)) ||
                    active->surface->collect(reveal, active->devices != nullptr)) active->action = IDOK;
                return 0;
            }
            break;
        }
        case WM_VSCROLL:
            if (hwnd == viewport && active && active->surface)
            { active->surface->scroll(LOWORD(wparam)); return 0; }
            break;
        case WM_MOUSEWHEEL:
            if (active && active->surface && IsWindowVisible(viewport))
            { active->surface->wheel(GET_WHEEL_DELTA_WPARAM(wparam)); return 0; }
            break;
        case WM_CTLCOLORSTATIC:
            if (tree || (machine && hwnd == viewport))
            {
                SetTextColor((HDC)wparam, GetSysColor(COLOR_WINDOWTEXT));
                SetBkColor((HDC)wparam, GetSysColor(COLOR_WINDOW));
                return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
            }
            if ((HWND)lparam == heading || (HWND)lparam == subtitle || (active && active->devices))
            { SetTextColor((HDC)wparam, RGB(35,48,66)); SetBkColor((HDC)wparam, RGB(245,247,250)); return (LRESULT)background; }
            break;
        case WM_ERASEBKGND:
        {
            RECT bounds; GetClientRect(hwnd, &bounds);
            const bool inset = hwnd == viewport && active && !active->devices;
            FillRect((HDC)wparam, &bounds, tree || inset ? GetSysColorBrush(COLOR_WINDOW) : background);
            if (tree && hwnd == window)
            {
                bounds.top = bounds.bottom - px(48);
                FillRect((HDC)wparam, &bounds, GetSysColorBrush(COLOR_BTNFACE));
            }
            return 1;
        }
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

    int run_page(page& current)
    {
        current.action = pending_action; active = &current;
        try
        {
            build_page(current);
            if (current.resume)
            {
                const int command = current.resume;
                current.resume = 0;
                SendMessageW(window, WM_COMMAND, command, 0);
            }
            while (!closed && !failure && current.action == pending_action)
            {
                MSG message;
                const int result = GetMessageW(&message, nullptr, 0, 0);
                if (result <= 0) { closed = true; break; }
                if (message.message == WM_KEYDOWN && (message.hwnd == window || IsChild(window, message.hwnd)))
                {
                    const bool dropdown = current.surface && current.surface->dropdown_open();
                    if (message.wParam == VK_F1 && current.type != kind::text) { SendMessageW(window, WM_COMMAND, id_help, 0); continue; }
                    if (message.wParam == VK_F2) { SendMessageW(window, WM_COMMAND, current.type == kind::menu ? IDCANCEL : IDOK, 0); continue; }
                    if (message.wParam == VK_F3) { if (confirm_discard()) closed = true; continue; }
                    if (message.wParam == VK_F4 && current.surface && current.surface->browse_current()) continue;
                    if (message.wParam == VK_ESCAPE && !dropdown)
                    {
                        if (current.main_menu) current.action = id_quit;
                        else if (confirm_discard()) current.action = IDCANCEL;
                        continue;
                    }
                    if (tabs && !dropdown && message.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0)
                    {
                        SetFocus(tabs);
                        select_tab(!on_host);
                        continue;
                    }
                    if (message.wParam == VK_RETURN && tree && GetFocus() == (on_host ? host_tree : tree))
                    {
                        if (IsWindowVisible(viewport)) current.surface->focus();
                        else if (current.actions.edit) current.action = id_edit;
                        else if (current.actions.add) current.action = id_add;
                        else SetFocus(description);
                        continue;
                    }
                    if (message.wParam == VK_RETURN && !dropdown &&
                        (GetFocus() == list || (current.surface && current.surface->input_focused())))
                    { SendMessageW(window, WM_COMMAND, IDOK, 0); continue; }
                }
                if (!IsDialogMessageW(window, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
            }
            if (current.surface && (current.action == help_action || current.action == id_add ||
                                    current.action == id_remove || current.action == id_edit ||
                                    (current.devices && current.action == IDOK)))
                current.surface->save_drafts();
        }
        catch (...) { active = nullptr; destroy_controls(); throw; }
        active = nullptr; destroy_controls();
        if (failure) std::rethrow_exception(failure);
        if (closed) throw EditorClosed{};
        return current.action;
    }

public:
    explicit Win32EditorUI(HWND parent = nullptr, const std::wstring& configuration = L"es40.cfg")
        : owner(parent), machine_name(configuration.substr(configuration.find_last_of(L"\\/") + 1)) {}
    ~Win32EditorUI() override { shutdown(); }
    void initialize() override
    {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_STANDARD_CLASSES | ICC_TREEVIEW_CLASSES | ICC_TAB_CLASSES}; InitCommonControlsEx(&controls);
        dpi = win32_window_dpi(owner);
        background = CreateSolidBrush(RGB(245,247,250));
        for (const wchar_t* name : { editor_window_class, form_window_class })
        {
            WNDCLASSEXW type = {sizeof(type)}; type.lpfnWndProc = procedure; type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = name; type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            type.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
            if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                throw std::runtime_error("Unable to register the native configuration editor.");
        }
        window = CreateWindowExW(WS_EX_CONTROLPARENT, editor_window_class, (machine_name + L" - ES40 machine settings").c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, px(1000), px(790), owner, nullptr, GetModuleHandleW(nullptr), this);
        if (!window) throw std::runtime_error("Unable to open the native configuration editor.");
        dpi = win32_window_dpi(window);
        update_fonts();
        RECT bounds;
        if (GetWindowRect(window, &bounds))
        {
            RECT frame = { 0, 0, px(820), px(580) };
            if (machine && win32_adjust_window_rect(frame, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT, dpi))
            {
                bounds.right = bounds.left + frame.right - frame.left;
                bounds.bottom = bounds.top + frame.bottom - frame.top;
            }
            else
            {
                bounds.right = bounds.left + px(1000);
                bounds.bottom = bounds.top + px(790);
            }
            win32_set_dpi_bounds(window, bounds);
        }
        ShowWindow(window, SW_SHOWNORMAL); SetForegroundWindow(window);
    }
    void shutdown() override
    {
        active = nullptr; destroy_controls();
        if (window) { DestroyWindow(window); window = nullptr; }
        if (font) { DeleteObject(font); font = nullptr; }
        if (title_font) { DeleteObject(title_font); title_font = nullptr; }
        if (source_font) { DeleteObject(source_font); source_font = nullptr; }
        if (background) { DeleteObject(background); background = nullptr; }
    }
    void edit_text(const std::filesystem::path& path, HANDLE lock)
    {
        const auto file = read_config_file(path);
        const auto name = win32_configuration_lock::mutex_name(file.path);
        HANDLE expected = OpenMutexW(MUTEX_MODIFY_STATE, FALSE, name.c_str());
        const bool locked = expected && win32_configuration_lock::matches(expected, lock);
        if (expected) CloseHandle(expected);
        if (!locked) throw std::runtime_error("Open the configuration from the Machine menu.");

        check_saved_session(file);
        page current;
        current.type = kind::text;
        current.source = &file;
        current.encoding = file.text.compare(0, 3, "\xef\xbb\xbf") == 0 ? CP_UTF8 : CP_ACP;
        const auto bytes = file.text.substr(current.encoding == CP_UTF8 ? 3 : 0);
        if (bytes.size() > INT_MAX / 2 || bytes.find('\0') != std::string::npos ||
            narrow(wide(bytes, current.encoding), current.encoding) != bytes)
            throw std::runtime_error("The configuration cannot be edited as text without losing data.");
        current.body = control_text(bytes.c_str(), current.encoding);
        initialize();
        run_page(current);
    }

    void banner() override {}
    void text(const char* title, const char* body) override
    {
        if (active && active->device)
        {
            active->device->error = body;
            return;
        }
        page current; current.type = kind::text; current.title = title ? title : "Information"; current.body = control_text(body);
        run_page(current);
    }
    size_t menu(const char* title, MenuEntry_t entries[], size_t count, int, int) override
    {
        if (active && active->device)
        {
            if (active->device->answered && count == 2 && entries[1].text && !strcmp(entries[1].text, "Remove") &&
                MessageBoxW(window, wide(title).c_str(), L"Device settings", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES)
                return 1;
            return MENU_SEL_EXIT;
        }
        page current; current.type = kind::menu; current.title = title ? title : "Settings"; current.menu_entries = entries;
        current.main_menu = current.title == "Main menu";
        for (size_t i = 0; i < count; ++i) if (entries[i].text) current.menu_indices.push_back(i);
        if (current.menu_indices.empty()) return MENU_SEL_EXIT;
        for (;;)
        {
            const int action = run_page(current);
            if (action == IDCANCEL) return MENU_SEL_EXIT;
            if (action == id_quit) return MENU_SEL_QUIT;
            const size_t selected = current.menu_indices[current.menu_current];
            if (action == help_action) { text(entries[selected].text, entries[selected].description); continue; }
            if (!entries[selected].select_callback) return selected;
            entries[selected].select_callback(entries[selected].text);
        }
    }
    /** Keep field drafts when switching devices. **/
    void add_device(std::vector<EditorDevice>& devices)
    {
        page current;
        current.type = kind::form;
        current.devices = &devices;
        std::vector<FormEntry_t> entries;
        std::vector<EditorField> fields;
        for (const auto& item : devices)
        {
            current.sections.push_back({current.sections.size(), fields.size(), item.fields.size(), nullptr});
            entries.insert(entries.end(), item.entries.begin(), item.entries.end());
            fields.insert(fields.end(), item.fields.begin(), item.fields.end());
        }
        Win32Form surface(entries.data(), fields);
        if (!fields.empty()) current.surface = &surface;
        while (run_form(current) == IDOK)
        {
            const auto& section = current.sections.at(current.menu_current);
            auto& device = devices[current.menu_current];
            auto first = fields.begin() + section.first;
            device.fields.assign(first, first + section.count);
            if (device.add(device.fields)) return;
        }
    }

    bool edit_machine(EditorMachine& draft, FormEntry_t entries[], std::vector<EditorField>& fields)
    {
        Win32Form surface(entries, fields);
        std::vector<size_t> path;
        std::wstring next_label;
        int resume = 0;
        bool retry = draft.invalid_cpu || draft.invalid_system || draft.invalid_port != SIZE_MAX;
        if (retry) on_host = false;
        for (;;)
        {
            Win32HardwareTree hardware;
            page current;
            machine_page(current, hardware, draft, retry);
            current.resume = resume;
            current.invalid_host = draft.invalid_host;
            draft.invalid_host = SIZE_MAX;
            retry = false;
            if (!fields.empty()) current.surface = &surface;
            if (selected_node > hardware.rows.size()) selected_node = 1;
            // A move or removal can change the bus groups and row numbers.
            if (!path.empty() || !next_label.empty())
            {
                selected_node = 1;
                for (size_t i = 0; i < hardware.rows.size(); ++i)
                {
                    const auto& row = hardware.rows[i];
                    if (path.empty() ? row.label == next_label : row.device == path)
                    {
                        selected_node = i + 1;
                        break;
                    }
                }
                next_label.clear();
            }
            const int action = run_form(current);
            resume = current.resume;
            if (action == refresh_action)
            {
                path = std::move(current.next_path);
                if (path.empty()) next_label = hardware.rows.at(selected_node - 1).label;
                continue;
            }
            if (action == IDOK || action == IDCANCEL) return action == IDOK;
            path = hardware.rows.at(selected_node - 1).device;
            const auto& actions = current.actions;
            draft.apply([&] {
                if (action == id_add) actions.add();
                else if (action == id_edit) actions.edit();
                else if (action == id_remove && actions.remove())
                {
                    path.pop_back();
                    selected_node = 1;
                }
            }, path);
        }
    }

    void machine_page(page& current, Win32HardwareTree& hardware, EditorMachine& draft, bool retry)
    {
        ConfigDeviceInfo gui;
        std::vector<ConfigDeviceInfo> others;
        const auto system = draft.inspect(gui, others);
        hardware.limit = 1024 * 1024;
        auto append = [&](const ConfigDeviceInfo& device, const std::vector<size_t>& slots = {})
        {
            if (!hardware.append(device, {}, 0, slots)) throw std::runtime_error("Hardware tree exceeds the editor display limit.");
        };
        append(system, draft.cpu_slots);
        auto& host = current.host_tree;
        host.limit = hardware.limit;
        if (!gui.name.empty() && !host.append(gui)) throw std::runtime_error("Host tree exceeds the editor display limit.");
        if (host.rows.empty()) host.rows.push_back({});
        host.rows.front() = {0, wide(draft.host.front().label), L""};
        current.host_rows = host.rows.size();
        for (const auto& device : others) append(device);
        if (!draft.serial_error.empty())
            hardware.rows.front().inspector += L"\r\n\r\nSerial settings unavailable. " + wide(draft.serial_error);

        current.type = kind::form; current.hardware = &hardware; current.machine = &draft;
        const size_t cpu_first = draft.host.front().first - draft.cpu_fields;
        if (draft.system_fields)
            current.sections.push_back({1, cpu_first - draft.system_fields, draft.system_fields, L"System settings"});
        if (draft.cpu_fields)
            current.sections.push_back({hardware.processor_group, cpu_first, draft.cpu_fields, L"Shared settings"});
        if (retry && draft.invalid_cpu) selected_node = hardware.processor_group;
        if (!draft.cpu_error.empty())
            hardware.rows.front().inspector.insert(0, wide(draft.cpu_error) + L"\r\n\r\n");
        if (retry && draft.invalid_system) selected_node = 1;
        if (draft.serial_keys.empty()) return;
        for (size_t i = 0; i < draft.serial.size(); ++i)
        {
            size_t node;
            if (draft.serial[i] == SIZE_MAX)
            {
                hardware.rows.push_back({1, L"serial" + std::to_wstring(i) + L"  (Default)",
                    L"Change a setting to add this port to the configuration."});
                node = hardware.rows.size();
            }
            else node = hardware.children.at(draft.serial[i]);
            current.sections.push_back({node, i * SerialForm::Count, SerialForm::Count, L"Serial settings"});
            if (retry && draft.invalid_port == i) selected_node = node;
        }
    }

    bool form(const char* title, FormEntry_t entries[], std::vector<EditorField>& fields) override
    {
        if (active && active->device) return active->device->exchange(entries, fields);
        page current; current.type = kind::form; current.title = title ? title : "Settings";
        Win32Form surface(entries, fields);
        current.surface = &surface;
        return run_form(current) == IDOK;
    }

private:
    int run_form(page& current)
    {
        for (;;)
        {
            const int action = run_page(current);
            if (action == help_action)
            {
                if (current.devices)
                {
                    const auto& item = current.devices->at(current.menu_current);
                    text(item.label, item.help);
                }
                else if (current.hardware && on_host)
                {
                    if (current.settings(selected_host, true))
                        text(current.surface->selected().label, current.surface->selected().description);
                    else text("Window and input", "This item is read-only.");
                }
                else if (current.actions.remove)
                    text("Machine settings", "Remove asks before detaching this device and its children. Image files are kept.\n"
                         "Where available, Add lists vacant drive positions. F2 saves changes. Escape in the tree cancels them.");
                else if (current.actions.add && !current.settings(selected_node))
                    text("Add device", "Add lists devices for the system or free positions on a controller. Apply updates the draft. F2 in the tree saves all changes.");
                else if (!current.settings(selected_node) && current.actions.edit)
                    text("Machine settings", "Enter opens this device. Apply returns to the tree. F2 in the tree saves all changes. Escape in the tree cancels them.");
                else if (current.hardware && !current.settings(selected_node))
                    text("Machine settings", "This item is read-only. Select an editable device to change settings.\nF2 saves the configuration. Escape cancels all changes.");
                else if (current.surface && !current.surface->empty())
                    text(current.surface->selected().label, current.surface->selected().description);
                continue;
            }
            return action;
        }
    }
};

// Capture startup errors, leaving stdout available for configuration output.
class Win32EditorDiagnostics
{
    FILE* file = nullptr;
    int output = -1, error = -1;
public:
    explicit Win32EditorDiagnostics(bool capture_stdout)
    {
        // MSVC tmpfile can use the drive root, which ordinary users cannot
        // write. Use the user's temporary directory and delete-on-close.
        wchar_t directory[MAX_PATH] = {}, path[MAX_PATH] = {};
        const DWORD length = GetTempPathW(MAX_PATH, directory);
        if (!length || length >= MAX_PATH || !GetTempFileNameW(directory, L"es4", 0, path)) return;
        HANDLE handle = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle == INVALID_HANDLE_VALUE) { DeleteFileW(path); return; }
        const int descriptor = _open_osfhandle((intptr_t)handle, _O_RDWR | _O_BINARY);
        if (descriptor < 0) { CloseHandle(handle); return; }
        file = _fdopen(descriptor, "w+b");
        if (!file) { _close(descriptor); return; }
        // A CREATE_NO_WINDOW process without inherited streams starts with
        // CRT descriptor -2. Never pass that sentinel to _dup/_dup2.
        FILE* reopened = nullptr;
        if (_fileno(stdout) < 0) freopen_s(&reopened, "NUL", "w", stdout);
        if (_fileno(stderr) < 0) freopen_s(&reopened, "NUL", "w", stderr);
        fflush(stdout); fflush(stderr);
        if (capture_stdout && _fileno(stdout) >= 0) output = _dup(_fileno(stdout));
        if (_fileno(stderr) >= 0) error = _dup(_fileno(stderr));
        if (output >= 0) _dup2(_fileno(file), _fileno(stdout));
        if (error >= 0) _dup2(_fileno(file), _fileno(stderr));
    }
    ~Win32EditorDiagnostics()
    {
        fflush(stdout); fflush(stderr);
        if (output >= 0) { _dup2(output, _fileno(stdout)); _close(output); }
        if (error >= 0) { _dup2(error, _fileno(stderr)); _close(error); }
        if (file) fclose(file);
    }
    std::string contents()
    {
        if (!file) return {};
        fflush(stdout); fflush(stderr); fflush(file);
        _fseeki64(file, 0, SEEK_END); const auto size = _ftelli64(file);
        if (size <= 0) return {};
        const size_t count = (size_t)std::min<__int64>(size, 64 * 1024);
        _fseeki64(file, size - count, SEEK_SET);
        std::string result(count, '\0'); result.resize(fread(result.data(), 1, count, file)); return result;
    }
};

int main(int, char**)
{
    win32_enable_dpi_awareness();
    HWND owner = nullptr;
    try
    {
        int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) throw std::runtime_error("Unable to read the editor command line.");
        struct argument_guard { LPWSTR* values; ~argument_guard() { LocalFree(values); } } arguments{argv};
        if (argc > 1 && wcscmp(argv[1], L"--text") == 0)
        {
            if (argc != 4) throw std::runtime_error("Open the configuration from the Machine menu.");
            Win32EditorUI ui(nullptr, argv[3]);
            ui.edit_text(argv[3], reinterpret_cast<HANDLE>((UINT_PTR)wcstoull(argv[2], nullptr, 10)));
            return 0;
        }
        bool machine = true;
        std::vector<std::string> values{narrow(argv[0])};
        for (int i = 1; i < argc; ++i)
        {
            if (wcscmp(argv[i], L"--machine") == 0) machine = true;
            else if (wcscmp(argv[i], L"--menus") == 0) machine = false;
            else if (wcscmp(argv[i], L"--owner") == 0)
            {
                if (++i == argc) throw std::runtime_error("--owner requires a decimal window handle.");
                wchar_t* end = nullptr; errno = 0; const unsigned long long value = wcstoull(argv[i], &end, 10);
                if (errno || end == argv[i] || *end || value > (std::numeric_limits<UINT_PTR>::max)())
                    throw std::runtime_error("Invalid --owner window handle.");
                owner = reinterpret_cast<HWND>((UINT_PTR)value);
                if (!IsWindow(owner)) throw std::runtime_error("The management window is no longer available.");
            }
            else if (wcscmp(argv[i], L"--help") == 0 || wcscmp(argv[i], L"-h") == 0)
            {
                MessageBoxW(owner,
                    L"es40-cfg-win32.exe [--machine | --menus] [INPUT] [OUTPUT] [--owner DECIMAL_HWND]\n\n"
                    L"The hardware tree is the default (--machine). Use --menus for the classic editor.\n\n"
                    L"Select a device to edit it, or Host for window and input settings. Add and Remove change the draft. "
                    L"F2 in the tree saves all changes. Esc in the tree cancels them.\n\n"
                    L"With no paths, open es40.cfg or start a new configuration. Omit OUTPUT to edit INPUT in place.",
                    L"ES40 native settings", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            else values.push_back(narrow(argv[i]));
        }
        if (values.size() > 3) throw std::runtime_error("Usage: es40-cfg-win32.exe [--machine | --menus] [INPUT] [OUTPUT] [--owner DECIMAL_HWND]");
        std::vector<char*> backend_arguments;
        for (auto& value : values) backend_arguments.push_back(value.data());
        backend_arguments.push_back(nullptr);
        int result; std::string diagnostics;
        {
            Win32EditorDiagnostics capture(values.size() != 3 || values[2] != "-");
            Win32EditorUI ui(owner, values.size() > 1 ? wide(values[1]) : L"es40.cfg");
            ui.choose_device = [&ui](auto& devices) { ui.add_device(devices); };
            if (machine) ui.machine = [&ui](auto& draft, auto entries, auto& fields)
            {
                return ui.edit_machine(draft, entries, fields);
            };
            result = run_config_editor((int)values.size(), backend_arguments.data(), ui);
            if (result) diagnostics = capture.contents();
        }
        if (result)
        {
            if (diagnostics.empty()) diagnostics = "The configuration editor could not open or save this machine. Check the input/output paths and configuration syntax.";
            MessageBoxW(owner, control_text(diagnostics.c_str()).c_str(), L"ES40 settings error", MB_OK | MB_ICONERROR);
        }
        return result;
    }
    catch (const EditorClosed&) { return 0; }
    catch (const std::exception& error)
    { MessageBoxW(owner, wide(error.what()).c_str(), L"ES40 settings error", MB_OK | MB_ICONERROR); return 1; }
}
#endif
