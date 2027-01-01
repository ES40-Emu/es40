/* ES40 native machine manager.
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
#include "config_win32.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include "win32_session.h"
#include "win32_dpi.h"
#include "win32_library.h"
#include "base/Exception.h"
#include "es40_debug.h"
#include "SnapshotFile.h"
#include "datatypes.h"
#include "config/Configurator.h"
#include "config/Win32HardwareTree.h"
#include "config/Win32EditorText.h"
#include "graphics/GloriaSynergy.h"
#include "graphics/PowerStorm3xx.h"
#include "graphics/Radeon7500.h"
#include "system/FlashImage.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

using namespace std;

#define ES40_MANAGER_NAME L"ES40 Alpha Virtualization Platform"
// Keep the window class and library path compatible with earlier releases.
static constexpr wchar_t manager_class[] = L"ES40.Workstation";
enum win32_manager_control
{
    manager_add = 100, manager_start, manager_stop, manager_remove, manager_library,
    manager_settings, manager_new, manager_copy, manager_restart, manager_force_stop,
    manager_media, manager_capture, manager_release, manager_ctrl_alt_delete,
    manager_fullscreen, manager_reset_size, manager_displays, manager_exit,
    manager_folder = 119, manager_open_log, manager_about, manager_hardware,
    manager_copy_screen, manager_save_screen, manager_thumbnail, manager_resume, manager_discard, manager_suspend,
    manager_halt, manager_reset, manager_edit_text, manager_machine_tabs, manager_close_tab,
    manager_filter, manager_show_library, manager_rename, manager_notes,
    manager_fit, manager_fill, manager_actual, manager_capture_on_click, manager_use_settings,
    manager_detach, manager_return, manager_autofit,
    manager_machine_fit, manager_all_fit, manager_all_fill, manager_all_actual,
    manager_machine_capture, manager_all_capture, manager_no_capture, manager_home,
    manager_off, manager_error,
    manager_show_console, manager_show_details, manager_show_log,
    manager_disk, manager_disk_active, manager_cd, manager_cd_active,
    manager_floppy, manager_floppy_active, manager_network, manager_network_active, manager_pointer,
    manager_devices, manager_show_tree, manager_system, manager_memory, manager_cpu, manager_serial, manager_sound
};

struct manager_view_choice
{
    int id;
    const wchar_t* caption;
    const wchar_t* setting;
    LONG value;
};

static constexpr manager_view_choice picture_choices[] = {
    {manager_machine_fit, L"Use machine &picture setting", nullptr, win32_view_overrides::machine},
    {manager_all_fit, L"F&it guest to window", L"aspect", win32_view_overrides::aspect},
    {manager_all_fill, L"Fi&ll window", L"fill", win32_view_overrides::fill},
    {manager_all_actual, L"&Actual pixels", L"actual", win32_view_overrides::actual}
};
static constexpr manager_view_choice capture_choices[] = {
    {manager_machine_capture, L"Use machine &capture setting", nullptr, win32_view_overrides::machine},
    {manager_all_capture, L"Capture input on clic&k", L"1", win32_view_overrides::capture_on},
    {manager_no_capture, L"Require &manual capture", L"0", win32_view_overrides::capture_off}
};

enum manager_menu { file_menu, machine_menu, view_menu, help_menu };
struct manager_command
{
    manager_menu menu;
    int id;
    const wchar_t* caption;
    const wchar_t* button = nullptr;
    win32_manager_action action = {};
    WORD key = 0;
    BYTE modifiers = FCONTROL;

    wstring label() const
    {
        wstring text = caption ? caption : L"";
        if (!key) return text;
        text += modifiers & FCONTROL ? L"\tCtrl+" : L"\t";
        if (key >= VK_F1 && key <= VK_F24) text += L"F" + to_wstring(key - VK_F1 + 1);
        else text += (wchar_t)key;
        return text;
    }
};

static constexpr manager_command manager_commands[] = {
    {file_menu, manager_new, L"&New machine...", L"&New...", {}, L'N'},
    {file_menu, manager_add, L"&Add configuration...", L"&Add...", {}, L'O'},
    {file_menu, manager_copy, L"&Copy configuration..."},
    {file_menu, manager_close_tab, L"Close &tab", nullptr, {}, L'W'},
    {file_menu, manager_remove, L"&Remove from library"},
    {file_menu, 0, nullptr},
    {file_menu, manager_folder, L"Open machine &folder"},
    {file_menu, manager_open_log, L"Open session &log"},
    {file_menu, 0, nullptr},
    {file_menu, manager_exit, L"E&xit"},

    {machine_menu, manager_start, L"&Start"},
    {machine_menu, manager_resume, L"Res&ume"},
    {machine_menu, manager_suspend, L"Sus&pend"},
    {machine_menu, manager_stop, L"S&top"},
    {machine_menu, manager_reset, L"Reset &guest...", nullptr, win32_manager_reset_guest},
    {machine_menu, manager_halt, L"Request &halt..."},
    {machine_menu, manager_restart, L"&Restart", L"Restart"},
    {machine_menu, manager_force_stop, L"&Force Stop..."},
    {machine_menu, manager_discard, L"Discard saved session..."},
    {machine_menu, 0, nullptr},
    {machine_menu, manager_rename, L"Re&name", nullptr, {}, VK_F2, 0},
    {machine_menu, manager_settings, L"Machine s&ettings...", L"S&ettings..."},
    {machine_menu, manager_edit_text, L"Edit configuration as te&xt..."},
    {machine_menu, manager_media, L"Removable &media...", L"Media...", win32_manager_media},
    {machine_menu, 0, nullptr},
    {machine_menu, manager_capture, L"Capture &input", nullptr, win32_manager_capture},
    {machine_menu, manager_release, L"Re&lease input", nullptr, win32_manager_release},
    {machine_menu, manager_ctrl_alt_delete, L"Send Ctrl+Alt+&Delete", nullptr, win32_manager_ctrl_alt_delete},

    {view_menu, manager_show_library, L"&Machine list"},
    {view_menu, manager_show_console, L"Consol&e", nullptr, {}, L'1'},
    {view_menu, manager_show_details, L"Machine &details", nullptr, {}, L'2'},
    {view_menu, manager_show_log, L"Session lo&g", nullptr, {}, L'3'},
    {view_menu, manager_show_tree, L"Hardware &tree"},
    {view_menu, 0, nullptr},
    {view_menu, manager_detach, L"&Open in own window", nullptr, win32_manager_detach},
    {view_menu, manager_return, L"&Return to manager", nullptr, win32_manager_return},
    {view_menu, manager_fullscreen, L"&Full screen", L"Full screen", win32_manager_fullscreen},
    {view_menu, manager_reset_size, L"Match &window to picture", L"Match window", win32_manager_reset_size},
    {view_menu, manager_autofit, L"Alwa&ys match window"},
    {view_menu, manager_displays, L"Show &additional displays", nullptr, win32_manager_show_displays},
    {view_menu, 0, nullptr},
    {view_menu, manager_fit, L"F&it guest to window", nullptr, win32_manager_fit},
    {view_menu, manager_fill, L"Fi&ll window", nullptr, win32_manager_fill},
    {view_menu, manager_actual, L"Actual &pixels", nullptr, win32_manager_actual},
    {view_menu, 0, nullptr},
    {view_menu, manager_capture_on_click, L"Capture input on clic&k", nullptr, win32_manager_capture_on_click},
    {view_menu, manager_use_settings, L"&Use machine settings", nullptr, win32_manager_use_settings},
    {view_menu, 0, nullptr},
    {view_menu, manager_copy_screen, L"&Copy guest screen"},
    {view_menu, manager_save_screen, L"&Save guest screen as PNG..."},
    {help_menu, manager_about, L"&About " ES40_MANAGER_NAME}
};

static const manager_command* manager_find_command(int id)
{
    for (const auto& command : manager_commands)
        if (id && command.id == id) return &command;
    return nullptr;
}

static constexpr initializer_list<int> manager_tools = {
    manager_new, manager_add, 0,
    manager_start, manager_resume, manager_suspend, manager_stop, manager_restart, 0,
    manager_ctrl_alt_delete, manager_capture, manager_media, manager_settings, 0,
    manager_show_library, manager_show_console, manager_show_details, manager_show_log, 0,
    manager_reset_size, manager_fullscreen
};

static constexpr initializer_list<int> manager_tab_icons = {
    manager_home, manager_off, manager_start, manager_suspend, manager_error
};

static constexpr initializer_list<int> manager_device_icons = {
    manager_system, manager_memory, manager_cpu, manager_disk, manager_cd, manager_floppy,
    manager_network, manager_show_console, manager_sound, manager_serial, manager_settings
};

// Idle and active pairs follow the device order in win32_manager_activity.
static constexpr initializer_list<int> manager_status_icons = {
    manager_disk, manager_disk_active, manager_cd, manager_cd_active,
    manager_floppy, manager_floppy_active, manager_network, manager_network_active,
    manager_pointer, manager_capture
};
static_assert(manager_status_icons.size() == 2 * (win32_manager_activity::count + 1));

/** Draw a monochrome icon mask on a 20-unit grid. **/
static void manager_draw_tool(HDC dc, int id)
{
    const auto box = [&](int left, int top, int right, int bottom, bool clear = false)
    {
        RECT bounds = {left, top, right, bottom};
        FillRect(dc, &bounds, (HBRUSH)GetStockObject(clear ? BLACK_BRUSH : WHITE_BRUSH));
    };
    const auto shape = [&](initializer_list<POINT> points)
    {
        Polygon(dc, points.begin(), (int)points.size());
    };
    switch (id)
    {
    case manager_home:
        shape({{1, 10}, {10, 2}, {19, 10}, {16, 10}, {16, 18}, {4, 18}, {4, 10}});
        box(9, 13, 11, 18, true);
        break;
    case manager_off:
        box(4, 4, 16, 16); box(5, 5, 15, 15, true);
        break;
    case manager_error:
        box(9, 3, 11, 12); box(9, 15, 11, 18);
        break;
    case manager_new:
        box(2, 9, 18, 11); box(9, 2, 11, 18);
        break;
    case manager_add:
        box(1, 4, 9, 8); box(1, 6, 19, 17); box(3, 8, 17, 15, true);
        break;
    case manager_start:
        shape({{5, 3}, {16, 10}, {5, 17}});
        break;
    case manager_resume:
        box(3, 4, 5, 16); shape({{8, 4}, {17, 10}, {8, 16}});
        break;
    case manager_suspend:
        box(5, 4, 9, 16); box(11, 4, 15, 16);
        break;
    case manager_stop:
        box(4, 4, 16, 16);
        break;
    case manager_restart:
        Ellipse(dc, 2, 3, 18, 19);
        SelectObject(dc, GetStockObject(BLACK_BRUSH));
        Ellipse(dc, 4, 5, 16, 17);
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        box(10, 0, 20, 10, true);
        shape({{10, 0}, {16, 4}, {10, 8}});
        break;
    case manager_ctrl_alt_delete:
        box(1, 5, 19, 16); box(2, 6, 18, 15, true);
        for (int x = 4; x < 17; x += 5) box(x, 8, x + 2, 10);
        box(6, 12, 14, 13);
        break;
    case manager_disk:
    case manager_disk_active:
        box(2, 5, 18, 15);
        if (id == manager_disk) box(3, 6, 17, 14, true);
        box(13, 10, 16, 13, id == manager_disk_active);
        break;
    case manager_cd:
    case manager_cd_active:
        Ellipse(dc, 2, 2, 18, 18);
        SelectObject(dc, GetStockObject(BLACK_BRUSH));
        if (id == manager_cd) Ellipse(dc, 3, 3, 17, 17);
        else Ellipse(dc, 8, 8, 12, 12);
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        if (id == manager_cd) Ellipse(dc, 8, 8, 12, 12);
        break;
    case manager_floppy:
    case manager_floppy_active:
        box(2, 2, 18, 18);
        if (id == manager_floppy) box(3, 3, 17, 17, true);
        box(6, 3, 14, 8, id == manager_floppy_active);
        box(6, 13, 14, 15, id == manager_floppy_active);
        break;
    case manager_network:
    case manager_network_active:
        box(9, 7, 11, 10); box(4, 9, 16, 10); box(4, 10, 5, 12); box(15, 10, 16, 12);
        box(6, 2, 14, 7); box(1, 12, 8, 18); box(12, 12, 19, 18);
        if (id == manager_network)
        {
            box(7, 3, 13, 6, true); box(2, 13, 7, 17, true); box(13, 13, 18, 17, true);
        }
        break;
    case manager_system:
        box(5, 1, 15, 19); box(6, 2, 14, 18, true);
        box(8, 5, 12, 6); box(8, 8, 12, 9); box(9, 14, 11, 16);
        break;
    case manager_memory:
        box(1, 5, 19, 14); box(2, 6, 18, 13, true);
        for (int x = 4; x <= 16; x += 4) { box(x, 8, x + 1, 11); box(x, 14, x + 1, 16); }
        break;
    case manager_cpu:
        for (int i = 6; i <= 14; i += 4) { box(i, 1, i + 1, 19); box(1, i, 19, i + 1); }
        box(4, 4, 16, 16); box(5, 5, 15, 15, true); box(8, 8, 12, 12);
        break;
    case manager_serial:
        box(1, 5, 19, 15); box(2, 6, 18, 14, true);
        for (int x = 4; x <= 16; x += 4) box(x, 9, x + 1, 11);
        break;
    case manager_sound:
        shape({{2, 7}, {6, 7}, {11, 2}, {11, 18}, {6, 13}, {2, 13}});
        box(14, 7, 15, 13); box(17, 5, 18, 15);
        break;
    case manager_pointer:
    case manager_capture:
        shape({{4, 1}, {16, 12}, {11, 12}, {14, 18}, {11, 19}, {8, 13}, {4, 17}});
        if (id == manager_pointer)
        {
            SelectObject(dc, GetStockObject(BLACK_BRUSH));
            shape({{5, 4}, {13, 11}, {8, 11}, {5, 14}});
            SelectObject(dc, GetStockObject(WHITE_BRUSH));
        }
        break;
    case manager_media:
        shape({{10, 3}, {18, 12}, {2, 12}}); box(2, 14, 18, 16);
        break;
    case manager_settings:
        for (int y = 5; y <= 15; y += 5) box(2, y, 18, y + 1);
        box(5, 3, 8, 8); box(12, 8, 15, 13); box(7, 13, 10, 18);
        break;
    case manager_show_library:
        box(1, 4, 19, 16); box(7, 5, 18, 15, true);
        break;
    case manager_show_console:
        box(1, 3, 19, 15); box(3, 5, 17, 13, true);
        box(8, 15, 12, 17); box(5, 17, 15, 18);
        break;
    case manager_show_details:
        for (int y = 4; y <= 14; y += 5)
        {
            box(2, y, 5, y + 3);
            box(7, y, 18, y + 2);
        }
        break;
    case manager_show_log:
        box(1, 3, 19, 17); box(2, 4, 18, 16, true);
        shape({{4, 6}, {6, 6}, {10, 10}, {6, 14}, {4, 14}, {8, 10}});
        box(10, 12, 16, 14);
        break;
    case manager_reset_size:
        box(1, 4, 19, 16); box(2, 5, 18, 15, true); box(6, 8, 14, 12);
        break;
    case manager_fullscreen:
        box(2, 2, 18, 18); box(4, 4, 16, 16, true);
        box(8, 2, 12, 18, true); box(2, 8, 18, 12, true);
        break;
    }
}

/** Downsample the masks into premultiplied images. **/
static HIMAGELIST manager_images(initializer_list<int> ids, int size, COLORREF color, unsigned opacity = 255)
{
    constexpr int scale = 4;
    const int width = size * scale;
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    const auto bitmap = [&](int side, void** pixels)
    {
        info.bmiHeader.biWidth = side;
        info.bmiHeader.biHeight = -side;
        return CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, pixels, nullptr, 0);
    };
    void *samples = nullptr, *pixels = nullptr;
    HBITMAP mask = bitmap(width, &samples), image = bitmap(size, &pixels);
    HDC dc = CreateCompatibleDC(nullptr);
    HIMAGELIST icons = nullptr;
    if (dc && mask && image && SelectObject(dc, mask))
    {
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 20, 20, nullptr);
        SetViewportExtEx(dc, width, width, nullptr);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        icons = ImageList_Create(size, size, ILC_COLOR32, (int)ids.size(), 0);
        for (int id : ids)
        {
            if (!icons || !id) continue;
            PatBlt(dc, 0, 0, 20, 20, BLACKNESS);
            manager_draw_tool(dc, id);
            GdiFlush();
            for (int y = 0; y < size; ++y)
            {
                for (int x = 0; x < size; ++x)
                {
                    const auto* block = (const DWORD*)samples + (y * width + x) * scale;
                    unsigned coverage = 0;
                    for (int i = 0; i < scale; ++i)
                        for (int j = 0; j < scale; ++j)
                            coverage += block[i * width + j] != 0;
                    const DWORD a = coverage * opacity / (scale * scale);
                    ((DWORD*)pixels)[y * size + x] = (a << 24) | (GetRValue(color) * a / 255 << 16) |
                        (GetGValue(color) * a / 255 << 8) | (GetBValue(color) * a / 255);
                }
            }
            if (ImageList_Add(icons, image, nullptr) < 0)
            {
                ImageList_Destroy(icons);
                icons = nullptr;
                break;
            }
        }
    }
    if (dc) DeleteDC(dc);
    if (mask) DeleteObject(mask);
    if (image) DeleteObject(image);
    return icons;
}

static constexpr wchar_t manager_config_filter[] = L"ES40 configuration (*.cfg)\0*.cfg\0All files\0*.*\0";
static constexpr wchar_t manager_rom_filter[] = L"Firmware images (*.exe;*.rom;*.bin)\0*.exe;*.rom;*.bin\0All files\0*.*\0";
static constexpr wchar_t manager_flash_filter[] = L"ES40 flash images (*.rom;*.bin)\0*.rom;*.bin\0All files\0*.*\0";

static filesystem::path manager_store_directory()
{
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &raw)))
        throw runtime_error("Unable to locate the local application data folder.");
    unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(raw, CoTaskMemFree);
    return filesystem::path(folder.get()) / L"ES40" / L"Workstation";
}

static filesystem::path manager_choose_file(HWND owner, const wchar_t* title, const wchar_t* filter,
    bool save = false, const wchar_t* initial = L"AlphaServer.cfg", const wchar_t* extension = L"cfg")
{
    vector<wchar_t> path(32768, 0);
    if (save) wcscpy_s(path.data(), path.size(), initial);
    OPENFILENAMEW dialog = { sizeof(dialog) };
    dialog.hwndOwner = owner; dialog.lpstrTitle = title; dialog.lpstrFilter = filter;
    dialog.lpstrFile = path.data(); dialog.nMaxFile = (DWORD)path.size();
    dialog.lpstrDefExt = save ? extension : nullptr;
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
        (save ? OFN_NOTESTFILECREATE : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
        return filesystem::absolute(path.data()).lexically_normal();
    const DWORD error = CommDlgExtendedError();
    if (error) throw runtime_error("Unable to open the file chooser (code " + to_string(error) + ").");
    return {};
}

static int manager_choice(HWND owner, const wchar_t* title, const wchar_t* instruction,
    const wchar_t* first, const wchar_t* second, const wchar_t* fallback, int default_button = IDYES)
{
    const TASKDIALOG_BUTTON buttons[] = { { IDYES, first }, { IDNO, second } };
    TASKDIALOGCONFIG dialog = { sizeof(dialog) };
    dialog.hwndParent = owner;
    dialog.pszWindowTitle = title;
    dialog.pszMainInstruction = instruction;
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.cButtons = _countof(buttons);
    dialog.pButtons = buttons;
    dialog.nDefaultButton = default_button;

    // Builds without a Common Controls 6 manifest may lack task dialogs.
    const auto show = reinterpret_cast<decltype(&TaskDialogIndirect)>(
        GetProcAddress(GetModuleHandleW(L"comctl32.dll"), "TaskDialogIndirect"));
    int choice = IDCANCEL;
    if (!show || FAILED(show(&dialog, &choice, nullptr, nullptr)))
        choice = MessageBoxW(owner, fallback, title, MB_YESNOCANCEL | MB_ICONQUESTION |
            (default_button == IDCANCEL ? MB_DEFBUTTON3 : MB_DEFBUTTON1));
    return choice;
}

static wstring manager_machine_name(const filesystem::path& configuration)
{
    if (!_wcsicmp(configuration.extension().c_str(), L".cfg"))
        return configuration.stem().wstring();
    return configuration.filename().wstring();
}

struct manager_companion
{
    wstring name;
    string_view bytes; // Empty for files created on first start.
};

struct manager_machine_files
{
    manager_machine_files(const filesystem::path& configuration, classid board)
    {
        const auto base = manager_machine_name(configuration);
        disk = base + L".img";
        toy = base + L"-toy.rom";
        if (board == c_clipper)
        {
            flash = base + L"-flash.rom";
            dpr = base + L"-dpr.rom";
        }
        else if (board == c_jensen) flash = base + L"-feprom1.nvram";
        else if (board == c_ruby) eeprom = base + L"-eeprom.nvram";
    }

    wstring disk, flash, dpr, toy, eeprom;

    vector<manager_companion> companions(bool with_disk, string_view image = {}) const
    {
        vector<manager_companion> files = {{toy, {}}};
        if (!flash.empty()) files.push_back({flash, image});
        if (!dpr.empty()) files.push_back({dpr, {}});
        if (!eeprom.empty()) files.push_back({eeprom, {}});
        if (with_disk) files.push_back({disk, {}});
        return files;
    }
};

struct manager_machine_settings
{
    classid board;
    int memory_bits, processors = 1, disk_gib = 2, serial_port = 0;
    unsigned tc_slot = 0;
    wstring boot_rom, feprom, flash0, flash2, grom, rom_layout;
    bool ev6v = false;
    bool cdrom = true;
};

static wstring manager_memory_size(int bits)
{
    return bits < 30 ? to_wstring(1 << (bits - 20)) + L" MiB" : to_wstring(1 << (bits - 30)) + L" GiB";
}

/** Render the selected board with machine-local writable files. **/
static wstring manager_machine_configuration(const manager_machine_files& files,
    const wchar_t* device, const wstring& video_rom, const manager_machine_settings& settings)
{
    const auto quote = [](const wstring& value)
    {
        wstring result = L"\"";
        for (wchar_t c : value) { if (c == L'"') result += L'"'; result += c; }
        return result + L'"';
    };
    const bool jensen = settings.board == c_jensen;
    const bool ruby = settings.board == c_ruby;
    wstring header = L"// Created by " ES40_MANAGER_NAME L". Paths resolve relative to this file.\r\n";
    header += ruby ? L"gui = win32 {}\r\n" : L"gui = win32 { video.linear = true; }\r\n";
    const wstring memory = L"  memory.bits = " + to_wstring(settings.memory_bits) + L";\r\n";
    const wstring toy = L"  rom.toy = " + quote(files.toy) + L";\r\n";
    const bool sandpiper = settings.board == c_sandpiper;
    const bool flamingo = settings.board == c_flamingo;
    const bool dec3000 = sandpiper || flamingo || settings.board == c_pelican;
    const wstring disk = settings.disk_gib ?
        wstring(dec3000 ? L"    disk0.3" : L"    disk0.0") + L" = file { file = " + quote(files.disk) +
            L"; autocreate_size = " + to_wstring(settings.disk_gib) + L"G; }\r\n" : L"";
    if (ruby)
    {
        const auto limits = config_board_limits(c_ruby);
        if (settings.processors < 1 || settings.processors > limits.max_cpus ||
            settings.memory_bits < limits.min_bits || settings.memory_bits > limits.max_bits)
            throw runtime_error("Invalid Ruby processor count or memory size.");
        const wstring cpu = settings.ev6v ? L" = ev6v {}\r\n" :
            L" = ev4 { speed = " + to_wstring(limits.default_mhz) + L"M; }\r\n";
        wstring cpus;
        for (int i = 0; i < settings.processors; ++i)
            cpus += L"  cpu" + to_wstring(i) + cpu;
        return header + L"sys0 = ruby\r\n{\r\n" + memory +
            L"  rom.srom = " + quote(settings.boot_rom) + L";\r\n"
            L"  rom.grom = " + quote(settings.grom) + L";\r\n"
            L"  rom.eeprom.nvram = " + quote(files.eeprom) + L";\r\n" + toy + cpus +
            L"  onboard.scc0.a = serial { port = " + to_wstring(settings.serial_port) +
            L"; listen_address = \"127.0.0.1\"; }\r\n"
            L"  xmi0.4 = kdm70\r\n  {\r\n" + disk + L"  }\r\n}\r\n";
    }
    const wstring cdrom = settings.cdrom ?
        wstring(settings.board == c_clipper ? L"    disk1.0" : L"    disk0.4") + L" = file { cdrom = true; }\r\n" : L"";
    if (dec3000)
    {
        const auto limits = config_board_limits(settings.board);
        const wstring boot = settings.boot_rom.empty() ? L"  boot.direct_srm = true;\r\n" :
            L"  rom.srom = " + quote(settings.boot_rom) + L";\r\n";
        wstring console;
        if (flamingo) console = settings.serial_port ? L"  switch.s3 = left;\r\n" : L"  switch.s3 = right;\r\n";
        else if (sandpiper) console = settings.serial_port ? L"  switch.s3 = down;\r\n" : L"  switch.s3 = up;\r\n";
        else console = settings.serial_port ? L"  jumper.w2 = serial;\r\n" : L"  jumper.w2 = graphics;\r\n";
        if (settings.serial_port)
            console += wstring(settings.board == c_pelican ? L"  onboard.scc0.b" : L"  onboard.scc1.b") +
                L" = serial { port = " + to_wstring(settings.serial_port) + L"; listen_address = \"127.0.0.1\"; }\r\n";
        else if (device && *device)
        {
            if (!config_slot(settings.board, "tc", 0, settings.tc_slot)) throw runtime_error("Invalid HX slot.");
            if (limits.cxturbo) console += L"  graphics.multihead = true;\r\n";
            console += L"  tc" + to_wstring(settings.tc_slot) + L" = hx { rom = " + quote(video_rom) + L"; }\r\n";
        }
        const auto board = flamingo ? L"flamingo" : sandpiper ? L"sandpiper" : L"pelican";
        return header + L"sys0 = " + board + L"\r\n{\r\n" + memory + boot +
            L"  rom.flash0 = " + quote(settings.flash0) + L";\r\n"
            L"  rom.flash2 = " + quote(settings.flash2) + L";\r\n" + toy +
            L"  cpu0 = ev4 { speed = " + to_wstring(limits.default_mhz) + L"M; }\r\n" + console +
            L"  scsi0 = tcds\r\n  {\r\n" + disk + cdrom + L"  }\r\n}\r\n";
    }

    const auto eisa = [](unsigned number)
    {
        if (!config_slot(c_jensen, "eisa", 0, number)) throw runtime_error("Invalid Jensen EISA slot.");
        return L"  isa0." + to_wstring(number);
    };
    wstring card_options;
    if (jensen && device && wstring_view(device) == L"cirrus")
        card_options = L" model = \"GD5428\";";
    else if (!jensen && !settings.rom_layout.empty())
        card_options = L" rom_layout = " + quote(settings.rom_layout) + L";";
    const wstring console = settings.serial_port ?
        L"  serial0 = serial { port = " + to_wstring(settings.serial_port) +
            L"; listen_address = \"127.0.0.1\"; " + (jensen ? L"}\r\n" : L"wait_for_connection = true; }\r\n") :
        (jensen ? eisa(1) : L"  pci0.2") + L" = " + device + L" { rom = " + quote(video_rom) + L";" + card_options + L" }\r\n";
    if (jensen)
    {
        return header + L"sys0 = jensen\r\n{\r\n" + memory +
            L"  rom.srom = " + quote(settings.boot_rom) + L";\r\n"
            L"  rom.flash1 = " + quote(settings.feprom) + L";\r\n"
            L"  rom.flash1.nvram = " + quote(files.flash) + L";\r\n" + toy +
            L"  cpu0 = ev4 { speed = 150M; }\r\n" + console +
            eisa(2) + L" = aha1742\r\n  {\r\n" + disk + cdrom + L"  }\r\n}\r\n";
    }

    const wstring srm = settings.boot_rom.empty() ? L"" : L"  rom.srm = " + quote(settings.boot_rom) + L";\r\n";
    wstring cpus;
    for (int i = 0; i < settings.processors; ++i)
        cpus += L"  cpu" + to_wstring(i) + L" = ev68cb { speed = 500M; }\r\n";
    return header + L"sys0 = clipper\r\n{\r\n" + memory + srm +
        L"  rom.flash = " + quote(files.flash) + L";\r\n"
        L"  rom.dpr = " + quote(files.dpr) + L";\r\n" + toy + cpus +
        L"  pci0.7 = ali { vga_console = " + (settings.serial_port ? L"false" : L"true") + L"; }\r\n"
        L"  pci0.19 = ali_usb {}\r\n"
        L"  pci0.17 = ali_pmu {}\r\n" + console +
        L"  pci0.15 = ali_ide\r\n  {\r\n" + disk + cdrom + L"  }\r\n}\r\n";
}

static string manager_config_bytes(const wstring& text)
{
    if (text.empty()) return {};
    if (text.size() > INT_MAX) throw runtime_error("The configuration is too large.");
    const bool unicode = GetACP() == CP_UTF8;
    const DWORD flags = unicode ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL substituted = FALSE;
    BOOL* fallback = unicode ? nullptr : &substituted;
    const int count = WideCharToMultiByte(CP_ACP, flags, text.data(), (int)text.size(), nullptr, 0, nullptr, fallback);
    string bytes(count, '\0');
    if (!count || !WideCharToMultiByte(CP_ACP, flags, text.data(), (int)text.size(),
        bytes.data(), count, nullptr, fallback) || substituted)
        throw runtime_error("Choose paths representable in the active Windows code page.");
    return bytes;
}

static void manager_require_new_paths(const filesystem::path& configuration, const vector<manager_companion>& companions);
static void manager_check_library_paths(const filesystem::path& configuration,
    const vector<manager_companion>& companions, const vector<filesystem::path>& library);

struct manager_new_machine_dialog
{
    enum { card = 200, rom, browse, model_label, config, config_browse, source, firmware, firmware_browse, processors_label,
        processors, memory, disk, port, model, feprom, feprom_browse, source_label, firmware_label, feprom_label, description,
        srom, srom_browse, srom_label, card_label, rom_label, config_label,
        slot, eprom, eprom_browse, eprom_label, port_label, slot_label, cdrom };
    static constexpr UINT refit = WM_APP;
    static constexpr int disks[] = { 0, 1, 2, 4, 8, 16, 32 };

    struct adapter
    {
        const wchar_t* device;
        const wchar_t* name;
        const wchar_t* prompt;
        const wchar_t* help;
        streamoff max_rom;
        wstring path;
    };

    struct profile
    {
        const wchar_t* name;
        const wchar_t* filename;
        const wchar_t* description;
        manager_machine_settings settings;
        vector<adapter> cards;
        int selected = 0;
        wstring firmware_path, second_path, eprom_path;
        bool cold = false;
    };
    profile models[6] = {
        { L"AlphaServer ES40 (Clipper)", L"AlphaServer.cfg",
            L"PCI server with up to four processors.",
            {c_clipper, 29}, {
            { L"s3", L"S3 Trio64", L"Choose the S3 Trio64 VGA BIOS",
                L"Use the S3 Trio64 video BIOS. If you only have VGABIOS, choose Generic PCI VGA.", 0 },
            { L"vga", L"Generic PCI VGA", L"Choose the VGABIOS image for Generic PCI VGA",
                L"Use a VGABIOS image up to 64 KiB for standard VGA modes.", 65536 },
            { L"gloria", L"ELSA GLoria Synergy", L"Choose the GLoria Synergy PCI option ROM",
                L"Use a 32 or 64 KiB GLoria Synergy PCI ROM. A 32 KiB image is mirrored.", 0 },
            { L"radeon", L"ATI Radeon 7500", L"Choose the Radeon 7500 PCI option ROM",
                L"Use a Radeon 7500 PCI option ROM between 2 KiB and 1 MiB.", 0 },
            { L"powerstorm", L"Digital PowerStorm 300/350", L"Choose the PowerStorm option ROM",
                L"Use a PowerStorm option ROM. The default is 300. Choose 350 in Settings.", 0 },
            { L"cirrus", L"Cirrus Logic GD5430 (PCI)", L"Choose the Cirrus Logic GD5430 video BIOS",
                L"Use the Cirrus Logic GD5430 PCI video BIOS.", 0 },
            { nullptr, L"None (serial console)", nullptr,
                L"After Start, connect a Telnet client to 127.0.0.1 on this port to continue booting.", 0 }
        } },
        { L"DECpc AXP 150 (Jensen)", L"Jensen.cfg",
            L"EISA desktop with an AHA-1742A SCSI controller at isa0.2.",
            {c_jensen, config_board_limits(c_jensen).default_bits}, {
            { L"number9_gxe", L"Number Nine GXE", L"Choose the Number Nine GXE option ROM",
                L"Use the Number Nine GXE option ROM for the card at isa0.1.", 0 },
            { L"cirrus", L"Cirrus Logic GD5428 (ISA)", L"Choose the Cirrus Logic GD5428 video BIOS",
                L"Use the Cirrus Logic GD5428 ISA video BIOS for the card at isa0.1.", 0 },
            { nullptr, L"None (serial console)", nullptr,
                L"Jensen starts without waiting. Connect via Telnet to 127.0.0.1 on this port.", 0 }
        } },
        { L"DEC 3000 Model 300 (Pelican)", L"Pelican.cfg",
            L"TURBOchannel workstation with onboard CXTurbo graphics.",
            {c_pelican, config_board_limits(c_pelican).default_bits}, {
            { L"", L"CXTurbo (onboard)", nullptr,
                L"Onboard TCDS uses SCSI IDs 3 for the hard disk, 4 for the CD-ROM and 7 for the host.", 0 },
            { L"hx", L"CXTurbo + HX (W2 graphics)", L"Choose the HX (PMAGB-BA) option ROM",
                L"Add a second display in the selected TURBOchannel slot.", 0 },
            { nullptr, L"Serial (SCC0-B)", nullptr,
                L"Connect via Telnet to 127.0.0.1 on this port. Onboard CXTurbo remains available.", 0 }
        } },
        { L"DEC 3000 Model 400/400S (Sandpiper)", L"Sandpiper.cfg",
            L"TURBOchannel workstation. Graphics require an HX card.",
            {c_sandpiper, config_board_limits(c_sandpiper).default_bits}, {
            { nullptr, L"Serial (SCC1-B, S3 down)", nullptr,
                L"Sandpiper starts without waiting. Connect via Telnet to 127.0.0.1 on this port.", 0 },
            { L"hx", L"HX (PMAGB-BA, S3 up)", L"Choose the HX (PMAGB-BA) option ROM",
                L"Use the 128 KiB PMAGB-BA option ROM for the selected TURBOchannel slot.", 0 }
        } },
        { L"DEC 3000 Model 500/500S (Flamingo)", L"Flamingo.cfg",
            L"TURBOchannel workstation with onboard CXTurbo graphics.",
            {c_flamingo, config_board_limits(c_flamingo).default_bits}, {
            { L"", L"CXTurbo (onboard, S3 right)", nullptr,
                L"Onboard TCDS uses SCSI IDs 3 and 4 on bus A. Both buses reserve ID 7 for the host.", 0 },
            { nullptr, L"Serial (SCC1-B, S3 left)", nullptr,
                L"Connect via Telnet to 127.0.0.1 on this port. Onboard CXTurbo remains available.", 0 },
            { L"hx", L"CXTurbo + HX (S3 right)", L"Choose the HX (PMAGB-BA) option ROM",
                L"Add a second display using the 128 KiB PMAGB-BA option ROM.", 0 }
        } },
        { L"DEC 7000/10000 (Ruby)", L"Ruby.cfg",
            L"Server with up to six processors, a serial console and KDM70 at xmi0.4.",
            {c_ruby, config_board_limits(c_ruby).default_bits}, {
            { nullptr, L"Serial (SCC0-A)", nullptr,
                L"Ruby starts without waiting. Connect via Telnet to 127.0.0.1 on this port.\r\n"
                L"On first boot, run BUILD EEPROM at >>>, restart, then run SET CONFIGURATION.", 0 }
        } }
    };

    struct row
    {
        int id;
        HWND label, field, button;
    };
    vector<row> rows;
    profile* current = &models[0];
    vector<filesystem::path> library;
    filesystem::path configuration, video_rom;
    string flash_image;
    bool programmed = false;
    wstring flash_path;
    int focus = model;

    bool clipper() const { return current->settings.board == c_clipper; }
    bool jensen() const { return current->settings.board == c_jensen; }
    bool pelican() const { return current->settings.board == c_pelican; }
    bool sandpiper() const { return current->settings.board == c_sandpiper; }
    bool flamingo() const { return current->settings.board == c_flamingo; }
    bool ruby() const { return current->settings.board == c_ruby; }
    bool kn15() const { return sandpiper() || flamingo(); }
    bool dec3000() const { return pelican() || kn15(); }
    wstring& firmware_path() { return clipper() && programmed ? flash_path : current->firmware_path; }
    adapter& graphics() { return current->cards[current->selected]; }
    bool serial() { return !graphics().device; }
    bool hx() { return graphics().device && wstring_view(graphics().device) == L"hx"; }
    int min_bits() const
    {
        const auto limits = config_board_limits(current->settings.board);
        return clipper() ? max(25, limits.min_bits) : limits.min_bits; // Clipper loads SRM at 9 MiB.
    }
    int console_port(int requested = 0) const;

    const wchar_t* field_help(int id)
    {
        if (id == card || id == rom || id == slot || id == port) return graphics().help;
        if (id == config) return L"Full path to a new .cfg file";
        if (clipper() && (id == source || id == firmware))
            return programmed ? L"Copy the 2 MiB flash image for this machine. The original stays unchanged." :
                L"Load cl67srmrom.exe from the selected file and start with blank flash.";
        if (id == source) return L"Start from the system flash or cold boot from a CPU serial ROM.";
        return L"Full path or relative to the configuration folder";
    }

    template<class Name>
    static void choices(HWND window, int id, int count, int initial, Name name)
    {
        HWND box = GetDlgItem(window, id);
        SendMessageW(box, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < count; ++i)
        {
            const wstring label = name(i);
            if (SendMessageW(box, CB_ADDSTRING, 0, (LPARAM)label.c_str()) < 0)
                throw runtime_error("Unable to list the machine choices.");
        }
        SendMessageW(box, CB_SETCURSEL, initial, 0);
    }

    void enable_create(HWND window)
    {
        const auto filled = [&](int id) { return GetWindowTextLengthW(GetDlgItem(window, id)) > 0; };
        const bool console = serial() ? filled(port) : !graphics().prompt || filled(rom);
        const bool boot = filled(firmware) && (clipper() || filled(feprom)) &&
            (!current->cold || filled(kn15() ? eprom : srom));
        EnableWindow(GetDlgItem(window, IDOK), filled(config) && boot && console);
    }

    void display_boot(HWND window)
    {
        const bool cold = current->cold;
        if (clipper())
            SetDlgItemTextW(window, firmware_label,
                programmed ? L"Flash &image (flash.rom)" : L"SRM f&irmware (cl67srmrom.exe)");
        else if (flamingo())
        {
            SetDlgItemTextW(window, firmware_label, cold ? L"&I/O flash (FLAM_IO)" : L"&I/O flash (FLAM_IO I21F)");
            SetDlgItemTextW(window, feprom_label, cold ? L"System fl&ash (FLAM_SYS)" : L"System fl&ash (FLAM_SYS S885)");
        }
        else if (sandpiper())
        {
            SetDlgItemTextW(window, firmware_label, cold ? L"&I/O flash (SAND_IO)" : L"&I/O flash (SAND_IO I21F)");
            SetDlgItemTextW(window, feprom_label, cold ? L"System fl&ash (SAND_SYS)" : L"System fl&ash (SAND_SYS S887)");
        }
        else if (pelican())
        {
            SetDlgItemTextW(window, firmware_label, cold ? L"&I/O flash (PELI_IO)" : L"&I/O flash (PELI_IO I21F)");
            SetDlgItemTextW(window, feprom_label, cold ? L"System fl&ash (PELI_SYS)" : L"System fl&ash (PELI_SYS S889)");
        }
    }

    void display_card(HWND window)
    {
        if (graphics().prompt)
        {
            const wstring label = hx() ? L"HX (PMAGB-BA) &ROM (128 KiB)" : wstring(graphics().name) + L" &ROM";
            SetDlgItemTextW(window, rom_label, label.c_str());
        }
        SetDlgItemTextW(window, rom, graphics().path.c_str());
        if (serial() && !GetWindowTextLengthW(GetDlgItem(window, port)))
        {
            focus = port;
            SetDlgItemInt(window, port, console_port(), FALSE);
        }
    }

    void display_model(HWND window)
    {
        const auto& settings = current->settings;
        const auto limits = config_board_limits(settings.board);
        SetDlgItemTextW(window, description, current->description);
        const bool fixed = jensen() || ruby();
        EnableWindow(GetDlgItem(window, source), !fixed);
        if (fixed)
        {
            choices(window, source, 1, 0,
                [&](int) { return ruby() ? L"Serial ROM and console ROM" : L"Serial ROM and FEPROM"; });
            SetDlgItemTextW(window, firmware_label, L"CPU ser&ial ROM (SROM)");
            SetDlgItemTextW(window, feprom_label, ruby() ? L"Console &GROM (896 KiB)" : L"FEPROM1 console im&age (1 MiB)");
        }
        else if (clipper())
            choices(window, source, 2, programmed,
                [](int i) { return i ? L"Programmed flash image" : L"SRM firmware file, with blank flash"; });
        else
        {
            choices(window, source, 2, current->cold,
                [](int i) { return i ? L"Cold boot from the CPU serial ROM" : L"SRM from system flash (V7.0)"; });
            const auto* tc = config_slot(settings.board, "tc", 0, 0);
            if (!tc) throw runtime_error("No TURBOchannel slots available.");
            choices(window, slot, tc->last + 1, settings.tc_slot, [](int i) { return L"tc" + to_wstring(i); });
        }
        if (kn15())
        {
            SetDlgItemTextW(window, eprom_label, flamingo() ? L"500/500S CP&U EPROM (64 KiB)" : L"400/400S CP&U EPROM (64 KiB)");
            SetDlgItemTextW(window, eprom, current->eprom_path.c_str());
        }
        display_boot(window);
        SetDlgItemTextW(window, feprom, current->second_path.c_str());
        SetDlgItemTextW(window, firmware, firmware_path().c_str());
        const auto cpu = ruby() ? L"" : clipper() ? L" x EV68CB" : L" x EV4 (DECchip 21064)";
        choices(window, processors, limits.max_cpus, settings.processors - 1,
            [&](int i) { return to_wstring(i + 1) + cpu; });
        EnableWindow(GetDlgItem(window, processors), limits.max_cpus > 1);
        EnableWindow(GetDlgItem(window, cdrom), !ruby());
        CheckDlgButton(window, cdrom, !ruby() && settings.cdrom ? BST_CHECKED : BST_UNCHECKED);
        choices(window, memory, limits.max_bits - min_bits() + 1, settings.memory_bits - min_bits(),
            [&](int i) { return manager_memory_size(min_bits() + i); });
        choices(window, card, (int)current->cards.size(), current->selected, [&](int i) { return current->cards[i].name; });
        EnableWindow(GetDlgItem(window, card), current->cards.size() > 1);
        display_card(window);
    }

    /** Fit the dialog to the rows required by this system and console. **/
    void layout(HWND window)
    {
        const int dpi = win32_window_dpi(window);
        const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const auto place = [&](HWND child, int x, int y, int width, int height, bool visible = true)
        {
            SetWindowPos(child, nullptr, px(x), px(y), px(width), px(height),
                SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        };

        const auto needed = [&](int id)
        {
            if (id == srom) return pelican() && current->cold;
            if (id == eprom) return kn15() && current->cold;
            if (id == feprom) return !clipper();
            if (id == rom) return graphics().prompt != nullptr;
            return true;
        };

        const int left = 16, field = 206, right = 628;
        int y = 16;
        for (const auto& r : rows)
        {
            if (!needed(r.id))
            {
                for (HWND child : {r.label, r.field, r.button}) ShowWindow(child, SW_HIDE);
                continue;
            }
            place(r.label, left, y, field - left - 8, 24);
            int width = right - field;
            if (r.button)
            {
                width -= 92;
                place(r.button, right - 84, y, 84, 24);
            }
            else if (r.id == card)
            {
                if (hx() || serial()) width -= 176;
                place(GetDlgItem(window, slot_label), right - 164, y, 76, 24, hx());
                place(GetDlgItem(window, slot), right - 84, y, 84, 260, hx());
                place(GetDlgItem(window, port_label), right - 164, y, 76, 24, serial());
                place(GetDlgItem(window, port), right - 84, y, 84, 24, serial());
            }
            else if (r.id == disk)
            {
                width = 120;
                place(GetDlgItem(window, cdrom), field + width + 16, y, 160, 24);
            }
            place(r.field, field, y, width, r.button ? 24 : 260);
            y += 32;
            if (r.id == model)
            {
                place(GetDlgItem(window, description), field, y - 4, width, 20);
                y += 24;
            }
        }
        y += 8;
        place(GetDlgItem(window, IDOK), right - 184, y, 88, 28);
        place(GetDlgItem(window, IDCANCEL), right - 88, y, 88, 28);
        RECT frame = {0, 0, px(right + left), px(y + 28 + 16)}, bounds = {};
        win32_adjust_window_rect(frame, (DWORD)GetWindowLongPtrW(window, GWL_STYLE), FALSE,
            (DWORD)GetWindowLongPtrW(window, GWL_EXSTYLE), dpi);
        GetWindowRect(window, &bounds);
        win32_set_dpi_bounds(window, bounds, {frame.right - frame.left, frame.bottom - frame.top});
        InvalidateRect(window, nullptr, TRUE);
        enable_create(window);
    }

    void initialize(HWND window)
    {
        SetWindowTextW(window, L"New machine");
        const auto control = [&](const wchar_t* type, const wchar_t* label, DWORD style, int id, DWORD extended = 0)
        {
            HWND child = CreateWindowExW(extended, type, label, WS_CHILD | style, 0, 0, 1, 1,
                window, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
            if (!child) throw runtime_error("Unable to create a New machine control.");
            SendMessageW(child, WM_SETFONT, SendMessageW(window, WM_GETFONT, 0, 0), FALSE);
            return child;
        };
        const auto label = [&](int id, const wchar_t* text)
        {
            return control(L"STATIC", text, SS_LEFT | SS_CENTERIMAGE, id);
        };
        const auto combo = [&](int id, int title, const wchar_t* text)
        {
            rows.push_back({id, label(title, text),
                control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id), nullptr});
        };
        const auto file_row = [&](int input, int title, const wchar_t* text, int button, const wchar_t* caption)
        {
            rows.push_back({input, label(title, text),
                control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, input, WS_EX_CLIENTEDGE),
                control(L"BUTTON", caption, WS_TABSTOP, button)});
        };

        combo(model, model_label, L"S&ystem");
        control(L"STATIC", L"", SS_LEFT, description);
        choices(window, model, _countof(models), 0, [&](int i) { return models[i].name; });
        combo(processors, processors_label, L"&Processors");
        combo(source, source_label, L"Start &from");
        file_row(srom, srom_label, L"M300 CP&U SROM (8 KiB)", srom_browse, L"Browse...");
        file_row(eprom, eprom_label, L"", eprom_browse, L"Browse...");
        file_row(firmware, firmware_label, L"", firmware_browse, L"Brow&se...");
        file_row(feprom, feprom_label, L"", feprom_browse, L"Brows&e...");
        combo(card, card_label, L"Disp&lay");
        label(port_label, L"Telnet por&t");
        control(L"EDIT", L"", WS_TABSTOP | ES_NUMBER, port, WS_EX_CLIENTEDGE);
        label(slot_label, L"&TC slot");
        control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, slot);
        file_row(rom, rom_label, L"", browse, L"&Browse...");
        combo(memory, -1, L"&Memory");
        combo(disk, -1, L"Hard &disk");
        choices(window, disk, _countof(disks), 2, [](int i) { return i ? to_wstring(disks[i]) + L" GiB" : L"None"; });
        control(L"BUTTON", L"CD-ROM dri&ve", WS_TABSTOP | BS_AUTOCHECKBOX, cdrom);
        file_row(config, config_label, L"C&onfiguration file", config_browse, L"Bro&wse...");
        control(L"BUTTON", L"&Create", WS_TABSTOP | BS_DEFPUSHBUTTON | WS_DISABLED, IDOK);
        control(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);

        HWND tips = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
            0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, MulDiv(480, win32_window_dpi(window), 96));
        for (int id : {source, srom, eprom, firmware, feprom, card, port, slot, rom, config})
        {
            TOOLINFOW tool = {sizeof(tool), TTF_IDISHWND | TTF_SUBCLASS, window, (UINT_PTR)GetDlgItem(window, id)};
            tool.lpszText = LPSTR_TEXTCALLBACKW;
            tool.lParam = id;
            SendMessageW(tips, TTM_ADDTOOLW, 0, (LPARAM)&tool);
        }
        SendMessageW(window, DM_SETDEFID, IDOK, 0);
        display_model(window);
        layout(window);
        SetFocus(GetDlgItem(window, model));
    }

    static void check_jensen_image(const filesystem::path& path, bool flash)
    {
        ifstream file(path, ios::binary | ios::ate);
        const streamoff size = file.tellg();
        constexpr streamoff stream_size = 256 * 293 / 8; // EV4 I-cache serial chain.
        if (flash && size != 1024 * 1024) throw runtime_error("Choose a 1 MiB Jensen FEPROM1 image.");
        if (!flash && size != 8192 && size < stream_size)
            throw runtime_error("Choose an 8 KiB Jensen SROM or a complete EV4 serial stream.");
        string bytes((size_t)(flash ? size : min(size, stream_size)), '\0');
        if (!file.seekg(0).read(bytes.data(), bytes.size()) || bytes.find_first_not_of(bytes[0]) == string::npos)
            throw runtime_error("The Jensen firmware image is unreadable or blank.");
    }

    /** Validate the PCI image and return any non-default ROM layout. **/
    static wstring pci_rom_layout(wstring_view device, ifstream& image, streamoff size)
    {
        const bool gloria = device == L"gloria";
        if (!gloria && device != L"radeon" && device != L"powerstorm") return {};
        if (size > 1024 * 1024) throw runtime_error("The PCI option ROM exceeds 1 MiB.");
        vector<u8> raw((size_t)size);
        if (!image.seekg(0).read((char*)raw.data(), size))
            throw runtime_error("Cannot read the PCI option ROM.");
        if (gloria)
        {
            const bool mirror = size == 32768;
            const auto parsed = CGloriaSynergy::OptionROM::parse(raw, mirror ? "mirror32" : "exact");
            const CGloriaSynergy::PCIConfig pci;
            if (parsed.agp_banner || parsed.vendor != pci.vendor || parsed.device != pci.device)
                throw runtime_error("Choose a PCI option ROM for the GLoria Synergy.");
            return mirror ? L"mirror32" : L"";
        }
        const bool pad = (size & (size - 1)) != 0;
        const char* layout = pad ? "pad_ff" : "exact";
        if (device == L"radeon") CRadeon7500::OptionROM::parse(raw, layout);
        else CPowerStorm3xx::OptionROM::parse(raw, layout);
        return pad ? L"pad_ff" : L"";
    }

    void check_board_firmware(HWND window)
    {
        const auto read = [&](int field, wstring& name, size_t size, const string& message, size_t alternate = 0)
        {
            focus = field;
            const auto value = win32_editor::window_text(GetDlgItem(window, field));
            const auto path = (configuration.parent_path() / value).lexically_normal();
            error_code error;
            if (!path.is_absolute() || !filesystem::is_regular_file(path, error)) throw runtime_error(message);
            name = path.wstring();
            manager_config_bytes(name);
            ifstream file(path, ios::binary | ios::ate);
            const streamoff length = file.tellg();
            if (alternate && length == streamoff(alternate)) size = alternate;
            if (length != streamoff(size)) throw runtime_error(message);
            vector<u8> bytes(size);
            if (!file.seekg(0).read((char*)bytes.data(), size))
                throw runtime_error(message);
            return bytes;
        };

        auto& settings = current->settings;
        if (ruby())
        {
            const auto cpu = read(firmware, settings.boot_rom, 256 * 293 / 8, "Choose a Ruby CPU SROM image.", 8192);
            if (all_of(cpu.begin(), cpu.end(), [&](u8 b) { return b == cpu.front(); }))
                throw runtime_error("The CPU SROM is blank.");
            const auto image = read(feprom, settings.grom, 896 * 1024, "Choose an 896 KiB Ruby console GROM.");
            const string_view grom(reinterpret_cast<const char*>(image.data()), image.size());
            const bool ev6v = cpu.size() == 8192;
            const auto marker = ev6v ? "FRRC - Flash ROM Recovery Code for the KA7AA" : "AXP-7000/10000-FRRC>";
            if (grom.find(marker) == string_view::npos)
                throw runtime_error("Choose the Ruby console GROM for this processor.");
            focus = firmware;
            if (!equal(cpu.begin(), cpu.end(), image.begin() + 0xd8000))
                throw runtime_error("Choose the CPU SROM that matches this console GROM.");
            settings.ev6v = ev6v;
            return;
        }
        const auto& board = flamingo() ? es40_flash::flamingo :
            sandpiper() ? es40_flash::sandpiper : es40_flash::pelican;
        const string prefix = string("Choose a readable 256 KiB ") + board.board;
        const bool cold = current->cold;
        board.body_length(0, read(firmware, settings.flash0, board.chip_size,
            prefix + " I/O image (" + string(board.io_module, 7) + ") for rom.flash0."), !cold);
        board.body_length(2, read(feprom, settings.flash2, board.chip_size,
            prefix + " system image (" + board.system_module + ") for rom.flash2."), !cold);
        settings.boot_rom.clear();
        if (cold && kn15())
        {
            const string machine = flamingo() ? "500/500S" : "400/400S";
            const auto bytes = read(eprom, settings.boot_rom, 65536, "Cold boot requires the 64 KiB " + machine + " CPU EPROM.");
            // KN15 reads only D0 of the parallel EPROM.
            if (all_of(bytes.begin(), bytes.end(), [&](u8 b) { return (b & 1) == (bytes.front() & 1); }))
                throw runtime_error("The " + machine + " CPU EPROM has no serial data on D0.");
        }
        else if (cold)
        {
            const auto bytes = read(srom, settings.boot_rom, 8192, "Cold boot requires the 8 KiB M300 CPU SROM.");
            if (all_of(bytes.begin(), bytes.end(), [&](u8 b) { return b == bytes.front(); }))
                throw runtime_error("The M300 CPU SROM is blank.");
        }
        if (hx())
        {
            wstring path;
            const auto bytes = read(rom, path, 128 * 1024, "Choose a readable 128 KiB HX (PMAGB-BA) option ROM.");
            if (!es40_flash::is_hx_rom(bytes.data(), bytes.size()))
                throw runtime_error("The HX card requires a DEC PMAGB-BA TURBOchannel ROM.");
            video_rom = path;
        }
    }

    void command(HWND window, int id, int event)
    {
        const auto text = [&](int field) { return win32_editor::window_text(GetDlgItem(window, field)); };
        const auto choose = [&](int field, const wchar_t* title, const wchar_t* filter)
        {
            focus = field;
            const auto path = manager_choose_file(window, title, filter, field == config, current->filename);
            if (!path.empty() && IsWindow(window)) SetDlgItemTextW(window, field, path.c_str());
        };

        const auto index = [&](int field)
        {
            const int value = (int)SendDlgItemMessageW(window, field, CB_GETCURSEL, 0, 0);
            if (value == CB_ERR) throw runtime_error("Select a value for each machine setting.");
            return value;
        };
        if (id == IDOK || (id == model && event == CBN_SELCHANGE))
        {
            current->settings.processors = index(processors) + 1;
            current->settings.memory_bits = min_bits() + index(memory);
            current->settings.cdrom = !ruby() && IsDlgButtonChecked(window, cdrom) == BST_CHECKED;
            if (dec3000()) current->settings.tc_slot = index(slot);
        }
        if (id == model && event == CBN_SELCHANGE)
        {
            firmware_path() = text(firmware);
            current->second_path = text(feprom);
            if (kn15()) current->eprom_path = text(eprom);
            graphics().path = text(rom);
            current = &models[index(model)];
            display_model(window);
        }
        else if (id == source && event == CBN_SELCHANGE && dec3000())
        {
            current->cold = index(source) == 1;
            display_boot(window);
        }
        else if (id == source && event == CBN_SELCHANGE)
        {
            firmware_path() = text(firmware);
            programmed = index(source) == 1;
            display_boot(window);
            SetDlgItemTextW(window, firmware, firmware_path().c_str());
        }
        else if (id == card && event == CBN_SELCHANGE)
        {
            graphics().path = text(rom);
            current->selected = index(card);
            display_card(window);
        }
        else if (event == EN_CHANGE)
            enable_create(window);
        else if (id == config_browse)
            choose(config, L"New machine - choose its configuration file", manager_config_filter);
        else if (id == firmware_browse && flamingo())
            choose(firmware, L"Choose the Flamingo I/O flash (FLAM_IO)", manager_rom_filter);
        else if (id == feprom_browse && flamingo())
            choose(feprom, L"Choose the Flamingo system flash (FLAM_SYS)", manager_rom_filter);
        else if (id == firmware_browse && sandpiper())
            choose(firmware, L"Choose the Sandpiper I/O flash (SAND_IO)", manager_rom_filter);
        else if (id == feprom_browse && sandpiper())
            choose(feprom, L"Choose the Sandpiper system flash (SAND_SYS)", manager_rom_filter);
        else if (id == eprom_browse)
            choose(eprom, flamingo() ? L"Choose the Flamingo 500/500S CPU EPROM" :
                L"Choose the Sandpiper 400/400S CPU EPROM", manager_rom_filter);
        else if (id == firmware_browse && pelican())
            choose(firmware, L"Choose the Pelican I/O flash (PELI_IO)", manager_rom_filter);
        else if (id == feprom_browse && pelican())
            choose(feprom, L"Choose the Pelican system flash (PELI_SYS)", manager_rom_filter);
        else if (id == srom_browse)
            choose(srom, L"Choose the Pelican M300 CPU SROM", manager_rom_filter);
        else if (id == firmware_browse && ruby())
            choose(firmware, L"Choose the Ruby CPU SROM", manager_rom_filter);
        else if (id == feprom_browse && ruby())
            choose(feprom, L"Choose the Ruby console GROM",
                L"Console ROM (*.grom;*.rom;*.bin)\0*.grom;*.rom;*.bin\0All files\0*.*\0");
        else if (id == firmware_browse && jensen())
            choose(firmware, L"Choose the Jensen CPU SROM", manager_rom_filter);
        else if (id == feprom_browse)
            choose(feprom, L"Choose the Jensen FEPROM1 console image", L"Jensen FEPROM1 images\0*.*\0");
        else if (id == firmware_browse && programmed)
            choose(firmware, L"Choose a programmed ES40 flash image (flash.rom)", manager_flash_filter);
        else if (id == firmware_browse)
            choose(firmware, L"Choose the AlphaServer ES40 SRM firmware", manager_rom_filter);
        else if (id == browse && graphics().prompt)
            choose(rom, graphics().prompt, hx() ?
                L"HX option ROM (*.img;*.rom;*.bin)\0*.img;*.rom;*.bin\0All files\0*.*\0" : manager_rom_filter);
        else if (id == IDOK)
        {
            focus = config;
            configuration = filesystem::path(text(config)).lexically_normal();
            const auto directory = configuration.parent_path();
            const auto name = configuration.filename().wstring();
            error_code error;
            if (!configuration.is_absolute() || name.empty() || name.back() == L'.' || name.back() == L' ' ||
                name.find_first_of(L"<>:\"|?*") != wstring::npos || !filesystem::is_directory(directory, error))
                throw runtime_error("Choose a full configuration filename in an existing folder.");
            manager_config_bytes(configuration.wstring());
            auto& settings = current->settings;
            settings.disk_gib = disks[index(disk)];
            settings.serial_port = 0;
            if (settings.disk_gib && !_wcsicmp(configuration.extension().c_str(), L".img"))
                throw runtime_error("The configuration filename conflicts with its disk or state files. Choose a .cfg filename.");
            const manager_machine_files files(configuration, settings.board);
            const auto companions = files.companions(settings.disk_gib != 0);
            manager_require_new_paths(configuration, companions);
            manager_check_library_paths(configuration, companions, library);

            flash_image.clear();
            if (dec3000() || ruby()) check_board_firmware(window);
            else
            {
                focus = firmware;
                const auto image_path = (directory / text(firmware)).lexically_normal();
                if (!image_path.is_absolute() || !filesystem::is_regular_file(image_path, error))
                    throw runtime_error(jensen() ? "Select an existing Jensen CPU SROM." : "Select an existing ES40 firmware file.");
                settings.boot_rom = clipper() && programmed ? L"" : image_path.wstring();
                manager_config_bytes(settings.boot_rom);
                if (jensen())
                {
                    check_jensen_image(image_path, false);
                    focus = feprom;
                    const auto path = (directory / text(feprom)).lexically_normal();
                    if (!path.is_absolute() || !filesystem::is_regular_file(path, error) || filesystem::equivalent(image_path, path))
                        throw runtime_error("Choose a separate Jensen FEPROM1 console image.");
                    settings.feprom = path.wstring();
                    manager_config_bytes(settings.feprom);
                    check_jensen_image(path, true);
                }
                else flash_image = es40_flash::read_clipper_firmware(image_path, programmed);
            }

            if (serial())
            {
                focus = port;
                const auto value = text(port);
                const auto number = wcstoul(value.c_str(), nullptr, 10);
                if (!number || number > 65535 || value.find_first_not_of(L"0123456789") != wstring::npos)
                    throw runtime_error("Enter a Telnet port from 1 to 65535.");
                settings.serial_port = console_port((int)number);
            }
            if (serial() || dec3000())
            {
                EndDialog(window, IDOK);
                return;
            }

            focus = rom;
            const auto path = (directory / text(rom)).lexically_normal();
            if (!path.is_absolute() || !filesystem::is_regular_file(path, error))
                throw runtime_error("Select an existing video ROM file.");
            ifstream image(path, ios::binary | ios::ate);
            const streamoff size = image.tellg();
            if (size <= 0) throw runtime_error("Cannot read the video ROM or the file is empty.");
            if (clipper()) settings.rom_layout = pci_rom_layout(graphics().device, image, size);
            else if (wstring_view(graphics().device) == L"number9_gxe")
            {
                unsigned char header[3];
                if (!image.seekg(0).read((char*)header, sizeof(header)) || header[0] != 0x55 || header[1] != 0xaa ||
                    !header[2] || header[2] * 512 > min<streamoff>(size, 32768))
                    throw runtime_error("Invalid Number Nine GXE option ROM.");
            }
            if (graphics().max_rom && size > graphics().max_rom)
                throw runtime_error("The Generic PCI VGA video ROM exceeds 64 KiB.");
            manager_config_bytes(path.wstring());
            video_rom = path;
            EndDialog(window, IDOK);
        }
        else if (id == IDCANCEL) EndDialog(window, IDCANCEL);
        if (event == CBN_SELCHANGE && (id == model || id == source || id == card)) layout(window);
    }

    static INT_PTR CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* self = reinterpret_cast<manager_new_machine_dialog*>(GetWindowLongPtrW(window, DWLP_USER));
        try
        {
            if (message == WM_INITDIALOG)
            {
                SetWindowLongPtrW(window, DWLP_USER, lparam);
                reinterpret_cast<manager_new_machine_dialog*>(lparam)->initialize(window);
                return FALSE;
            }
            if (!self) return FALSE;
            // Refit after Windows has scaled the dialog font and controls.
            if (message == WM_DPICHANGED) PostMessageW(window, refit, 0, 0);
            if (message == refit) self->layout(window);
            if (message == WM_NOTIFY && reinterpret_cast<NMHDR*>(lparam)->code == TTN_GETDISPINFOW)
            {
                auto& tip = *reinterpret_cast<NMTTDISPINFOW*>(lparam);
                tip.lpszText = const_cast<wchar_t*>(self->field_help((int)tip.lParam));
                return TRUE;
            }
            if (message != WM_COMMAND) return FALSE;
            self->command(window, LOWORD(wparam), HIWORD(wparam));
        }
        catch (const exception& error)
        {
            MessageBoxW(window, win32_config_text(error.what()).c_str(), L"New machine", MB_OK | MB_ICONERROR);
            if (message == WM_INITDIALOG) EndDialog(window, IDCANCEL);
            else if (self) SendMessageW(window, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(window, self->focus), TRUE);
        }
        return TRUE;
    }

    bool show(HWND owner)
    {
        const struct alignas(DWORD) {
            DLGTEMPLATE dialog;
            WORD menu, window_class, title, points;
            wchar_t font[LF_FACESIZE];
        } page = { { WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT,
            0, 0, 0, 0, 368, 203 }, 0, 0, 0, 9, L"Segoe UI" };
        const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &page.dialog, owner,
            procedure, (LPARAM)this);
        if (result == -1) throw runtime_error("Unable to open the New machine dialog.");
        return result == IDOK;
    }
};

static void manager_require_unused_path(const filesystem::path& path)
{
    if (filesystem::exists(filesystem::symlink_status(path)))
        throw filesystem::filesystem_error("Choose a different machine filename or folder; this path already exists",
            path, make_error_code(errc::file_exists));
}

static void manager_require_new_paths(const filesystem::path& configuration, const vector<manager_companion>& companions)
{
    manager_require_unused_path(configuration);
    for (const auto& file : companions)
    {
        const auto path = configuration.parent_path() / file.name;
        if (win32_library_same_configuration(configuration, path))
            throw runtime_error("The configuration filename conflicts with its disk or state files. Choose a .cfg filename.");
        manager_require_unused_path(path);
    }
}

static string manager_read_configuration(const filesystem::path& path)
{
    if (!filesystem::is_regular_file(path)) throw runtime_error("The source configuration file is missing.");
    struct file_guard
    {
        HANDLE value;
        ~file_guard() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    } file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
        throw system_error((int)GetLastError(), system_category(), "Unable to read the source configuration");
    string bytes;
    char buffer[8192];
    for (;;)
    {
        DWORD count = 0;
        if (!ReadFile(file.value, buffer, sizeof(buffer), &count, nullptr))
            throw system_error((int)GetLastError(), system_category(), "Unable to read the source configuration");
        if (!count) return bytes;
        if (bytes.size() > (size_t)INT_MAX - count) throw runtime_error("The source configuration is too large.");
        bytes.append(buffer, count);
    }
}

struct manager_pending_file
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    bool rollback = false;

    manager_pending_file() = default;
    manager_pending_file(const manager_pending_file&) = delete;
    manager_pending_file& operator=(const manager_pending_file&) = delete;

    ~manager_pending_file()
    {
        if (handle == INVALID_HANDLE_VALUE) return;
        if (rollback)
        {
            // Delete only the file we created, even after a rename.
            FILE_DISPOSITION_INFO remove{ TRUE };
            SetFileInformationByHandle(handle, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(handle);
    }

    void reserve(const filesystem::path& target)
    {
        handle = CreateFileW(target.c_str(), DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw filesystem::filesystem_error("Unable to reserve a machine file", target,
                error_code((int)GetLastError(), system_category()));
    }

    void publish(const filesystem::path& target, bool replace = false)
    {
        const DWORD length = (DWORD)(target.native().size() * sizeof(wchar_t));
        vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + length);
        auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        rename->ReplaceIfExists = replace;
        rename->FileNameLength = length;
        memcpy(rename->FileName, target.c_str(), length);
        if (!SetFileInformationByHandle(handle, FileRenameInfo, rename, (DWORD)buffer.size()))
            throw filesystem::filesystem_error("Unable to publish the file", target,
                error_code((int)GetLastError(), system_category()));
    }
};

static void manager_stage_file(manager_pending_file& temporary, const filesystem::path& target, string_view bytes)
{
    const auto fail = [](const char* message, DWORD error)
    { throw system_error((int)error, system_category(), message); };
    const wstring stem = target.filename().wstring() + L".manager-" +
        to_wstring(GetCurrentProcessId()) + L"-" + to_wstring(GetTickCount64());
    for (unsigned attempt = 0; attempt < 100; ++attempt)
    {
        const auto path = target.parent_path() / (stem + L"-" + to_wstring(attempt) + L".tmp");
        temporary.handle = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0,
            nullptr, CREATE_NEW, FILE_FLAG_WRITE_THROUGH, nullptr);
        if (temporary.handle != INVALID_HANDLE_VALUE) { temporary.rollback = true; break; }
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            fail("Unable to create the temporary file", error);
    }
    if (temporary.handle == INVALID_HANDLE_VALUE) throw runtime_error("Unable to choose a temporary filename.");
    size_t offset = 0;
    while (offset < bytes.size())
    {
        DWORD written = 0;
        if (!WriteFile(temporary.handle, bytes.data() + offset, (DWORD)(bytes.size() - offset), &written, nullptr))
            fail("Unable to write the temporary file", GetLastError());
        if (!written) fail("Unable to write the temporary file", ERROR_WRITE_FAULT);
        offset += written;
    }
    if (!FlushFileBuffers(temporary.handle)) fail("Unable to flush the temporary file", GetLastError());
}

static void manager_write_configuration(const filesystem::path& configuration, const string& bytes,
    const vector<manager_companion>& companions)
{
    win32_configuration_lock lock(configuration);
    win32_saved_session(configuration).require_clear();
    manager_require_new_paths(configuration, companions);

    manager_pending_file temporary;
    manager_stage_file(temporary, configuration, bytes);
    vector<manager_pending_file> pending(companions.size());
    for (size_t i = 0; i < companions.size(); ++i)
    {
        const auto& file = companions[i];
        const auto target = configuration.parent_path() / file.name;
        if (file.bytes.empty()) pending[i].reserve(target);
        else manager_stage_file(pending[i], target, file.bytes);
    }

    // Hold all companion names until the configuration is visible.
    for (size_t i = 0; i < companions.size(); ++i)
        if (!companions[i].bytes.empty())
            pending[i].publish(configuration.parent_path() / companions[i].name);
    win32_saved_session(configuration).require_clear();
    temporary.publish(configuration);
    temporary.rollback = false;
    for (auto& file : pending) file.rollback = false;
}

static wstring manager_read_log(const filesystem::path& path)
{
    if (path.empty()) return {};
    struct file_guard
    {
        HANDLE value;
        ~file_guard() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    } file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size = {}, offset = {};
    if (!GetFileSizeEx(file.value, &size)) return {};
    const DWORD count = (DWORD)min<LONGLONG>(size.QuadPart, 64 * 1024);
    offset.QuadPart = size.QuadPart - count;
    if (!SetFilePointerEx(file.value, offset, nullptr, FILE_BEGIN)) return {};
    string bytes(count, '\0');
    DWORD read = 0;
    if (!ReadFile(file.value, bytes.data(), count, &read, nullptr)) return {};
    bytes.resize(read);
    const wstring decoded = win32_config_text(bytes);
    wstring text = offset.QuadPart ? L"[Earlier output omitted]\r\n" : L"";
    for (size_t i = 0; i < decoded.size(); ++i)
    {
        if (decoded[i] == L'\n' && (!i || decoded[i - 1] != L'\r')) text += L'\r';
        text += decoded[i];
    }
    return text;
}

static wstring manager_resume_failure(const filesystem::path& log)
{
    const wstring text = manager_read_log(log);
    for (const auto* prefix : { L"%SYS-F-", L"%SYS-I-VERSION:", L"Emulator Failure:" })
    {
        const auto pos = text.rfind(prefix);
        if (pos != wstring::npos)
            return L"Resume failed. " + text.substr(pos, text.find_first_of(L"\r\n", pos) - pos);
    }
    return L"Resume did not complete. Check the session log.";
}

static constexpr DWORD manager_preview_limit = 128 * 1024;

enum class manager_icon { generic, clipper, jensen, pelican, sandpiper, flamingo, ruby, running, home, count };

static manager_icon manager_enclosure(const ConfigMachineInfo& info)
{
    if (!info.model) return manager_icon::generic;
    const char* name = info.system.class_name.c_str();
    if (!_stricmp(name, "clipper") || !_stricmp(name, "tsunami")) return manager_icon::clipper;
    if (!_stricmp(name, "jensen")) return manager_icon::jensen;
    if (!_stricmp(name, "pelican")) return manager_icon::pelican;
    if (!_stricmp(name, "sandpiper")) return manager_icon::sandpiper;
    if (!_stricmp(name, "flamingo")) return manager_icon::flamingo;
    if (!_stricmp(name, "ruby")) return manager_icon::ruby;
    return manager_icon::generic;
}

// Machine silhouettes and library icons on a 24-unit grid.
static void manager_draw_icon(HDC dc, manager_icon icon)
{
    const HBRUSH ink = GetSysColorBrush(COLOR_WINDOWTEXT);
    const auto bar = [&](int x, int y, int w, int h)
    {
        RECT r = { x, y, x + w, y + h };
        FillRect(dc, &r, ink);
    };
    const auto box = [&](int x, int y, int w, int h)
    {
        RECT r = { x, y, x + w, y + h };
        FrameRect(dc, &r, ink);
    };
    switch (icon)
    {
    case manager_icon::clipper:
        box(4, 3, 16, 17); bar(6, 4, 1, 15); bar(17, 4, 1, 15);
        bar(8, 5, 5, 2);
        for (int y = 9; y <= 17; y += 2) bar(8, y, 8, 1);
        bar(6, 20, 3, 1); bar(15, 20, 3, 1);
        break;
    case manager_icon::jensen:
        box(8, 2, 8, 19);
        for (int y = 4; y <= 8; y += 2) bar(10, y, 4, 1);
        bar(9, 12, 6, 1); bar(9, 15, 6, 1); bar(6, 21, 12, 1);
        break;
    case manager_icon::pelican:
        box(2, 9, 20, 6); bar(4, 11, 7, 1);
        for (int x = 15; x <= 19; x += 2) bar(x, 11, 1, 2);
        break;
    case manager_icon::sandpiper:
        box(1, 8, 22, 8); bar(12, 9, 1, 6); bar(13, 12, 9, 1);
        bar(3, 16, 3, 1); bar(18, 16, 3, 1);
        break;
    case manager_icon::flamingo:
        box(6, 4, 12, 16); bar(8, 2, 8, 2);
        bar(9, 6, 1, 8); bar(12, 6, 1, 8); bar(4, 20, 16, 2);
        break;
    case manager_icon::ruby:
        box(3, 2, 18, 19); bar(4, 5, 16, 1);
        for (int y = 11; y <= 18; y += 2) bar(5, y, 14, 1);
        bar(4, 21, 3, 1); bar(17, 21, 3, 1);
        break;
    case manager_icon::home:
        for (int i = 0; i < 7; ++i) bar(11 - i, 5 + i, 2 + 2 * i, 1);
        bar(7, 12, 10, 2); bar(7, 14, 4, 4); bar(13, 14, 4, 4);
        break;
    case manager_icon::running:
        for (int i = 0; i < 6; ++i) bar(9, 6 + i, 2 + 2 * i, 12 - 2 * i);
        break;
    default:
        box(5, 5, 14, 11); bar(11, 16, 2, 2); bar(8, 18, 8, 1);
        break;
    }
}

struct manager_config_preview
{
    bool parsed = false;
    manager_icon enclosure = manager_icon::generic;
    wstring details, text;
    Win32HardwareTree tree;
    vector<int> serial_ports;
    vector<filesystem::path> companions;
    win32_manager_activity::reading devices{};

    struct device_row
    {
        int icon;
        wstring name, value;
    };
    vector<device_row> summary;

    void describe_system(const ConfigMachineInfo& info)
    {
        summary.push_back({ manager_system, L"System", win32_config_text(info.system.model) });
        if (!info.memory.empty()) summary.push_back({ manager_memory, L"Memory", win32_config_text(info.memory) });
        wstring cpu;
        for (const auto& device : info.system.children)
        {
            if (!CConfigurator::is_cpu_class(device.class_name.c_str())) continue;
            const auto model = win32_config_text(device.model);
            if (cpu.empty()) cpu = model;
            else if (cpu != model) { cpu = L"Mixed models"; break; }
        }
        if (info.cpu_count)
            summary.push_back({ manager_cpu, L"Processors", to_wstring(info.cpu_count) + L" x " + cpu });
        if (config_board_limits(registered_class(info.system.class_name.c_str()).id).cxturbo)
            summary.push_back({ manager_show_console, L"Graphics", L"Onboard CXTurbo" });
    }

    void collect_devices(const ConfigDeviceInfo& device, bool describe, classid parent = c_none)
    {
        using Activity = win32_manager_activity;
        const auto& type = registered_class(device.class_name.c_str());
        const auto setting = [&](const char* name)
        {
            for (const auto& [key, value] : device.values)
                if (!_stricmp(key.c_str(), name)) return win32_config_text(value);
            return wstring();
        };
        if (type.is_disk())
        {
            auto kind = parent == c_floppy ? Activity::floppy : Activity::disk;
            for (const auto& [key, value] : device.values)
            {
                if (_stricmp(key.c_str(), "cdrom")) continue;
                if (kind == Activity::disk && !value.empty() && strchr("tTyY1", value.front())) kind = Activity::cdrom;
                break;
            }
            devices[kind] = Activity::idle;
            if (describe)
            {
                const bool floppy = kind == Activity::floppy, cd = kind == Activity::cdrom;
                wstring unit = win32_config_text(device.name);
                if (!_wcsnicmp(unit.c_str(), L"disk", 4)) unit.erase(0, 4);
                wstring image = setting(type.id == c_device ? "device" : "file");
                if (image.empty()) image = type.id == c_ramdisk ? L"RAM disk" : floppy || cd ? L"Empty" : L"No image";
                if (!floppy && parent != c_none)
                    image += L" (" + win32_config_text(registered_class(parent).name) + L")";
                summary.push_back({ floppy ? manager_floppy : cd ? manager_cd : manager_disk,
                    (floppy ? L"Floppy drive " : cd ? L"CD-ROM " : L"Hard disk ") + unit, move(image) });
            }
        }
        else if (type.id == c_dec21143 || type.id == c_de422 || type.id == c_lance)
        {
            devices[Activity::network] = Activity::idle;
            if (describe)
            {
                const auto backend = setting("type");
                wstring model = win32_config_text(device.model);
                if (!backend.empty()) model += L" (" + backend + L")";
                summary.push_back({ manager_network, L"Network adapter", move(model) });
            }
        }
        else if (describe && type.is_display())
            summary.push_back({ manager_show_console, L"Graphics card", win32_config_text(device.model) });
        else if (describe && (type.id == c_es1370 || type.id == c_es1371 || type.id == c_wss || type.id == c_mpu401))
            summary.push_back({ manager_sound, L"Sound card", win32_config_text(device.model) });
        else if (describe && type.id == c_none && parent != c_none)
            summary.push_back({ manager_settings, win32_config_text(device.name), win32_config_text(device.class_name) + L" (unknown)" });

        for (const auto& [key, value] : device.values)
        {
            if (value.empty()) continue;
            const auto is = [&](const char* name) { return !_stricmp(key.c_str(), name); };
            if ((type.is_system() && (is("rom.toy") || is("rom.flash") || is("rom.dpr") ||
                is("rom.flash0.nvram") || is("rom.flash1.nvram") || is("rom.eeprom.nvram") || is("framebuffer.path"))) ||
                (type.id == c_file && (is("file") || is("overlay_file"))) ||
                (type.id == c_lsi53c1020 && is("flash")))
                companions.emplace_back(win32_editor::wide(value));
        }
        for (const auto& child : device.children) collect_devices(child, describe, type.id);
    }
};

static manager_config_preview manager_configuration_preview(const filesystem::path& path, bool enclosure_only = false)
{
    struct file_guard
    {
        HANDLE value;
        ~file_guard() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    } file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    // Use the same read for both views. Never count CPUs in a truncated file.
    manager_config_preview preview;
    const DWORD parse_limit = 1024 * 1024;
    string bytes(parse_limit + 1, '\0');
    DWORD read = 0;
    if (file.value == INVALID_HANDLE_VALUE || GetFileType(file.value) != FILE_TYPE_DISK ||
        !ReadFile(file.value, bytes.data(), (DWORD)bytes.size(), &read, nullptr))
    {
        preview.text = L"Unable to read the configuration file.";
        return preview;
    }
    bytes.resize(read);
    try
    {
        if (read > parse_limit) throw runtime_error("Configuration exceeds 1 MiB");
        if (bytes.find('\0') != string::npos) throw runtime_error("Configuration contains a NUL byte");
        const auto info = inspect_machine_config(bytes);
        preview.parsed = true;
        preview.enclosure = manager_enclosure(info);
        if (!enclosure_only) preview.describe_system(info);
        preview.collect_devices(info.system, !enclosure_only);
        for (const auto& device : info.system.children)
        {
            if (_stricmp(device.class_name.c_str(), "serial")) continue;
            const auto* name = device.name.c_str();
            bool disabled = false;
            const string* literal = nullptr;
            int port = !_stricmp(name, "serial1") || !_stricmp(name, "onboard.scc1.b") ? 8001 : 8000;
            for (const auto& [key, value] : device.values)
            {
                if ((!_stricmp(key.c_str(), "disabled") || !_stricmp(key.c_str(), "null_attach")) &&
                    !value.empty() && strchr("tTyY1", value.front()))
                {
                    disabled = true;
                    break;
                }
                if (!_stricmp(key.c_str(), "port"))
                {
                    char* end;
                    port = (int)strtoul(value.c_str(), &end, 10);
                    literal = *end ? &value : nullptr;
                    if (literal) port = 0;
                }
            }
            const bool valid = port > 0 && port <= 65535;
            if (!disabled && valid) preview.serial_ports.push_back(port);
            if (!enclosure_only)
            {
                wstring value;
                if (disabled) value = L"Not connected";
                else if (literal) value = L"Port setting " + win32_config_text(*literal);
                else value = valid ? L"TCP port " + to_wstring(port) : L"Invalid port";
                preview.summary.push_back({ manager_serial, L"Serial port", move(value) });
            }
        }
        if (enclosure_only) return preview;
        const wstring model = info.model ? win32_config_text(info.model) :
            L"Unknown (" + win32_config_text(info.system.class_name) + L")";
        preview.details = L"\r\nModel: " + model + L"\r\nConfigured CPUs: " + to_wstring(info.cpu_count);
        for (const auto& line : info.board_details) preview.details += L"\r\n" + win32_config_text(line);
        if (!preview.tree.append(info.system))
        {
            preview.tree.paths += L"[Device paths truncated]\r\n";
            preview.tree.rows.clear();
        }
    }
    catch (const runtime_error& error)
    {
        if (enclosure_only) return preview;
        preview.details = L"\r\nMachine details unavailable. " + win32_config_text(error.what()) + L".";
    }
    const int length = (int)min(read, manager_preview_limit);
    const int count = MultiByteToWideChar(CP_ACP, 0, bytes.data(), length, nullptr, 0);
    wstring decoded(count, L'\0');
    auto& text = preview.text;
    if (count) MultiByteToWideChar(CP_ACP, 0, bytes.data(), length, decoded.data(), count);
    for (size_t i = 0; i < decoded.size(); ++i)
    {
        if (decoded[i] == L'\n' && (!i || decoded[i - 1] != L'\r')) text += L'\r';
        text += decoded[i] ? decoded[i] : L'\ufffd';
    }
    if (read > manager_preview_limit) text += L"\r\n[Configuration preview truncated]";
    return preview;
}

/** A listed machine may not have created its disk or state files yet. **/
static void manager_check_library_paths(const filesystem::path& configuration,
    const vector<manager_companion>& companions, const vector<filesystem::path>& library)
{
    vector<filesystem::path> targets = {configuration, configuration.wstring() + L".suspend"};
    for (const auto& file : companions) targets.push_back(configuration.parent_path() / file.name);
    for (const auto& path : library)
    {
        const auto check = [&](const filesystem::path& existing) {
            const auto name = existing.filename();
            for (const auto& target : targets)
            {
                if (CompareStringOrdinal(name.c_str(), -1, target.filename().c_str(), -1, TRUE) != CSTR_EQUAL) continue;
                if (win32_library_same_configuration(target, existing))
                    throw runtime_error("Another machine uses this path. Choose a different filename or folder.\n\n" +
                        target.string() + "\nMachine: " + path.string());
            }
        };
        check(path);
        check(path.wstring() + L".suspend");
        const auto preview = manager_configuration_preview(path, true);
        for (const auto& file : preview.companions) check(path.parent_path() / file);
    }
}

/** Probe the same loopback endpoint again on Create. Only the guest keeps it bound. **/
int manager_new_machine_dialog::console_port(int requested) const
{
    set<int> configured;
    for (const auto& path : library)
    {
        const auto preview = manager_configuration_preview(path, true);
        configured.insert(preview.serial_ports.begin(), preview.serial_ports.end());
    }
    if (configured.count(requested))
        throw runtime_error("Another machine is configured for this Telnet port.");

    WSADATA data;
    const int startup = WSAStartup(MAKEWORD(2, 2), &data);
    if (startup) throw system_error(startup, system_category(), "Unable to start Winsock");
    struct cleanup { ~cleanup() { WSACleanup(); } } guard;
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int number = requested ? requested : 21264; number <= 65535; ++number)
    {
        if (configured.count(number)) continue;
        address.sin_port = htons((u_short)number);
        const SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (probe == INVALID_SOCKET)
            throw system_error(WSAGetLastError(), system_category(), "Unable to check the Telnet port");
        const int exclusive = 1;
        const bool ready = setsockopt(probe, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
            (const char*)&exclusive, sizeof(exclusive)) == 0;
        const bool bound = ready && ::bind(probe, (const sockaddr*)&address, sizeof(address)) == 0;
        const int error = bound ? 0 : WSAGetLastError();
        closesocket(probe);
        if (bound) return number;
        if (requested || !ready || (error != WSAEADDRINUSE && error != WSAEACCES))
            throw system_error(error, system_category(), "Cannot bind the Telnet console to 127.0.0.1:" + to_string(number));
    }
    throw runtime_error("No free Telnet port found. Enter a different port.");
}

struct manager_screen_image
{
    DWORD width, height;
    const DWORD* pixels;

    bool valid(const win32_manager_screen& screen) const
    {
        return width && height && width <= 65535 && height <= 65535 &&
            width <= win32_manager_screen::max_pixels / height &&
            screen.stride == width * sizeof(DWORD) && screen.bytes == width * height * sizeof(DWORD);
    }
};

static void manager_write_png(const filesystem::path& path, bool replace, const manager_screen_image& image)
{
    const auto check = [](HRESULT result)
    {
        if (FAILED(result)) throw system_error((int)result, system_category(), "Unable to encode the guest screen");
    };
    struct png_guard
    {
        HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IStream* stream = nullptr;
        IWICBitmapEncoder* encoder = nullptr;
        IWICBitmapFrameEncode* frame = nullptr;
        ~png_guard()
        {
            if (frame) frame->Release();
            if (encoder) encoder->Release();
            if (stream) stream->Release();
            if (SUCCEEDED(initialized)) CoUninitialize();
        }
    } png;

    if (png.initialized != RPC_E_CHANGED_MODE) check(png.initialized);
    check(CreateStreamOnHGlobal(nullptr, TRUE, &png.stream));
    check(CoCreateInstance(CLSID_WICPngEncoder, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&png.encoder)));
    check(png.encoder->Initialize(png.stream, WICBitmapEncoderNoCache));
    check(png.encoder->CreateNewFrame(&png.frame, nullptr));
    check(png.frame->Initialize(nullptr));
    check(png.frame->SetSize(image.width, image.height));
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    check(png.frame->SetPixelFormat(&format));
    if (format != GUID_WICPixelFormat24bppBGR) throw runtime_error("PNG encoder requires a different pixel format.");

    // The guest supplies top-down BGRX. Discard the unused fourth byte.
    const UINT stride = image.width * 3;
    vector<BYTE> row(stride);
    const auto* source = reinterpret_cast<const BYTE*>(image.pixels);
    for (DWORD y = 0; y < image.height; ++y)
    {
        for (DWORD x = 0; x < image.width; ++x, source += 4)
            copy_n(source, 3, row.data() + x * 3);
        check(png.frame->WritePixels(1, stride, stride, row.data()));
    }
    check(png.frame->Commit());
    check(png.encoder->Commit());

    STATSTG info{};
    HGLOBAL data = nullptr;
    check(png.stream->Stat(&info, STATFLAG_NONAME));
    check(GetHGlobalFromStream(png.stream, &data));
    if (!info.cbSize.QuadPart || info.cbSize.QuadPart > GlobalSize(data))
        throw runtime_error("Invalid PNG stream size.");
    const auto* bytes = static_cast<const char*>(GlobalLock(data));
    if (!bytes) throw runtime_error("Unable to read the encoded PNG.");
    struct unlock { HGLOBAL data; ~unlock() { GlobalUnlock(data); } } lock{data};
    manager_pending_file temporary;
    manager_stage_file(temporary, path, {bytes, (size_t)info.cbSize.QuadPart});
    temporary.publish(path, replace);
    temporary.rollback = false;
}

static const wchar_t* manager_copy_bitmap(HWND owner, const manager_screen_image& screen, DWORD sequence)
{
    const DWORD width = screen.width, height = screen.height;
    // Prepare a bottom-up DIB at guest resolution before opening the clipboard.
    const DWORD bytes = width * height * sizeof(DWORD);
    HGLOBAL bitmap = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
    auto* header = bitmap ? static_cast<BITMAPINFOHEADER*>(GlobalLock(bitmap)) : nullptr;
    if (!header)
    {
        if (bitmap) GlobalFree(bitmap);
        return L"Unable to allocate the clipboard bitmap.";
    }
    *header = { sizeof(*header), (LONG)width, (LONG)height, 1, 32, BI_RGB, bytes };
    auto* row = reinterpret_cast<DWORD*>(header + 1);
    for (DWORD y = height; y; --y)
        row = copy_n(screen.pixels + (y - 1) * width, width, row);
    GlobalUnlock(bitmap);

    const wchar_t* error = L"Clipboard busy. Try again.";
    if (OpenClipboard(owner))
    {
        // Don't replace a newer copy made while the guest was responding.
        if (GetClipboardSequenceNumber() != sequence) error = L"Clipboard changed. Try again.";
        else if (EmptyClipboard() && SetClipboardData(CF_DIB, bitmap)) bitmap = nullptr;
        else error = L"Unable to copy the guest screen.";
        CloseClipboard();
    }
    if (!bitmap) return L"Guest screen copied to the clipboard.";
    GlobalFree(bitmap);
    return error;
}

class win32_manager_window;

struct win32_manager_machine
{
    win32_manager_window* owner = nullptr;
    LPARAM id = 0;
    filesystem::path configuration, log;
    manager_icon enclosure = manager_icon::generic;
    HWND host = nullptr;
    HTREEITEM library_row = nullptr;
    win32_manager_activity::reading devices{};
    win32_session session;
    win32_settings_session settings;
    win32_saved_session saved;
    wstring name, failure, notes;
    bool notes_pending = false;
    int page = manager_show_details;
    DWORD dimensions = 0;
    int waiting_port = -1;
    int output_count = -1; // Unknown until the running child reports its bindings.
    LONG last_controls = 0;
    ULONGLONG screen_until = 0;
    const wchar_t* screen_status = nullptr;
    bool save_screen = false;
    bool restart = false, completed = false, resuming = false;
    win32_suspend::state suspend = win32_suspend::unsupported;
    win32_halt::state halt = win32_halt::unsupported;

    bool halting() const { return halt == win32_halt::requested || halt == win32_halt::pending; }

    bool suspending() const
    {
        return suspend == win32_suspend::requested || suspend == win32_suspend::saving ||
            suspend == win32_suspend::published;
    }

    bool can_suspend() const
    {
        return !halting() && !resuming && !saved && session.can_suspend(suspend);
    }

    bool request_suspend()
    {
        if (!session.request_suspend())
        {
            failure = L"Unable to request suspend. Check the session log.";
            return false;
        }
        failure.clear();
        suspend = win32_suspend::requested;
        return true;
    }

    ~win32_manager_machine() { if (IsWindow(host)) DestroyWindow(host); }

    void screen_notice(const wchar_t* text)
    {
        screen_status = text;
        screen_until = GetTickCount64() + 3000;
    }

    wstring display_name() const
    {
        return name.empty() ? manager_machine_name(configuration) : name;
    }

    void reload_enclosure()
    {
        saved = win32_saved_session(configuration);
        if (!session.running())
        {
            const auto preview = manager_configuration_preview(configuration, true);
            enclosure = preview.enclosure;
            devices = preview.devices;
        }
    }

    int tab_image() const
    {
        int icon = manager_off;
        if (session.running()) icon = manager_start;
        else if (!failure.empty() || (saved && saved.error)) icon = manager_error;
        else if (saved) icon = manager_suspend;
        return (int)(find(manager_tab_icons.begin(), manager_tab_icons.end(), icon) - manager_tab_icons.begin());
    }

    const wchar_t* state(int* image = nullptr) const
    {
        if (image) *image = I_IMAGENONE;
        if (settings.running()) return L"Editing settings";
        if (restart) return L"Restarting";
        if (session.stopping()) return L"Stopping";
        if (waiting_port >= 0) return L"Waiting";
        if (session.running())
        {
            if (resuming) return L"Resuming";
            if (suspending()) return L"Suspending";
            if (suspend == win32_suspend::checking) return L"Starting";
            if (image) *image = (int)manager_icon::running;
            if (!failure.empty()) return L"Suspend failed";
            return L"Running";
        }
        if (saved) return saved.error ? L"Check failed" : L"Saved session";
        return failure.empty() ? L"Powered off" : L"Error";
    }
};

class win32_manager_window
{
    HWND window = nullptr, library = nullptr, status = nullptr, output = nullptr;
    HWND filter = nullptr, divider = nullptr;
    RECT splitter = {};
    bool library_visible = true, autofit = false;
    HMENU all_machines = nullptr;
    const manager_view_choice* picture = picture_choices;
    const manager_view_choice* capture = capture_choices;
    static constexpr int library_min = 204;
    static constexpr int library_icon_size = 22;
    int library_width = 230, drag_offset = -1;
    HIMAGELIST library_images = nullptr;
    HWND machine_tabs = nullptr;
    LPARAM drag_tab = 0;
    DWORD drag_pid = 0;
    POINT drag_start = {};
    HWND details = nullptr, heading = nullptr, subtitle = nullptr;
    RECT page_background = {};
    struct command_link
    {
        int id;
        const wchar_t *title, *note = L"";
        HWND button = nullptr;
        HICON icon = nullptr;
    };
    command_link links[5] = {
        { manager_new, L"Set up a machi&ne", L"Choose a system, firmware, display and storage." },
        { manager_add, L"Use &an existing configuration", L"Add an ES40 configuration file to the machine list." },
        { manager_start, L"&Start" },
        { manager_resume, L"Res&ume" },
        { manager_settings, L"Change s&ettings" }
    };
    HWND hardware = nullptr, inspector = nullptr, module_leds = nullptr;
    HWND devices = nullptr;
    bool show_tree = false;
    HWND notes = nullptr, notes_label = nullptr;
    LPARAM notes_id = 0;
    HWND thumbnail = nullptr;
    HTREEITEM console_node = nullptr;
    DWORD thumbnail_pid = 0;
    LONG thumbnail_id = 0;
    unique_ptr<win32_manager_thumbnail::image> thumbnail_image;
    HWND panel_label = nullptr, panel = nullptr;
    HFONT panel_font = nullptr;
    HFONT font = nullptr, heading_font = nullptr, log_font = nullptr;
    HBRUSH background = nullptr;
    COLORREF background_color = RGB(245, 247, 250), text_color = RGB(35, 48, 66);
    filesystem::path executable, store, layout_file;
    vector<unique_ptr<win32_manager_machine>> machines;
    HWND toolbar = nullptr;
    HIMAGELIST tools = nullptr, disabled_tools = nullptr, tab_images = nullptr;
    COLORREF tool_color = 0;
    HACCEL accelerators = nullptr;
    wstring last_output, last_details;
    win32_manager_panel::reading last_panel{};
    win32_manager_activity::reading last_activity{};
    HICON status_icons[manager_status_icons.size()]{};
    int status_actions[win32_manager_activity::count + 4]{};
    manager_config_preview config_preview;
    LPARAM last_machine_id = 0, selected_id = 0, output_id = 0;
    LPARAM renaming_id = 0;
    int dpi = 96;
    unsigned sequence = 0;
    DWORD screen_id = 0, latest_copy = 0, clipboard_sequence = 0;
    enum close_action { close_none, close_stop, close_suspend };
    close_action closing = close_none;
    bool close_prompt = false, changing_selection = false, preview_dirty = true;

    int px(int value) const { return MulDiv(value, dpi, 96); }

    win32_manager_machine* machine_by_id(LPARAM id) const
    {
        for (const auto& item : machines)
            if (item->id == id) return item.get();
        return nullptr;
    }

    win32_manager_machine* selected() const { return machine_by_id(selected_id); }

    int current_page() const
    {
        const auto* item = selected();
        return item ? item->page : manager_home;
    }

    LPARAM tab_id(int index) const
    {
        TCITEMW tab = {};
        tab.mask = TCIF_PARAM;
        return index >= 0 && SendMessageW(machine_tabs, TCM_GETITEMW, index, (LPARAM)&tab) ? tab.lParam : 0;
    }

    void cancel_tab_drag()
    {
        if (exchange(drag_tab, 0) && GetCapture() == machine_tabs)
        {
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            ReleaseCapture();
        }
    }

    void tab_menu(LPARAM id, POINT point)
    {
        select(id);
        const auto* item = selected();
        if (!item || item->id != id || closing) return;
        const DWORD pid = item->session.process_id();
        const bool detached = (item->session.controls() & win32_manager_panel::detached) != 0;
        const auto* action = manager_find_command(detached ? manager_return : manager_detach);
        const auto close_label = manager_find_command(manager_close_tab)->label();
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING | (command_enabled(*action) ? MF_ENABLED : MF_GRAYED) |
            (detached ? MF_CHECKED : MF_UNCHECKED), action->id, manager_find_command(manager_detach)->caption);
        AppendMenuW(menu, MF_STRING, manager_close_tab, close_label.c_str());
        const int command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
            point.x, point.y, 0, window, nullptr);
        DestroyMenu(menu);
        // The menu can pump a session exit or a change of selection.
        const auto* current = selected();
        if (command && window && current && current->id == id &&
            (command == manager_close_tab || current->session.process_id() == pid))
            SendMessageW(window, WM_COMMAND, command, 0);
    }

    static LRESULT CALLBACK tab_procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
        UINT_PTR subclass, DWORD_PTR data)
    {
        auto& self = *reinterpret_cast<win32_manager_window*>(data);
        const POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
        // Closing a background tab must not take focus from an editor.
        if (message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK) return 0;
        const bool keyboard_menu = (message == WM_CONTEXTMENU && lparam == -1) ||
            (message == WM_KEYUP && wparam == VK_APPS) ||
            (message == WM_KEYDOWN && wparam == VK_F10 && GetKeyState(VK_SHIFT) < 0 && !(lparam & (1L << 30)));
        if (message == WM_MBUTTONUP || message == WM_RBUTTONUP || keyboard_menu)
        {
            self.cancel_tab_drag();
            TCHITTESTINFO hit = { pt };
            const int index = keyboard_menu ? TabCtrl_GetCurSel(hwnd) : TabCtrl_HitTest(hwnd, &hit);
            const LPARAM id = self.tab_id(index);
            if (!id || self.closing) return 0;
            if (keyboard_menu)
            {
                RECT bounds;
                if (!TabCtrl_GetItemRect(hwnd, index, &bounds)) return 0;
                hit.pt = { bounds.left, bounds.bottom };
            }
            try
            {
                if (message == WM_MBUTTONUP)
                {
                    if (id == self.selected_id) SendMessageW(self.window, WM_COMMAND, manager_close_tab, 0);
                    else self.remove_tab(id);
                }
                else if (ClientToScreen(hwnd, &hit.pt)) self.tab_menu(id, hit.pt);
            }
            catch (const exception& error) { self.report(error.what()); }
            return 0;
        }
        if (message == WM_LBUTTONDOWN)
        {
            TCHITTESTINFO hit = { pt };
            const LPARAM id = self.tab_id(TabCtrl_HitTest(hwnd, &hit));
            // Let the tab control select the machine before checking its console.
            const LRESULT result = DefSubclassProc(hwnd, message, wparam, lparam);
            if (id && id == self.selected_id && self.command_ready(win32_manager_detach))
            {
                const DWORD pid = self.selected()->session.process_id();
                SetCapture(hwnd);
                if (GetCapture() == hwnd)
                {
                    self.drag_tab = id;
                    self.drag_pid = pid;
                    self.drag_start = pt;
                }
            }
            return result;
        }
        if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, tab_procedure, subclass);
        if (message == WM_CAPTURECHANGED || message == WM_CANCELMODE || message == WM_KILLFOCUS ||
            (message == WM_KEYDOWN && wparam == VK_ESCAPE)) self.cancel_tab_drag();
        if (self.drag_tab && (message == WM_MOUSEMOVE || message == WM_LBUTTONUP))
        {
            RECT strip;
            const bool outside = GetClientRect(hwnd, &strip) && !PtInRect(&strip, pt) &&
                (abs(pt.x - self.drag_start.x) >= win32_system_metric(SM_CXDRAG, self.dpi) ||
                 abs(pt.y - self.drag_start.y) >= win32_system_metric(SM_CYDRAG, self.dpi));
            if (message == WM_MOUSEMOVE)
            {
                if (!(wparam & MK_LBUTTON)) self.cancel_tab_drag();
                else if (outside)
                {
                    SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
                    return 0;
                }
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
                return DefSubclassProc(hwnd, message, wparam, lparam);
            }

            const LPARAM id = self.drag_tab;
            const DWORD pid = self.drag_pid;
            POINT drop = pt;
            const bool detach = outside && GetCapture() == hwnd && ClientToScreen(hwnd, &drop);
            self.cancel_tab_drag();
            const LRESULT result = DefSubclassProc(hwnd, message, wparam, lparam);
            if (detach && id == self.selected_id && self.command_ready(win32_manager_detach) &&
                self.selected()->session.process_id() == pid)
            {
                try { self.console_command(win32_manager_detach_at, MAKELPARAM(drop.x, drop.y)); }
                catch (const exception& error) { self.report(error.what()); }
            }
            return result;
        }
        return DefSubclassProc(hwnd, message, wparam, lparam);
    }

    static LRESULT CALLBACK library_procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
        UINT_PTR subclass, DWORD_PTR data)
    {
        auto& self = *reinterpret_cast<win32_manager_window*>(data);
        // The tree selects its root on focus when the active machine is filtered out.
        if (message != WM_SETFOCUS || !self.selected_id || TreeView_GetSelection(hwnd))
            return DefSubclassProc(hwnd, message, wparam, lparam);

        const bool previous = exchange(self.changing_selection, true);
        const auto result = DefSubclassProc(hwnd, message, wparam, lparam);
        TreeView_SelectItem(hwnd, nullptr);
        self.changing_selection = previous;
        return result;
    }

    int tab_index(LPARAM id) const
    {
        const int count = TabCtrl_GetItemCount(machine_tabs);
        for (int i = 0; i < count; ++i)
            if (tab_id(i) == id) return i;
        return -1;
    }

    wstring tab_title(const win32_manager_machine& item) const
    {
        wstring title = item.display_name();
        for (const auto& other : machines)
            if (other.get() != &item && !_wcsicmp(other->display_name().c_str(), title.c_str()))
            {
                title += L" (" + item.configuration.parent_path().filename().wstring() + L")";
                break;
            }
        for (size_t pos = 0; (pos = title.find(L'&', pos)) != wstring::npos; pos += 2)
            title.insert(pos, 1, L'&');

        return title;
    }

    int open_tab(const win32_manager_machine& item)
    {
        const int index = tab_index(item.id);
        if (index >= 0) return index;

        wstring title = tab_title(item);
        TCITEMW tab = {};
        tab.mask = TCIF_TEXT | TCIF_PARAM | TCIF_IMAGE;
        tab.iImage = item.tab_image();
        tab.pszText = title.data();
        tab.lParam = item.id;
        const int added = (int)SendMessageW(machine_tabs, TCM_INSERTITEMW, TabCtrl_GetItemCount(machine_tabs), (LPARAM)&tab);
        if (added < 0) throw runtime_error("Unable to open the machine tab.");
        return added;
    }

    void update_tab_images()
    {
        const int count = TabCtrl_GetItemCount(machine_tabs);
        for (int i = 1; i < count; ++i)
        {
            TCITEMW tab = {};
            tab.mask = TCIF_PARAM | TCIF_IMAGE;
            if (!SendMessageW(machine_tabs, TCM_GETITEMW, i, (LPARAM)&tab)) continue;
            const auto* machine = machine_by_id(tab.lParam);
            if (!machine) continue;
            const int image = machine->tab_image();
            if (tab.iImage == image) continue;
            tab.mask = TCIF_IMAGE;
            tab.iImage = image;
            SendMessageW(machine_tabs, TCM_SETITEMW, i, (LPARAM)&tab);
        }
    }

    // Tabs only refer to library entries. Their sessions stay with the machines.
    LPARAM remove_tab(LPARAM id)
    {
        const int index = tab_index(id);
        if (index <= 0) return selected_id; // Home stays open.
        if (id == notes_id) bind_notes(nullptr);
        else if (auto* item = machine_by_id(id); item && item->notes_pending) save_notes(*item);
        TabCtrl_DeleteItem(machine_tabs, index);
        if (selected_id != id) return selected_id;
        return tab_id(min(index, TabCtrl_GetItemCount(machine_tabs) - 1));
    }

    LPARAM library_id(HTREEITEM row) const
    {
        TVITEMW entry = {};
        entry.mask = TVIF_PARAM;
        entry.hItem = row;
        return row && SendMessageW(library, TVM_GETITEMW, 0, (LPARAM)&entry) ? entry.lParam : 0;
    }

    bool running() const
    { return any_of(machines.begin(), machines.end(), [](const auto& item) { return item->session.running(); }); }

    void release_input()
    { for (const auto& item : machines) item->session.send(win32_manager_release); }

    bool console_ready(const win32_manager_machine* item) const
    {
        return item && item->session.running() && item->session.display() &&
            !item->session.stopping() && !item->suspending() && !closing;
    }

    bool graphics_ready() const
    {
        const auto* item = selected();
        return console_ready(item) && item->output_count > 0;
    }

    bool command_ready(win32_manager_action action) const
    {
        const auto* item = selected();
        if (!console_ready(item)) return false;
        using Panel = win32_manager_panel;
        const LONG controls = item->session.controls();
        switch (action)
        {
        case win32_manager_reset_guest: return !item->resuming && !item->halting() && (controls & Panel::reset_ready);
        case win32_manager_media: return controls & Panel::media_ready;
        case win32_manager_ctrl_alt_delete: return controls & Panel::keyboard_ready;
        case win32_manager_capture: return (controls & Panel::capture_ready) && !(controls & Panel::captured);
        case win32_manager_release: return controls & Panel::captured;
        case win32_manager_show_displays: return controls & Panel::displays_ready;
        case win32_manager_copy_screen: return (controls & Panel::screen_ready) && !item->session.screen_pending();
        case win32_manager_detach: return (controls & Panel::video_ready) && !(controls & (Panel::detached | Panel::fullscreen));
        case win32_manager_return: return (controls & Panel::video_ready) && (controls & Panel::detached);
        case win32_manager_capture_on_click: return controls & Panel::capture_ready;
        case win32_manager_use_settings: return controls & Panel::view_changed;
        case win32_manager_fit:
        case win32_manager_fill:
        case win32_manager_actual:
        case win32_manager_fullscreen:
        case win32_manager_reset_size: return controls & Panel::video_ready;
        default: return false;
        }
    }

    void request_screen(bool save)
    {
        auto& item = *selected();
        const DWORD clipboard = save ? 0 : GetClipboardSequenceNumber();
        if (++screen_id == 0) ++screen_id;
        item.session.request_screen(screen_id);
        item.save_screen = save;
        if (!save)
        {
            latest_copy = screen_id;
            clipboard_sequence = clipboard;
        }
        item.screen_notice(save ? L"Capturing guest screen..." : L"Copying guest screen...");
        refresh();
    }

    void save_png(const wstring& machine, const manager_screen_image& image)
    {
        SYSTEMTIME time;
        GetLocalTime(&time);
        wchar_t name[64];
        swprintf_s(name, _countof(name), L"ES40-screen-%04u%02u%02u-%02u%02u%02u.png",
            time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
        const auto title = L"Save guest screen - " + machine;
        release_input();
        const auto path = manager_choose_file(window, title.c_str(), L"PNG image (*.png)\0*.png\0",
            true, name, L"png");
        if (path.empty() || closing || !window) return;
        if (_wcsicmp(path.extension().c_str(), L".png"))
            throw runtime_error("Choose a filename ending in .png.");
        const bool replace = filesystem::exists(filesystem::symlink_status(path));
        if (replace && MessageBoxW(window, (path.wstring() + L" already exists.\n\nReplace it?").c_str(),
            title.c_str(), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        if (!closing && window) manager_write_png(path, replace, image);
    }

    void screen_ready(win32_manager_machine& item, HWND sender, LPARAM id)
    {
        auto screen = item.session.take_screen(sender, id);
        if (!screen) return;
        const manager_screen_image image{screen->width, screen->height, screen->pixels};
        if (closing || (!item.save_screen && id != (LPARAM)latest_copy))
            item.screen_status = nullptr;
        else if (GetTickCount64() >= item.screen_until)
            item.screen_notice(L"Screen capture timed out.");
        else if (screen->state == win32_manager_screen::blank)
            item.screen_notice(L"The guest screen is blank.");
        else if (!image.valid(*screen))
            item.screen_notice(L"Invalid guest screen data.");
        else if (item.save_screen)
        {
            // The dialog can pump session events. Only the captured mapping needs to survive.
            const wstring machine = item.display_name();
            item.screen_status = nullptr;
            refresh();
            save_png(machine, image);
            return;
        }
        else
            item.screen_notice(manager_copy_bitmap(window, image, clipboard_sequence));
        refresh();
    }

    void console_command(win32_manager_action action, LPARAM payload = 0)
    {
        auto* item = selected();
        if (action == win32_manager_reset_guest)
        {
            const auto id = item->id;
            const auto log = item->log;
            const wstring prompt = L"Reset " + item->display_name() +
                L"?\n\nThe guest OS will not shut down first. Unsaved work may be lost.";
            release_input();
            if (MessageBoxW(window, prompt.c_str(), L"Reset machine", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                return;
            item = selected();
            if (!window || selected_id != id || !command_ready(action) || item->log != log) return;
        }
        const bool detached = (item->session.controls() & win32_manager_panel::detached) != 0;
        if (action == win32_manager_return || (!detached && (action == win32_manager_capture ||
            action == win32_manager_media || action == win32_manager_fullscreen || action == win32_manager_reset_size)))
            select_page(manager_show_console);
        if (action == win32_manager_detach || action == win32_manager_detach_at || action == win32_manager_fullscreen)
            AllowSetForegroundWindow(item->session.process_id());
        if (action == win32_manager_capture)
        {
            const HWND display = item->session.display();
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(display, &pid) || pid != item->session.process_id()) return;
            const HWND root = GetAncestor(display, GA_ROOT);
            if (IsIconic(root)) ShowWindow(root, SW_RESTORE);
            SetForegroundWindow(root);
            SetFocus(display);
        }
        if (!item->session.send(action, payload)) throw runtime_error("Unable to send the command to the machine console.");
    }

    void create_menus()
    {
        struct menu_guard
        {
            HMENU value = CreateMenu();
            ~menu_guard() { if (value) DestroyMenu(value); }
        } menu;
        if (!menu.value) throw runtime_error("Unable to create the manager menu.");
        const auto popup = [&](const wchar_t* title, HMENU parent = nullptr)
        {
            HMENU child = CreatePopupMenu();
            if (!child) throw runtime_error("Unable to create a manager submenu.");
            if (!AppendMenuW(parent ? parent : menu.value, MF_POPUP, (UINT_PTR)child, title))
            { DestroyMenu(child); throw runtime_error("Unable to attach a manager submenu."); }
            return child;
        };
        const HMENU menus[] = { popup(L"&File"), popup(L"&Machine"), popup(L"&View"), popup(L"&Help") };
        vector<ACCEL> keys;
        for (const auto& command : manager_commands)
        {
            if (command.id == manager_halt) continue;
            const wstring caption = command.label();
            if (command.key)
                keys.push_back({ (BYTE)(FVIRTKEY | command.modifiers), command.key, (WORD)command.id });
            if (!AppendMenuW(menus[command.menu], command.id ? MF_STRING : MF_SEPARATOR, command.id, caption.c_str()))
                throw runtime_error("Unable to add a manager menu item.");
            if (command.id == manager_use_settings)
            {
                all_machines = popup(L"All machi&nes", menus[view_menu]);
                const auto add = [&](const auto& choices)
                {
                    for (const auto& choice : choices)
                        if (!AppendMenuW(all_machines, MF_STRING, choice.id, choice.caption))
                            throw runtime_error("Unable to add a View setting.");
                };
                add(picture_choices);
                AppendMenuW(all_machines, MF_SEPARATOR, 0, nullptr);
                add(capture_choices);
            }
        }
        accelerators = CreateAcceleratorTableW(keys.data(), (int)keys.size());
        if (!accelerators) throw runtime_error("Unable to create manager shortcuts.");
        if (!SetMenu(window, menu.value)) throw runtime_error("Unable to attach the manager menu.");
        menu.value = nullptr;
    }

    void check_views(LONG controls)
    {
        const HMENU menu = GetMenu(window);
        const auto check = [&](int id, bool active)
        {
            SendMessageW(toolbar, TB_CHECKBUTTON, id, active);
            if (menu) CheckMenuItem(menu, id, MF_BYCOMMAND | (active ? MF_CHECKED : MF_UNCHECKED));
        };
        check(manager_show_library, library_visible);
        check(manager_show_tree, show_tree);
        check(manager_fullscreen, (controls & win32_manager_panel::fullscreen) != 0);
        const int page = current_page();
        for (int id : { manager_show_console, manager_show_details, manager_show_log })
            check(id, page == id);
    }

    void update_toolbar()
    {
        const int size = px(20);
        HIMAGELIST normal = manager_images(manager_tools, size, tool_color);
        HIMAGELIST faded = manager_images(manager_tools, size, tool_color, 90);
        if (!normal || !faded)
        {
            if (normal) ImageList_Destroy(normal);
            if (faded) ImageList_Destroy(faded);
            normal = faded = nullptr;
        }
        const bool rebuild = !tools || !normal;
        SendMessageW(toolbar, TB_SETIMAGELIST, 0, (LPARAM)normal);
        SendMessageW(toolbar, TB_SETDISABLEDIMAGELIST, 0, (LPARAM)faded);
        if (tools) ImageList_Destroy(tools);
        if (disabled_tools) ImageList_Destroy(disabled_tools);
        tools = normal;
        disabled_tools = faded;

        SendMessageW(toolbar, TB_SETPADDING, 0, MAKELPARAM(px(10), px(10)));
        if (rebuild)
        {
            for (int i = (int)SendMessageW(toolbar, TB_BUTTONCOUNT, 0, 0) - 1; i >= 0; --i)
                SendMessageW(toolbar, TB_DELETEBUTTON, i, 0);
            int image = 0;
            for (int id : manager_tools)
            {
                TBBUTTON button = {};
                button.fsStyle = BTNS_SEP;
                if (const auto* command = manager_find_command(id))
                {
                    button.idCommand = id;
                    button.fsState = command_enabled(*command) ? TBSTATE_ENABLED : 0;
                    button.iBitmap = tools ? image++ : I_IMAGENONE;
                    button.fsStyle = tools ? BTNS_BUTTON : BTNS_AUTOSIZE | BTNS_SHOWTEXT;
                    // Keep the full name available to accessibility tools.
                    button.iString = (INT_PTR)(!tools && command->button ? command->button : command->caption);
                }
                if (!SendMessageW(toolbar, TB_ADDBUTTONSW, 1, (LPARAM)&button))
                    throw runtime_error("Unable to create the manager toolbar.");
            }
            const auto* item = selected();
            check_views(console_ready(item) ? item->session.controls() : 0);
        }
        for (auto& link : links)
        {
            const LONG style = GetWindowLongW(link.button, GWL_STYLE) & BS_TYPEMASK;
            if (style != BS_COMMANDLINK && style != BS_DEFCOMMANDLINK) continue;
            const int image = (int)SendMessageW(toolbar, TB_GETBITMAP, link.id, 0);
            HICON icon = tools ? ImageList_GetIcon(tools, image, ILD_TRANSPARENT) : nullptr;
            SendMessageW(link.button, BM_SETIMAGE, IMAGE_ICON, (LPARAM)icon);
            if (link.icon) DestroyIcon(link.icon);
            link.icon = icon;
        }
        HIMAGELIST images = manager_images(manager_tab_icons, px(16), tool_color);
        TabCtrl_SetPadding(machine_tabs, px(10), px(3));
        TabCtrl_SetImageList(machine_tabs, images);
        if (tab_images) ImageList_Destroy(tab_images);
        tab_images = images;
        if (HIMAGELIST icons = manager_images(manager_device_icons, px(16), tool_color))
            if (HIMAGELIST old = ListView_SetImageList(devices, icons, LVSIL_SMALL)) ImageList_Destroy(old);
        if (HIMAGELIST icons = manager_images(manager_status_icons, px(16), tool_color))
        {
            HICON old[manager_status_icons.size()]{};
            for (int i = 0; i < _countof(status_icons); ++i)
                if (HICON icon = ImageList_GetIcon(icons, i, ILD_TRANSPARENT))
                    old[i] = exchange(status_icons[i], icon);
            ImageList_Destroy(icons);
            if (status) update_activity(true);
            for (auto icon : old) if (icon) DestroyIcon(icon);
        }
        // Adding named buttons can change the native button width.
        if (tools) SendMessageW(toolbar, TB_SETBUTTONSIZE, 0, MAKELPARAM(px(30), px(30)));
    }

    void update_library_icons()
    {
        if (!library) return;
        const int size = px(library_icon_size), count = (int)manager_icon::count;
        HDC screen = GetDC(library);
        if (!screen) return;
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP strip = CreateCompatibleBitmap(screen, size * count, size);
        ReleaseDC(library, screen);
        if (!dc || !strip || !SelectObject(dc, strip))
        {
            if (dc) DeleteDC(dc);
            if (strip) DeleteObject(strip);
            return;
        }
        RECT bounds = { 0, 0, size * count, size };
        FillRect(dc, &bounds, GetSysColorBrush(COLOR_WINDOW));
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 24, 24, nullptr);
        SetViewportExtEx(dc, size, size, nullptr);
        for (int i = 0; i < count; ++i)
        {
            SetViewportOrgEx(dc, i * size, 0, nullptr);
            manager_draw_icon(dc, (manager_icon)i);
        }
        DeleteDC(dc);
        HIMAGELIST icons = ImageList_Create(size, size, ILC_COLOR24 | ILC_MASK, count, 0);
        if (icons)
        {
            if (ImageList_AddMasked(icons, strip, GetSysColor(COLOR_WINDOW)) >= 0)
            {
                TreeView_SetImageList(library, icons, TVSIL_NORMAL);
                swap(icons, library_images);
                TreeView_SetIndent(library, px(16));
                TreeView_SetItemHeight(library, size);
            }
            if (icons) ImageList_Destroy(icons);
        }
        DeleteObject(strip);
    }

    void update_colors()
    {
        HIGHCONTRASTW contrast = { sizeof(contrast) };
        const bool high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            (contrast.dwFlags & HCF_HIGHCONTRASTON);
        background_color = high_contrast ? GetSysColor(COLOR_WINDOW) : RGB(245, 247, 250);
        text_color = high_contrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(35, 48, 66);
        tool_color = high_contrast ? GetSysColor(COLOR_BTNTEXT) : RGB(64, 64, 64);
        HBRUSH brush = CreateSolidBrush(background_color);
        if (!brush) throw runtime_error("Unable to create the manager background.");
        if (background) DeleteObject(background);
        background = brush;
        update_library_icons();
        if (window) RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }

    void update_details_metrics()
    {
        TreeView_SetItemHeight(hardware, px(20));
        SendMessageW(notes, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(6), px(6)));
    }

    void update_fonts()
    {
        win32_replace_font(window, font, win32_create_font(px(12), FW_NORMAL, L"Segoe UI"));
        win32_replace_font(window, heading_font, win32_create_font(px(24), FW_SEMIBOLD, L"Segoe UI"));
        win32_replace_font(window, log_font, win32_create_font(px(12), FW_NORMAL, L"Consolas"));
        win32_replace_font(window, panel_font, win32_create_font(px(20), FW_NORMAL, L"Consolas"));
        if (!font || !heading_font || !log_font || !panel_font) throw runtime_error("Unable to create the manager fonts.");
    }

    HWND control(const wchar_t* type, const wchar_t* text, DWORD style, int id = 0, DWORD extended = 0)
    {
        HWND result = CreateWindowExW(extended, type, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, 1, 1, window, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
        if (!result) throw runtime_error("Unable to create a manager control.");
        SendMessageW(result, WM_SETFONT, (WPARAM)font, TRUE);
        return result;
    }

    void fit_display(win32_manager_machine& item)
    {
        HWND display = item.session.display();
        if (!display || GetParent(display) != item.host) return;
        RECT bounds = {};
        if (GetClientRect(item.host, &bounds))
            SetWindowPos(display, nullptr, 0, 0, bounds.right, bounds.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    POINT minimum_size(HWND hwnd) const
    {
        // Allow a 720 x 400 console beside the default library at 96 DPI.
        const int width = library_visible ? 940 : 650;
        RECT bounds = { 0, 0, px(width), px(480) };
        POINT size = { px(width + 30), px(530) };
        if (win32_adjust_window_rect(bounds, (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), GetMenu(hwnd) != nullptr,
            (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE), dpi))
            size = { max(size.x, bounds.right - bounds.left), max(size.y, bounds.bottom - bounds.top) };
        const RECT work = win32_work_area(hwnd);
        return { min(size.x, work.right - work.left), min(size.y, work.bottom - work.top) };
    }

    void match_window(win32_manager_machine& item, HWND display, LPARAM scale)
    {
        using Panel = win32_manager_panel;
        if (&item != selected() || item.page != manager_show_console || IsIconic(window) || !graphics_ready() ||
            scale < 1 || scale > 10 || display != item.session.display() || GetParent(display) != item.host) return;

        const LONG controls = item.session.controls();
        const DWORD pixels = item.session.display_size();
        if (!pixels || !(controls & Panel::video_ready) || (controls & (Panel::detached | Panel::fullscreen))) return;
        const bool actual = (controls & Panel::view_actual) != 0;
        const int factor = actual ? 1 : (int)scale;

        if (IsZoomed(window)) ShowWindow(window, SW_RESTORE);
        if (IsZoomed(window) || IsIconic(window)) return;
        const RECT work = win32_work_area(window);
        const POINT minimum = minimum_size(window);

        // Measure again if the toolbar wraps at the new width.
        for (int pass = 0; pass < 2; ++pass)
        {
            RECT outer, host, client;
            if (!GetWindowRect(window, &outer) || !GetClientRect(item.host, &host) ||
                !GetClientRect(window, &client) || IsRectEmpty(&host)) return;
            LONG width = outer.right - outer.left + LOWORD(pixels) * factor - host.right;
            LONG height = outer.bottom - outer.top + HIWORD(pixels) * factor - host.bottom;
            if (actual && height > work.bottom - work.top) width += win32_system_metric(SM_CXVSCROLL, dpi);
            if (library_visible)
            {
                // The machine list can occupy at most half the new client width.
                const int sidebar = splitter.left;
                const int rest = client.right - sidebar + width - (outer.right - outer.left);
                width += clamp(rest, px(library_min), px(library_width)) - sidebar;
            }
            if (actual && width > work.right - work.left) height += win32_system_metric(SM_CYHSCROLL, dpi);
            const SIZE size = { max(width, minimum.x), max(height, minimum.y) };
            if (!win32_set_dpi_bounds(window, outer, size, true) || size.cx == outer.right - outer.left) return;
        }
    }

    void watch_thumbnail(bool visible)
    {
        auto* item = selected();
        const DWORD pid = visible && !IsIconic(window) && graphics_ready() ?
            item->session.process_id() : 0;
        if (pid == thumbnail_pid) return;
        if (pid)
        {
            thumbnail_id = thumbnail_id == LONG_MAX ? 1 : thumbnail_id + 1;
            thumbnail_image = make_unique<win32_manager_thumbnail::image>();
        }
        else thumbnail_image.reset();
        for (const auto& machine : machines)
            machine->session.watch_thumbnail(pid && machine.get() == item ? thumbnail_id : 0);
        thumbnail_pid = pid;
        InvalidateRect(thumbnail, nullptr, FALSE);
    }

    bool save_notes(win32_manager_machine& item)
    {
        const bool pending = item.notes_pending;
        if (notes_id == item.id)
        {
            wstring text(GetWindowTextLengthW(notes), L'\0');
            if (!text.empty()) GetWindowTextW(notes, text.data(), (int)text.size() + 1);
            if (text != item.notes)
            {
                item.notes = move(text);
                item.notes_pending = true;
            }
        }
        if (item.notes_pending)
        {
            try
            {
                win32_library_save_notes(store, item.configuration, item.notes);
                item.notes_pending = false;
            }
            catch (const exception&) { /* Retain the draft for the next save. */ }
        }
        if (item.id == notes_id)
            SetWindowTextW(notes_label, item.notes_pending ? L"Notes (save failed)" : L"Machine notes");
        if (pending != item.notes_pending) refresh_status();
        return !item.notes_pending;
    }

    void bind_notes(win32_manager_machine* item)
    {
        if (item && notes_id == item->id) return;
        if (auto* previous = machine_by_id(notes_id)) save_notes(*previous);
        notes_id = 0;
        if (!item) return;
        try
        {
            if (!item->notes_pending) item->notes = win32_library_notes(store, item->configuration);
            if (!SetWindowTextW(notes, item->notes.c_str())) throw runtime_error("Unable to display notes.");
            notes_id = item->id;
            SetWindowTextW(notes_label, item->notes_pending ? L"Notes (save failed)" : L"Machine notes");
        }
        catch (const exception&)
        {
            SetWindowTextW(notes, L"");
            SetWindowTextW(notes_label, L"Notes unavailable");
        }
        EnableWindow(notes, notes_id && !closing);
    }

    bool confirm_notes(win32_manager_machine& item)
    {
        if (save_notes(item)) return true;
        release_input();
        const wstring message = L"Could not save notes for " + item.display_name() +
            L".\n\nYour edits are still in Machine details. Try again when the library is writable.";
        MessageBoxW(window, message.c_str(), L"Machine notes", MB_OK | MB_ICONWARNING);
        return false;
    }

    void show_inspector(bool visible)
    {
        const auto row = TreeView_GetSelection(hardware);
        const bool device = visible && show_tree && !preview_dirty && row &&
            row != TreeView_GetRoot(hardware) && row != console_node;
        ShowWindow(inspector, device ? SW_SHOWNA : SW_HIDE);
        ShowWindow(details, visible && !device ? SW_SHOWNA : SW_HIDE);
    }

    void draw_thumbnail(const DRAWITEMSTRUCT& draw)
    {
        FillRect(draw.hDC, &draw.rcItem, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (!thumbnail_image || !thumbnail_image->width || !thumbnail_image->height)
        {
            const auto* item = selected();
            if (!item) return;
            const auto text = item->session.running() && item->output_count == 0 ? L"No display" : item->state();
            RECT area = draw.rcItem;
            const int saved = SaveDC(draw.hDC);
            if (!saved) return;
            SelectObject(draw.hDC, font);
            SetBkMode(draw.hDC, TRANSPARENT);
            SetTextColor(draw.hDC, RGB(190, 200, 214));
            DrawTextW(draw.hDC, text, -1, &area, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
            RestoreDC(draw.hDC, saved);
            return;
        }
        const auto& image = *thumbnail_image;
        const int width = draw.rcItem.right, height = draw.rcItem.bottom;
        const double scale = min((double)width / image.width, (double)height / image.height);
        const int w = (int)(image.width * scale), h = (int)(image.height * scale);
        BITMAPINFO info = {};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), (LONG)image.width, -(LONG)image.height, 1, 32, BI_RGB };
        const int saved = SaveDC(draw.hDC);
        if (saved)
        {
            SetStretchBltMode(draw.hDC, HALFTONE);
            SetBrushOrgEx(draw.hDC, 0, 0, nullptr);
        }
        StretchDIBits(draw.hDC, (width - w) / 2, (height - h) / 2, w, h,
            0, 0, image.width, image.height, image.pixels, &info, DIB_RGB_COLORS, SRCCOPY);
        if (saved) RestoreDC(draw.hDC, saved);
    }

    void save_preference(const wchar_t* name, const wchar_t* value) const
    {
        error_code error;
        filesystem::create_directories(store, error);
        if (!error) WritePrivateProfileStringW(L"Window", name, value, layout_file.c_str());
    }

    template<size_t N>
    const manager_view_choice* view_preference(const wchar_t* name, const manager_view_choice (&choices)[N]) const
    {
        wchar_t text[32] = {};
        GetPrivateProfileStringW(L"Window", name, L"", text, _countof(text), layout_file.c_str());
        for (const auto& choice : choices)
            if (choice.setting && !_wcsicmp(text, choice.setting)) return &choice;
        return &choices[0];
    }

    bool window_flag(const wchar_t* name, bool fallback = false) const
    {
        wchar_t value[3] = {};
        GetPrivateProfileStringW(L"Window", name, L"", value, _countof(value), layout_file.c_str());
        if (!wcscmp(value, L"0")) return false;
        if (!wcscmp(value, L"1")) return true;
        return fallback;
    }

    void show_library(bool visible)
    {
        library_visible = visible;
        if (!visible && (GetFocus() == filter || GetFocus() == library))
            SetFocus(selected() ? machine_tabs : GetDlgItem(window, manager_add));
        for (HWND control : { filter, library, divider })
            ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
    }

    void save_layout() const
    {
        WINDOWPLACEMENT placement = { sizeof(placement) };
        if (!status || !GetWindowPlacement(window, &placement)) return;
        const RECT& r = placement.rcNormalPosition;
        wchar_t text[128];
        swprintf_s(text, L"%ld %ld %ld %ld %d", r.left, r.top, r.right, r.bottom, library_width);
        save_preference(L"Layout", text);
        const bool maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
            (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED));
        save_preference(L"Maximized", maximized ? L"1" : L"0");
    }

    void restore_layout()
    {
        picture = view_preference(L"Fit", picture_choices);
        capture = view_preference(L"CaptureOnClick", capture_choices);
        autofit = window_flag(L"Autofit");
        show_library(window_flag(L"Library", true));
        wchar_t text[128];
        const DWORD length = GetPrivateProfileStringW(L"Window", L"Layout", L"", text, _countof(text), layout_file.c_str());
        if (!length || length == _countof(text) - 1) return;

        // Keep the normal rectangle in Windows workspace coordinates, even when maximized.
        WINDOWPLACEMENT placement = { sizeof(placement) };
        if (!GetWindowPlacement(window, &placement)) return;
        RECT& r = placement.rcNormalPosition;
        int sidebar;
        wistringstream input(text);
        if (!(input >> r.left >> r.top >> r.right >> r.bottom >> sidebar) || !(input >> ws).eof() ||
            IsRectEmpty(&r) || (long long)r.right - r.left > SHRT_MAX || (long long)r.bottom - r.top > SHRT_MAX ||
            sidebar < library_min || sidebar > SHRT_MAX) return;
        library_width = sidebar;
        if (!MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) return;
        placement.showCmd = SW_HIDE;
        if (SetWindowPlacement(window, &placement)) win32_refit_window(window);
    }

    void layout()
    {
        if (!library || !status) return;
        RECT bounds = {};
        GetClientRect(window, &bounds);
        const int width = bounds.right, height = bounds.bottom;
        SendMessageW(status, SB_SETMINHEIGHT, px(20), 0);
        SendMessageW(status, WM_SIZE, 0, 0);
        RECT footer = {};
        GetWindowRect(status, &footer);
        const int footer_height = footer.bottom - footer.top;
        const int bar_width = max(1, width - px(12));
        MoveWindow(toolbar, px(6), px(3), bar_width, px(30), FALSE);
        SendMessageW(toolbar, TB_AUTOSIZE, 0, 0);
        // TB_GETMAXSIZE misses wrapped rows.
        RECT last = {};
        const int count = (int)SendMessageW(toolbar, TB_BUTTONCOUNT, 0, 0);
        if (count) SendMessageW(toolbar, TB_GETITEMRECT, count - 1, (LPARAM)&last);
        const int bar_height = max(px(30), (int)last.bottom);
        int top = bar_height + px(6);
        int tools_width = bar_width;
        if (last_panel.type != win32_manager_panel::kind::none)
        {
            const int panel_x = width - px(216), label_x = panel_x - px(180);
            const bool below = last.top >= px(30) || last.right + px(12) > label_x;
            const int y = below ? top : px(3);
            if (below) top += px(36);
            else tools_width = label_x - px(6);
            MoveWindow(panel_label, label_x, y, panel_x - label_x, px(30), TRUE);
            MoveWindow(panel, panel_x, y, px(208), px(30), TRUE);
        }
        MoveWindow(toolbar, px(6), px(3), tools_width, bar_height, TRUE);
        int left = 0;
        if (library_visible)
        {
            const int sidebar = clamp(px(library_width), px(library_min), max(px(library_min), width / 2));
            const int gap = px(33);
            MoveWindow(filter, px(6), top + px(3), sidebar - px(6), px(24), TRUE);
            MoveWindow(library, 0, top + gap, sidebar, max(1, height - top - gap - footer_height), TRUE);
            left = sidebar + px(5);
            splitter = { sidebar, top, left, height - footer_height };
            MoveWindow(divider, sidebar + px(2), top, px(1), splitter.bottom - top, TRUE);
        }
        const auto* current = selected();
        const int page = current ? current->page : manager_home;
        RECT tab = {};
        const int strip = TabCtrl_GetItemRect(machine_tabs, 0, &tab) ? tab.bottom + px(2) : px(30);
        const int page_width = max(1, width - left);
        MoveWindow(machine_tabs, left, top, page_width, strip, TRUE);
        const RECT content = { left, top + strip, width, height - footer_height };
        const int page_height = max(1L, content.bottom - content.top);
        const bool show_details = page == manager_show_details;
        const bool show_header = !current || show_details;
        const RECT page_bounds = show_header ? content : RECT{};
        if (!EqualRect(&page_background, &page_bounds))
        {
            InvalidateRect(window, &page_background, TRUE);
            page_background = page_bounds;
            InvalidateRect(window, &page_background, TRUE);
        }
        const int margin = show_details && page_width < px(660) ? px(12) : px(28);
        const int x = left + margin, line = max(margin + 2, page_width - 2 * margin);
        if (show_header)
        {
            const bool wrap = !current && line < px(400);
            const LONG_PTR style = GetWindowLongPtrW(heading, GWL_STYLE);
            const LONG_PTR title_style = wrap ? style & ~SS_ENDELLIPSIS : style | SS_ENDELLIPSIS;
            if (style != title_style) SetWindowLongPtrW(heading, GWL_STYLE, title_style);
            const int title_height = px(wrap ? 66 : 34);
            MoveWindow(heading, x, content.top + px(18), line, title_height, TRUE);
            const int y = content.top + px(20) + title_height;
            MoveWindow(subtitle, x, y, line, px(current ? 20 : 40), TRUE);
            if (!current)
            {
                MoveWindow(GetDlgItem(window, manager_new), x - px(8), y + px(50), min(line, px(380)), px(66), TRUE);
                MoveWindow(GetDlgItem(window, manager_add), x - px(8), y + px(122), min(line, px(380)), px(66), TRUE);
            }
        }
        ShowWindow(heading, show_header ? SW_SHOWNA : SW_HIDE);
        ShowWindow(subtitle, show_header ? SW_SHOWNA : SW_HIDE);
        for (const auto& item : machines)
        {
            MoveWindow(item->host, content.left, content.top, page_width, page_height, TRUE);
            ShowWindow(item->host, item.get() == current && page == manager_show_console ? SW_SHOWNA : SW_HIDE);
            fit_display(*item);
        }
        const bool show_hardware = show_details && !preview_dirty &&
            (show_tree ? !config_preview.tree.rows.empty() : !config_preview.summary.empty());
        const bool show_modules = show_hardware && last_panel.type == win32_manager_panel::kind::ruby;
        if (show_details)
        {
            const int y = content.top + px(84), bottom = content.bottom;
            const int column = min(px(380), (line - margin) * 55 / 100);
            for (int id : { manager_start, manager_resume })
                MoveWindow(GetDlgItem(window, id), x - px(8), y, column, px(40), TRUE);
            MoveWindow(GetDlgItem(window, manager_settings), x - px(8), y + px(42), column, px(40), TRUE);

            const int tree_top = y + px(94);
            const int notes_height = clamp((bottom - tree_top) / 3, px(48), px(110));
            const int notes_top = bottom - px(12) - notes_height;
            const int space = max(1, notes_top - px(26) - tree_top);
            const int modules = show_modules ? min(px(150), space * 3 / 5) : 0;
            MoveWindow(show_tree ? hardware : devices, x, tree_top, column, space - modules, TRUE);
            if (!show_tree)
            {
                const int label = column * 45 / 100;
                ListView_SetColumnWidth(devices, 0, label);
                ListView_SetColumnWidth(devices, 1, max(1, column - label - win32_system_metric(SM_CXVSCROLL, dpi) - px(4)));
            }
            if (show_modules) MoveWindow(module_leds, x, tree_top + space - modules, column, modules, TRUE);
            MoveWindow(notes_label, x, notes_top - px(20), column, px(18), TRUE);
            MoveWindow(notes, x, notes_top, column, notes_height, TRUE);

            const int right = x + column + margin, available = line - column - margin;
            const int preview = min({ available, px(400), max(1, (bottom - y) * 2 / 3) });
            MoveWindow(thumbnail, right, y, preview, preview * 3 / 4, TRUE);
            const int info = y + preview * 3 / 4 + px(12);
            for (HWND field : { details, inspector })
                MoveWindow(field, right, info, available, max(1, bottom - info - px(12)), TRUE);
        }
        ShowWindow(notes_label, show_details ? SW_SHOWNA : SW_HIDE);
        ShowWindow(notes, show_details ? SW_SHOWNA : SW_HIDE);
        ShowWindow(hardware, show_hardware && show_tree ? SW_SHOWNA : SW_HIDE);
        ShowWindow(devices, show_hardware && !show_tree ? SW_SHOWNA : SW_HIDE);
        ShowWindow(module_leds, show_modules ? SW_SHOWNA : SW_HIDE);
        ShowWindow(thumbnail, show_details ? SW_SHOWNA : SW_HIDE);
        watch_thumbnail(show_details && IsWindowVisible(thumbnail));
        show_inspector(show_details);
        MoveWindow(output, content.left, content.top, page_width, page_height, TRUE);
        ShowWindow(output, page == manager_show_log ? SW_SHOWNA : SW_HIDE);
    }

    void set_machine_page(win32_manager_machine& item, int page)
    {
        if (item.page == page) return;
        item.page = page;
        if (item.id != selected_id) return;
        bind_notes(page == manager_show_details ? &item : nullptr);
        preview_dirty = true;
        layout();
        const HWND focus = GetFocus();
        if (IsChild(window, focus) && !IsWindowVisible(focus)) SetFocus(machine_tabs);
    }

    void select_page(int page)
    {
        auto* item = selected();
        if (!item || item->page == page) return;
        item->session.send(win32_manager_release);
        set_machine_page(*item, page);
        SetFocus(machine_tabs);
        refresh(); update_output();
    }

    /** Group devices by icon, preserving configuration order within each group. **/
    bool populate_devices()
    {
        if (!ListView_DeleteAllItems(devices)) return false;
        int image = 0;
        for (int icon : manager_device_icons)
        {
            for (auto& row : config_preview.summary)
            {
                if (row.icon != icon) continue;
                LVITEMW entry = {};
                entry.mask = LVIF_TEXT | LVIF_IMAGE;
                entry.iItem = ListView_GetItemCount(devices);
                entry.iImage = image;
                entry.pszText = row.name.data();
                if (SendMessageW(devices, LVM_INSERTITEMW, 0, (LPARAM)&entry) == -1) return false;
                entry.iSubItem = 1;
                entry.pszText = row.value.data();
                if (!SendMessageW(devices, LVM_SETITEMTEXTW, entry.iItem, (LPARAM)&entry)) return false;
            }
            ++image;
        }
        return true;
    }

    void rebuild_hardware()
    {
        console_node = nullptr;
        TreeView_DeleteAllItems(hardware);
        SetWindowTextW(inspector, L"");
        auto* item = selected();
        config_preview = item ? manager_configuration_preview(item->configuration) : manager_config_preview{};
        if (item && !item->session.running())
        {
            item->devices = config_preview.devices;
            if (item->enclosure != config_preview.enclosure)
            {
                item->enclosure = config_preview.enclosure;
                InvalidateRect(library, nullptr, FALSE);
            }
        }

        if (!populate_devices())
        {
            config_preview.summary.clear();
            config_preview.details += L"\r\nDevice list unavailable. See View > Hardware tree.";
        }
        const auto handles = config_preview.tree.populate(hardware);
        if (handles.empty())
        {
            config_preview.tree.rows.clear();
            config_preview.details += L"\r\nHardware tree unavailable.";
        }
        preview_dirty = false;
        if (!config_preview.tree.rows.empty()) TreeView_SelectItem(hardware, handles[1]);
        layout();
    }

    void update_details()
    {
        if (current_page() != manager_show_details) return;
        if (preview_dirty) rebuild_hardware();
        // Display #0 is a runtime binding. Onboard graphics may have no device row.
        const bool graphics = graphics_ready();
        if (graphics && !console_node && !config_preview.tree.rows.empty())
        {
            TVINSERTSTRUCTW insert = {};
            insert.hParent = TreeView_GetRoot(hardware);
            insert.hInsertAfter = TVI_FIRST;
            insert.item.mask = TVIF_TEXT;
            insert.item.pszText = const_cast<LPWSTR>(L"Display #0 (Console)");
            console_node = (HTREEITEM)SendMessageW(hardware, TVM_INSERTITEMW, 0, (LPARAM)&insert);
        }
        else if (!graphics && console_node)
        {
            TreeView_DeleteItem(hardware, console_node);
            console_node = nullptr;
            show_inspector(true);
        }
        wstring text;
        if (const auto* item = selected())
        {
            text = L"Machine: " + item->display_name() + L"\r\nState: " + item->state();
            if (item->session.running())
            {
                text += L"\r\nProcess ID: " + to_wstring(item->session.process_id());
                const auto serial = item->session.serial_hint(item->waiting_port);
                if (!serial.empty()) text += L"\r\n" + serial;
            }
            else if (item->completed) text += L"\r\nLast exit code: " + to_wstring(item->session.exit_code());
            if (item->output_count >= 0) text += L"\r\nGraphics outputs: " + to_wstring(item->output_count);
            if (item->session.running() && item->suspend == win32_suspend::unsupported)
                text += L"\r\nSuspend requires a single-CPU ES40, file-backed drives and either S3 graphics or a serial0 console.";
            text += config_preview.details + L"\r\nConfiguration: " + item->configuration.wstring() +
                L"\r\nWorking folder: " + item->configuration.parent_path().wstring() + L"\r\n";
            if (item->saved && !item->session.running()) text += L"\r\n" + win32_config_text(item->saved.message()) + L"\r\n";
            if (!item->failure.empty()) text += L"\r\n" + item->failure + L"\r\n";
            if (!item->log.empty()) text += L"\r\nSession log: " + item->log.wstring() + L"\r\n";
            if (!config_preview.tree.rows.empty()) text += L"\r\n" + config_preview.tree.rows.front().inspector;
            if (!config_preview.tree.paths.empty()) text += L"\r\nConfigured device paths:\r\n" + config_preview.tree.paths;
            text += L"\r\nConfiguration preview (use Settings to edit):\r\n\r\n" + config_preview.text;
        }
        if (text == last_details) return;
        last_details = text;
        InvalidateRect(thumbnail, nullptr, FALSE);
        SetWindowTextW(details, text.c_str());
    }

    static wstring panel_hex(unsigned char code, bool single = false)
    {
        constexpr wchar_t hex[] = L"0123456789ABCDEF";
        wstring text;
        if (!single) text += hex[code >> 4];
        text += hex[code & 15];
        return text;
    }

    static wstring panel_lights(unsigned lit, int count)
    {
        wstring text;
        for (int bit = count - 1; bit >= 0; --bit)
            text += (lit & (1u << bit)) ? L'\u25cf' : L'\u25cb';
        return text;
    }

    void update_panel()
    {
        const auto* item = selected();
        using kind = win32_manager_panel::kind;
        const auto value = item ? item->session.panel_reading() : win32_manager_panel::reading{};
        if (value == last_panel) return;

        const wchar_t* label = L"";
        int lights = 0;
        switch (value.type)
        {
        case kind::none: break;
        case kind::es40: label = L"ES40 operator panel"; break;
        case kind::jensen: label = L"Jensen LEDs (3-0)"; lights = 4; break;
        case kind::pelican: label = L"Pelican LEDs (7-0)"; lights = 8; break;
        case kind::sandpiper: label = L"Sandpiper rear LEDs (7-0)"; lights = 8; break;
        case kind::flamingo: label = L"Flamingo diagnostics"; break;
        case kind::ruby: label = L"Ruby Gbus$LEDs (slots 0-5)"; break;
        }

        wstring text;
        const bool visible = value.type != kind::none;
        if (value.type == kind::es40)
            text.assign(value.text.begin(), value.text.end());
        else if (value.type == kind::ruby)
        {
            // CPU declaration order need not match the physical LSB slots.
            wstring rows = L"  CPU module   Hex   LEDs 7-0";
            for (size_t slot = 0; slot < value.ruby_leds.size(); ++slot)
            {
                const auto code = value.ruby_leds[slot];
                const wstring raw = value.populated(slot) ? panel_hex(code) : L"--";
                if (slot) text += L' ';
                text += raw;
                rows += L"\r\n  LSB slot " + to_wstring(slot) + L"   " + raw + L"    ";
                // Gbus$LEDs is active low (EK-KN7AA-TM, Table 7-4).
                rows += value.populated(slot) ? panel_lights(~code, 8) : L"Empty";
            }
            const auto first = SendMessageW(module_leds, EM_GETFIRSTVISIBLELINE, 0, 0);
            SetWindowTextW(module_leds, rows.c_str());
            if (first) SendMessageW(module_leds, EM_LINESCROLL, 0, first);
        }
        else if (visible)
        {
            text = panel_hex(value.code, lights == 4);
            if (lights) text += L"  " + panel_lights(value.code, lights);
        }

        const bool was_visible = last_panel.type != kind::none;
        const bool modules_changed = (value.type == kind::ruby) != (last_panel.type == kind::ruby);
        if (modules_changed && last_panel.type == kind::ruby) SetWindowTextW(module_leds, L"");
        if (value.type != last_panel.type) SetWindowTextW(panel_label, label);
        last_panel = value;
        SetWindowTextW(panel, text.c_str());
        if (visible != was_visible || modules_changed)
        {
            layout();
            ShowWindow(panel_label, visible ? SW_SHOWNA : SW_HIDE);
            ShowWindow(panel, visible ? SW_SHOWNA : SW_HIDE);
        }
    }

    /** Reserve the right edge for the state, even when the name is long. **/
    LRESULT draw_library(const NMCUSTOMDRAW& draw) const
    {
        if (draw.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (draw.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
        const auto* item = machine_by_id(draw.lItemlParam);
        if (!item) return CDRF_DODEFAULT;

        RECT row = {}, label = {};
        GetClientRect(library, &row);
        if (!TreeView_GetItemRect(library, (HTREEITEM)draw.dwItemSpec, &label, TRUE)) return CDRF_DODEFAULT;
        row.top = label.top;
        row.bottom = label.bottom;
        const bool selected = (draw.uItemState & CDIS_SELECTED) != 0;
        const bool focused = selected && GetFocus() == library;
        FillRect(draw.hdc, &row, GetSysColorBrush(focused ? COLOR_HIGHLIGHT : selected ? COLOR_BTNFACE : COLOR_WINDOW));
        const int size = px(library_icon_size);
        ImageList_Draw(library_images, (int)item->enclosure, draw.hdc, label.left - size, row.top, ILD_TRANSPARENT);

        int image;
        const auto* state = item->state(&image);
        SIZE extent = {};
        GetTextExtentPoint32W(draw.hdc, state, lstrlenW(state), &extent);
        RECT status = {row.right - px(8) - extent.cx, row.top, row.right - px(8), row.bottom};
        label.left += px(3);
        label.right = status.left - px(8);
        if (image != I_IMAGENONE && label.right - label.left >= size + px(24))
        {
            ImageList_Draw(library_images, image, draw.hdc, status.left - size, row.top, ILD_TRANSPARENT);
            label.right -= size;
        }
        const int mode = SetBkMode(draw.hdc, TRANSPARENT);
        const bool hot = (draw.uItemState & CDIS_HOT) != 0;
        const auto color = SetTextColor(draw.hdc, GetSysColor(focused ? COLOR_HIGHLIGHTTEXT : hot ? COLOR_HOTLIGHT : COLOR_WINDOWTEXT));
        const UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
        DrawTextW(draw.hdc, item->display_name().c_str(), -1, &label, format | DT_END_ELLIPSIS);
        DrawTextW(draw.hdc, state, -1, &status, format | DT_RIGHT);
        SetTextColor(draw.hdc, color);
        SetBkMode(draw.hdc, mode);
        if (focused) DrawFocusRect(draw.hdc, &row);
        return CDRF_SKIPDEFAULT;
    }

    bool can_manage(const win32_manager_machine* item) const
    {
        return item && !closing && !item->session.running() && !item->settings.running();
    }

    bool can_halt(const win32_manager_machine* item) const
    {
        return item && !closing && !item->resuming && !item->suspending() &&
            item->session.running() && !item->session.stopping() && win32_halt::available(item->halt);
    }

    bool command_enabled(const manager_command& command) const
    {
        if (command.action) return command_ready(command.action);
        const auto* item = selected();
        const bool available = item && !item->saved && !closing;
        error_code error;
        switch (command.id)
        {
        case manager_new:
        case manager_add: return !closing;
        case manager_copy:
        case manager_edit_text:
        case manager_start: return can_manage(item) && !item->saved;
        case manager_show_console:
        case manager_show_details:
        case manager_show_log:
        case manager_rename:
        case manager_close_tab: return item && !closing;
        case manager_show_tree: return current_page() == manager_show_details && !closing;
        case manager_remove: return can_manage(item);
        case manager_resume:
        case manager_discard: return can_manage(item) && item->saved.recoverable();
        case manager_halt: return can_halt(item);
        case manager_suspend: return item && item->can_suspend() && !closing;
        case manager_settings: return available && !item->session.running();
        case manager_stop: return item && !item->suspending() && item->session.running() &&
            (!item->session.stopping() || item->restart);
        case manager_restart: return available && !item->resuming && !item->suspending() &&
            item->session.running() && !item->session.stopping();
        case manager_force_stop: return item && item->session.running();
        case manager_folder: return item != nullptr;
        case manager_open_log: return item && !item->log.empty() && filesystem::is_regular_file(item->log, error);
        case manager_copy_screen:
        case manager_save_screen: return command_ready(win32_manager_copy_screen);
        case manager_show_library:
        case manager_autofit:
        case manager_exit:
        case manager_about: return true;
        default: return false;
        }
    }

    void refresh()
    {
        if (!window) return;
        auto* item = selected();
        EnableWindow(notes, notes_id && !closing);
        if (item) item->saved = win32_saved_session(item->configuration);
        update_tab_images();
        const bool on_details = item && item->page == manager_show_details;
        if (!item || on_details)
        {
            SetWindowTextW(heading, item ? item->display_name().c_str() : ES40_MANAGER_NAME);
            SetWindowTextW(subtitle, item ? item->state() : L"Run DEC Alpha systems here. "
                L"Each has its own console, settings and session log.");
        }
        const int launch = item && !item->session.running() && item->saved.recoverable() ? manager_resume : manager_start;
        for (const auto& link : links)
        {
            const bool home = link.id == manager_new || link.id == manager_add;
            const bool show = home ? !item : on_details && (link.id == launch || link.id == manager_settings);
            if (!show && GetFocus() == link.button) SetFocus(machine_tabs);
            ShowWindow(link.button, show ? SW_SHOWNA : SW_HIDE);
        }
        const HMENU menu = GetMenu(window);
        for (const auto& command : manager_commands)
        {
            if (!command.id) continue;
            if (command.id == manager_halt)
            {
                const HMENU machine = GetSubMenu(menu, machine_menu);
                const bool present = GetMenuState(machine, command.id, MF_BYCOMMAND) != UINT(-1);
                if (!item || item->halt == win32_halt::unsupported)
                {
                    if (present) RemoveMenu(machine, command.id, MF_BYCOMMAND);
                    continue;
                }
                if (!present) InsertMenuW(machine, manager_restart, MF_BYCOMMAND | MF_STRING, command.id, command.caption);
            }
            const bool enabled = command_enabled(command);
            SendMessageW(toolbar, TB_ENABLEBUTTON, command.id, enabled);
            if (HWND button = GetDlgItem(window, command.id))
            {
                if (!enabled && GetFocus() == button) SetFocus(machine_tabs);
                EnableWindow(button, enabled);
            }
            if (menu) EnableMenuItem(menu, command.id, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
        }
        if (menu)
        {
            using Panel = win32_manager_panel;
            const LONG controls = console_ready(item) ? item->session.controls() : 0;
            const HMENU view = GetSubMenu(menu, view_menu);
            if (controls & Panel::video_ready)
            {
                int mode = manager_fit;
                if (controls & Panel::view_fill) mode = manager_fill;
                if (controls & Panel::view_actual) mode = manager_actual;
                CheckMenuRadioItem(view, manager_fit, manager_actual, mode, MF_BYCOMMAND);
            }
            else
            {
                for (int id = manager_fit; id <= manager_actual; ++id)
                    CheckMenuItem(view, id, MF_BYCOMMAND | MF_UNCHECKED);
            }
            CheckMenuItem(view, manager_capture_on_click, MF_BYCOMMAND |
                (controls & Panel::capture_on_click ? MF_CHECKED : MF_UNCHECKED));
            check_views(controls);
            CheckMenuItem(view, manager_autofit, MF_BYCOMMAND | (autofit ? MF_CHECKED : MF_UNCHECKED));
            CheckMenuRadioItem(all_machines, manager_machine_fit, manager_all_actual, picture->id, MF_BYCOMMAND);
            CheckMenuRadioItem(all_machines, manager_machine_capture, manager_no_capture, capture->id, MF_BYCOMMAND);
        }
        DrawMenuBar(window);
        const wstring title = item ? item->display_name() + L" - " ES40_MANAGER_NAME : ES40_MANAGER_NAME;
        SetWindowTextW(window, title.c_str());
        update_panel();
        InvalidateRect(library, nullptr, FALSE);
        for (const auto& machine : machines) InvalidateRect(machine->host, nullptr, TRUE);
        refresh_status();
        update_details();
    }

    /** Keep the device parts in the same order as the activity readings. **/
    void update_activity(bool force = false)
    {
        using Activity = win32_manager_activity;
        const auto* item = closing ? nullptr : selected();
        Activity::reading value{};
        if (item) value = item->output_count < 0 ? item->devices : item->session.activity();
        if (!force && value == last_activity) return;
        last_activity = value;

        RECT bounds = {};
        GetClientRect(status, &bounds);
        const int grip = px(4) + (IsZoomed(window) ? 0 : win32_system_metric(SM_CXVSCROLL, dpi));
        const int count = (item ? 1 : 0) + (int)count_if(value.begin(), value.end(),
            [](auto state) { return state != Activity::absent; });
        int edges[Activity::count + 4];
        const int right = max(2, (int)bounds.right - grip - count * px(28));
        edges[0] = max(1, right - px(110));
        edges[1] = right;
        for (int i = 0; i < count; ++i) edges[i + 2] = right + (i + 1) * px(28);
        edges[count + 2] = -1;
        SendMessageW(status, SB_SETPARTS, count + 3, (LPARAM)edges);

        int part = 2;
        const auto indicator = [&](int kind, bool active, const wchar_t* tip, int command = 0)
        {
            const auto icon = status_icons[2 * kind + active];
            status_actions[part] = icon ? command : 0;
            SendMessageW(status, SB_SETTEXTW, part | SBT_NOBORDERS, (LPARAM)L"");
            SendMessageW(status, SB_SETICON, part, (LPARAM)icon);
            SendMessageW(status, SB_SETTIPTEXTW, part, (LPARAM)tip);
            ++part;
        };
        if (item)
        {
            const bool media = command_ready(win32_manager_media);
            const wchar_t* tips[] = { L"Disk activity", media ? L"CD-ROM. Click to change media." : L"CD-ROM",
                media ? L"Floppy. Click to change media." : L"Floppy", L"Network activity" };
            for (int i = 0; i < Activity::count; ++i)
                if (value[i] != Activity::absent)
                    indicator(i, value[i] == Activity::active, tips[i],
                        media && (i == Activity::cdrom || i == Activity::floppy) ? manager_media : 0);

            const bool captured = command_ready(win32_manager_release);
            const bool capture = command_ready(win32_manager_capture);
            indicator(Activity::count, captured, captured ? L"Input captured by the guest." :
                capture ? L"Click to give the guest the keyboard and mouse." : L"Input capture unavailable.",
                capture ? manager_capture : 0);
        }
        // The resize grip may have been an indicator on the previous machine.
        status_actions[part] = 0;
        SendMessageW(status, SB_SETICON, part, 0);
        SendMessageW(status, SB_SETTIPTEXTW, part, (LPARAM)L"");
    }

    void refresh_status()
    {
        wstring size;
        wstring text = machines.empty() ? L"Set up a machine or drop a .cfg file here." :
            library_visible ? L"Choose a machine from the list." :
            L"Choose View > Machine list to reopen a machine.";
        if (const auto* item = selected())
        {
            using Panel = win32_manager_panel;
            text = item->display_name() + L"  |  " + item->state();
            if (item->output_count > 0 && item->dimensions)
                size = to_wstring(LOWORD(item->dimensions)) + L" x " + to_wstring(HIWORD(item->dimensions));
            const LONG controls = console_ready(item) ? item->session.controls() : 0;
            if (item->halt == win32_halt::requested) text = L"Requesting a hardware halt.";
            else if (item->halt == win32_halt::pending) text = L"Waiting for firmware to acknowledge the Halt switch.";
            else if (!item->failure.empty()) text = item->failure;
            else if (item->screen_status && !item->session.stopping()) text = item->screen_status;
            else if (can_halt(item) && item->halt == win32_halt::expired) text = L"No Halt acknowledgement. Check the firmware and console.";
            else if (can_halt(item) && item->halt == win32_halt::busy) text = L"Machine busy. Retry Halt when the guest is running.";
            else if (item->halt == win32_halt::masked) text += L"  |  Ctrl/P halt is disabled on UART0A.";
            else if (item->halt == win32_halt::asserted) text += L"  |  A halt request is already latched.";
            else if (item->waiting_port >= 0 || item->output_count == 0)
            {
                const auto serial = item->session.serial_hint(item->waiting_port);
                if (!serial.empty()) text += L"  |  " + serial;
            }
            else if (controls & Panel::captured) text = L"Input captured by the guest.";
            else if (controls & Panel::fullscreen) text += L"  |  Full screen";
            else if (controls & Panel::detached) text += L"  |  Console in own window";
            else if (controls & Panel::focused) text += L"  |  Guest focused";
            else if (item->page == manager_show_console && command_ready(win32_manager_capture))
                text += controls & Panel::capture_on_click ? L"  |  Click the screen to capture input." :
                    L"  |  Click the pointer icon to capture input.";
        }
        for (const auto& item : machines)
            if (item->notes_pending) { text = L"Unsaved notes for " + item->display_name() + L"  |  " + text; break; }
        if (closing == close_suspend) text = L"Suspending all running machines before close.";
        if (closing == close_stop) text = L"Stopping before close. Machine > Force Stop remains available.";
        update_activity(true);
        SendMessageW(status, SB_SETTEXTW, SBT_NOBORDERS, (LPARAM)text.c_str());
        SendMessageW(status, SB_SETTIPTEXTW, 0, (LPARAM)text.c_str());
        SendMessageW(status, SB_SETTEXTW, 1 | SBT_NOBORDERS, (LPARAM)size.c_str());
    }

    void update_output()
    {
        if (current_page() != manager_show_log) return;
        wstring text;
        if (const auto* item = selected())
        {
            text = item->failure;
            if (!text.empty()) text += L"\r\n";
            text += manager_read_log(item->log);
            if (text.empty()) text = item->session.running() ? L"Waiting for session output..." :
                item->log.empty() ? L"Start this machine to create a session log." : L"No session output is available.";
        }
        if (output_id == selected_id && text == last_output) return;
        output_id = selected_id;
        last_output = text;
        SetWindowTextW(output, text.c_str());
        SendMessageW(output, EM_SETSEL, (WPARAM)text.size(), (LPARAM)text.size());
        SendMessageW(output, EM_SCROLLCARET, 0, 0);
    }

    void open_machine_path(bool log)
    {
        const auto* item = selected();
        if (!item) return;
        release_input();
        const auto path = log ? item->log : item->configuration.parent_path();
        if (log && (path.empty() || !filesystem::is_regular_file(path)))
            throw runtime_error("No session log is available for this machine.");
        const wstring argument = L"\"" + path.wstring() + L"\"";
        const auto result = ShellExecuteW(window, L"open", log ? L"notepad.exe" : path.c_str(),
            log ? argument.c_str() : nullptr, nullptr, SW_SHOWNORMAL);
        if ((INT_PTR)result <= 32) throw runtime_error(log ? "Unable to open the session log." : "Unable to open the machine folder.");
    }

    void report(const char* message) noexcept
    {
        release_input();
        try { MessageBoxW(window, win32_config_text(message).c_str(), ES40_MANAGER_NAME, MB_OK | MB_ICONERROR); }
        catch (...) { MessageBoxW(window, L"An unexpected manager error occurred.", ES40_MANAGER_NAME, MB_OK | MB_ICONERROR); }
    }

    void rebuild_library()
    {
        changing_selection = true;
        struct rebuild_guard
        {
            bool& changing;
            HWND list;
            ~rebuild_guard()
            {
                if (list) { SendMessageW(list, WM_SETREDRAW, TRUE, 0); InvalidateRect(list, nullptr, TRUE); }
                changing = false;
            }
        } guard{changing_selection, library_visible ? library : nullptr};
        if (library_visible) SendMessageW(library, WM_SETREDRAW, FALSE, 0);
        wchar_t query[256] = {};
        GetWindowTextW(filter, query, _countof(query));
        for (const auto& item : machines) item->library_row = nullptr;
        TreeView_DeleteAllItems(library);
        const auto insert = [&](HTREEITEM parent, const wchar_t* name, LPARAM id, manager_icon icon)
        {
            TVINSERTSTRUCTW row = {};
            row.hParent = parent;
            row.hInsertAfter = TVI_LAST;
            row.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
            row.item.lParam = id;
            row.item.pszText = const_cast<LPWSTR>(name);
            row.item.iImage = row.item.iSelectedImage = (int)icon;
            const auto handle = (HTREEITEM)SendMessageW(library, TVM_INSERTITEMW, 0, (LPARAM)&row);
            if (!handle) throw runtime_error("Unable to display the machine library.");
            return handle;
        };
        const auto root = insert(TVI_ROOT, L"Machines", 0, manager_icon::home);
        for (const auto& item : machines)
        {
            const wstring name = item->display_name();
            if (*query && FindStringOrdinal(FIND_FROMSTART, name.c_str(), -1, query, -1, TRUE) < 0) continue;
            item->library_row = insert(root, name.c_str(), item->id, item->enclosure);
        }
        TreeView_Expand(library, root, TVE_EXPAND);
    }

    void select(LPARAM id, bool rebuild = false)
    {
        auto* item = machine_by_id(id);
        const int tab = item ? open_tab(*item) : 0;
        bind_notes(item && item->page == manager_show_details ? item : nullptr);
        if (id != selected_id)
        {
            cancel_tab_drag();
            if (auto* old = selected()) old->session.send(win32_manager_release);
            const HWND focus = GetFocus();
            if (focus != library && IsChild(window, focus)) SetFocus(machine_tabs);
            selected_id = id;
        }
        TabCtrl_SetCurSel(machine_tabs, tab);
        sync_library(rebuild);
        preview_dirty = true;
        layout(); refresh(); update_output();
    }

    void sync_library(bool rebuild)
    {
        if (rebuild) rebuild_library();
        const auto* item = selected();
        const auto row = item ? item->library_row : TreeView_GetRoot(library);
        changing_selection = true;
        TreeView_SelectItem(library, row);
        if (row) TreeView_EnsureVisible(library, row);
        changing_selection = false;
    }

    LPARAM load_configuration(const filesystem::path& path, bool save)
    {
        const filesystem::path configuration = filesystem::absolute(path).lexically_normal();
        if (save && !filesystem::is_regular_file(configuration)) throw runtime_error("The configuration file is missing.");
        for (const auto& machine : machines)
        {
            if (!win32_library_same_configuration(machine->configuration, configuration)) continue;
            if (save) win32_library_update(store, configuration, true);
            machine->reload_enclosure();
            return machine->id;
        }
        auto item = make_unique<win32_manager_machine>();
        // Re-adding the same configuration must not revive a pending request.
        if (last_machine_id == MAXLONG_PTR) throw runtime_error("No machine IDs available.");
        item->id = ++last_machine_id;
        item->owner = this; item->configuration = configuration;
        try { item->name = win32_library_name(store, configuration); }
        catch (const exception&) { /* Keep the filename if metadata is unavailable. */ }
        item->reload_enclosure();
        item->host = CreateWindowExW(0, win32_manager_host_class, item->display_name().c_str(), WS_CHILD | WS_TABSTOP |
            WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 1, 1, window, nullptr, GetModuleHandleW(nullptr), item.get());
        if (!item->host) throw runtime_error("Unable to create the console host.");
        machines.reserve(machines.size() + 1);
        if (save) win32_library_update(store, configuration, true);
        machines.push_back(move(item));
        return machines.back()->id;
    }

    void add_configuration(const filesystem::path& path, bool save = true)
    {
        if (!closing) select(load_configuration(path, save), true);
    }

    void drop_files(HDROP drop)
    {
        struct drop_guard
        {
            HDROP files;
            ~drop_guard() { DragFinish(files); }
        } guard{drop};
        if (closing || !IsWindowEnabled(window)) return;
        release_input();
        UINT skipped = 0;
        wstring failures;
        const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        for (UINT i = 0; i < count; ++i)
        {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            wstring name(length, L'\0');
            try
            {
                if (!length || DragQueryFileW(drop, i, name.data(), length + 1) != length)
                    throw runtime_error("Unable to read the dropped path.");
                const filesystem::path path(name);
                if (_wcsicmp(path.extension().c_str(), L".cfg"))
                    throw runtime_error("Only .cfg files can be dropped here.");
                if (!filesystem::is_regular_file(path) || !manager_configuration_preview(path, true).parsed)
                    throw runtime_error("Unable to read a machine configuration from this file.");
                add_configuration(path);
            }
            catch (const exception& error)
            {
                if (++skipped <= 3)
                    failures += L"\n\n" + filesystem::path(name).filename().wstring() + L"\n" + win32_config_text(error.what());
            }
        }
        if (skipped > 3) failures += L"\n\nAdditional files skipped: " + to_wstring(skipped - 3);
        if (skipped)
            MessageBoxW(window, (L"Could not add these files." + failures).c_str(), L"Add machines", MB_OK | MB_ICONWARNING);
    }

    void rename_machine()
    {
        release_input();
        if (!library_visible) SendMessageW(window, WM_COMMAND, manager_show_library, 0);
        const auto* item = selected();
        if (!item) return;
        if (!item->library_row) SetWindowTextW(filter, L"");
        if (!item->library_row) return;
        SetFocus(library);
        TreeView_EnsureVisible(library, item->library_row);
        renaming_id = selected_id;
        if (!SendMessageW(library, TVM_EDITLABELW, 0, (LPARAM)item->library_row)) renaming_id = 0;
    }

    void finish_rename(const wchar_t* label)
    {
        auto* item = machine_by_id(exchange(renaming_id, 0));
        if (!item || !label || closing) return;
        wstring name = label;
        name.erase(0, name.find_first_not_of(L" \t"));
        name.erase(name.find_last_not_of(L" \t") + 1);
        if (name == manager_machine_name(item->configuration)) name.clear();
        if (name == item->name) return;

        win32_library_rename(store, item->configuration, name);
        item->name = move(name);
        SetWindowTextW(item->host, item->display_name().c_str());
        if (item->session.controls() & win32_manager_panel::detached) item->session.send(win32_manager_rename);
        for (int i = 0; i < TabCtrl_GetItemCount(machine_tabs); ++i)
        {
            const auto* machine = machine_by_id(tab_id(i));
            if (!machine) continue;
            wstring title = tab_title(*machine);
            TCITEMW tab = {};
            tab.mask = TCIF_TEXT;
            tab.pszText = title.data();
            SendMessageW(machine_tabs, TCM_SETITEMW, i, (LPARAM)&tab);
        }
        // Reapply the filter after the list finishes editing the row.
        PostMessageW(window, WM_COMMAND, MAKEWPARAM(manager_filter, EN_CHANGE), (LPARAM)filter);
        refresh();
    }

    void remove_configuration()
    {
        const auto* item = selected();
        if (!can_manage(item)) return;
        const auto id = item->id;
        const wstring prompt = L"Remove this machine from the library?\n\n" + item->configuration.wstring() +
            L"\n\nIts files will remain on disk.";
        release_input();
        if (MessageBoxW(window, prompt.c_str(), L"Remove machine", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;

        // The dialog can pump changes to the library and the selected machine.
        const auto target = find_if(machines.begin(), machines.end(), [id](const auto& entry) { return entry->id == id; });
        if (!window || target == machines.end() || !can_manage(target->get())) return;
        if (!confirm_notes(**target)) return;
        win32_library_update(store, (*target)->configuration, false);
        const auto next = remove_tab(id);
        machines.erase(target);
        select(next, true);
    }

    bool create_configuration(const filesystem::path& configuration, const wchar_t* title,
        const string& bytes, const vector<manager_companion>& companions = {})
    {
        bool created = false;
        try
        {
            win32_library_update(store, configuration, true, [&](const auto& library) {
                manager_check_library_paths(configuration, companions, library);
                manager_write_configuration(configuration, bytes, companions);
                created = true;
            });
            add_configuration(configuration, false);
            return true;
        }
        catch (const exception& error)
        {
            if (!created) throw;
            const wstring message = L"The configuration was created at:\r\n" + configuration.wstring() +
                L"\r\n\r\nUnable to finish adding it to the library. Use Add to select it.\r\n\r\n" + win32_config_text(error.what());
            MessageBoxW(window, message.c_str(), title, MB_OK | MB_ICONERROR);
            return false;
        }
    }

    void choose_configuration()
    {
        if (closing) return;
        release_input();
        const auto path = manager_choose_file(window, L"Add machine configuration", manager_config_filter);
        if (!path.empty() && IsWindow(window)) add_configuration(path);
    }

    void new_machine()
    {
        if (closing) return;
        release_input();
        manager_new_machine_dialog dialog;
        for (const auto& item : machines) dialog.library.push_back(item->configuration);
        const HWND focus = GetFocus();
        if (!dialog.show(window))
        {
            if (focus == GetDlgItem(window, manager_new) && IsWindowVisible(focus)) SetFocus(focus);
            return;
        }
        if (closing || !IsWindow(window)) return;
        const auto& configuration = dialog.configuration;
        const auto& settings = dialog.current->settings;
        const manager_machine_files files(configuration, settings.board);
        const auto& graphics = dialog.graphics();
        const auto text = manager_machine_configuration(files, graphics.device, dialog.video_rom.wstring(), settings);
        if (!create_configuration(configuration, L"New machine", manager_config_bytes(text),
            files.companions(settings.disk_gib != 0, dialog.flash_image))) return;
        wstring message = L"Machine created: " + to_wstring(settings.processors) +
            (settings.processors == 1 ? L" CPU, " : L" CPUs, ") + manager_memory_size(settings.memory_bits) +
            L" RAM, " + (dialog.serial() ? L"serial console" : graphics.name) + L".\n";
        if (settings.disk_gib)
            message += L"The " + to_wstring(settings.disk_gib) + L" GiB disk is created on first start.\n";
        else message += L"No hard disk is attached.\n";
        if (settings.cdrom) message += L"An empty CD-ROM drive is attached.\n";
        if (!dialog.flash_image.empty()) message += L"Programmed flash copied to " + files.flash + L".\n";
        if (dialog.serial())
            message += L"\nAfter Start, connect via Telnet to 127.0.0.1:" + to_wstring(settings.serial_port) + L".";
        MessageBoxW(window, message.c_str(), L"New machine", MB_OK | MB_ICONINFORMATION);
    }

    void copy_configuration()
    {
        const auto* item = selected();
        if (!item || item->session.running() || item->settings.running() || closing) return;
        release_input();
        const filesystem::path source = item->configuration;
        win32_configuration_lock lock(source);
        win32_saved_session(source).require_clear();
        const auto configuration = manager_choose_file(window, L"Copy configuration (disk images are not copied)",
            manager_config_filter, true, L"Copy.cfg");
        if (configuration.empty() || closing || !IsWindow(window)) return;
        manager_config_bytes(configuration.wstring());
        if (win32_library_same_configuration(source, configuration))
            throw runtime_error("Choose a new filename for the configuration copy.");
        manager_require_unused_path(configuration);
        if (MessageBoxW(window, L"This copies only the configuration. Disks and firmware/state files are not copied.\n\n"
            L"Saved paths stay unchanged. Relative paths resolve from the destination folder and may refer to different files. "
            L"Review storage and state paths in Settings before running both machines.\n\nCopy the configuration?",
            L"Copy configuration", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        if (closing || !IsWindow(window)) return;
        win32_saved_session(source).require_clear();
        create_configuration(configuration, L"Copy configuration", manager_read_configuration(source));
    }

    void discard()
    {
        auto* item = selected();
        if (!item || item->session.running() || item->settings.running() || closing) return;
        release_input();
        const auto id = item->id;
        const auto configuration = item->configuration;
        try
        {
            win32_configuration_lock lock(configuration);
            win32_saved_session(configuration).require_saved();
            // Keep the same file exclusively open through confirmation.
            CResumeFile file(manager_config_bytes(configuration.wstring()).c_str());
            const wstring prompt = L"Permanently discard the saved session for " + item->display_name() +
                L"?\n\n" + configuration.wstring() + L".suspend\n\n"
                L"Unsaved work will be lost. The next start will boot from disk as after a power loss.";
            if (MessageBoxW(window, prompt.c_str(), L"Discard saved session",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES &&
                !closing && window && selected_id == id)
            {
                item = selected();
                if (!item || item->configuration != configuration) return;
                file.consume();
                item->failure.clear();
                item->completed = false;
            }
        }
        catch (const CException& error)
        {
            refresh();
            throw runtime_error(error.message());
        }
        refresh(); update_output();
    }

    void start(win32_manager_machine& item, bool resume = false)
    {
        if (item.session.running() || item.settings.running() || closing) return;
        item.reload_enclosure();
        if (resume) item.saved.require_saved();
        else item.saved.require_clear();
        item.restart = false;
        item.completed = false;
        item.waiting_port = -1;
        item.output_count = -1;
        item.last_controls = 0;
        item.dimensions = 0;
        try
        {
            filesystem::create_directories(store / L"logs");
            auto log = store / L"logs" / (L"session-" + to_wstring(GetCurrentProcessId()) + L"-" +
                to_wstring(GetTickCount64()) + L"-" + to_wstring(++sequence) + L".log");
            item.session.start(executable, item.configuration, log, item.host, resume, { picture->value, capture->value });
            item.log = move(log);
            item.failure.clear();
            item.resuming = resume;
            item.suspend = win32_suspend::checking;
        }
        catch (const exception& error)
        {
            item.failure = win32_config_text(error.what());
            refresh(); update_output();
            throw;
        }
        set_machine_page(item, manager_show_console);
        refresh(); update_output();
    }

    void start()
    { if (auto* item = selected()) start(*item); }

    void request_halt()
    {
        auto* item = selected();
        if (!can_halt(item)) return;
        const auto id = item->id;
        const auto log = item->log;
        const wstring prompt = L"Request a hardware halt on " + item->display_name() +
            L"?\n\nThis can interrupt the guest operating system. Unsaved data may be lost. "
            L"The firmware determines whether the console returns.";
        release_input();
        if (MessageBoxW(window, prompt.c_str(), L"Request halt", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return;
        item = selected();
        if (!window || selected_id != id || !can_halt(item) || item->log != log) return;
        if (!item->session.request_halt()) throw runtime_error("Unable to request halt.");
        item->halt = win32_halt::requested;
        refresh();
    }

    void suspend()
    {
        auto* item = selected();
        if (!item || !item->can_suspend() || closing) return;
        win32_saved_session(item->configuration).require_clear();
        item->request_suspend();
        refresh();
    }

    void stop(bool restart = false)
    {
        auto* item = selected();
        if (!item || !item->session.running() || item->suspending()) return;
        if (restart && (item->resuming || item->session.stopping() || closing)) return;
        if (restart) win32_saved_session(item->configuration).require_clear();
        item->restart = restart;
        item->session.stop();
        refresh();
    }

    void force_stop()
    {
        auto* item = selected();
        if (!item || !item->session.running()) return;
        const auto id = item->id;
        const DWORD pid = item->session.process_id();
        const auto log = item->log;
        release_input();
        if (MessageBoxW(window, L"Force stop this machine? Unsaved guest data may be lost. Use this if Stop does not complete.",
            L"Force Stop", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        item = machine_by_id(id);
        if (!window || !item || !item->session.running() || item->session.process_id() != pid || item->log != log) return;
        item->restart = false;
        refresh();
        item->session.force_stop();
        refresh();
    }

    void edit_settings(bool as_text = false)
    {
        auto* item = selected();
        if (!item || item->session.running() || closing) return;
        release_input();
        if (item->settings.running()) { item->settings.activate(); return; }
        item->settings.start(executable.parent_path() / L"es40-cfg-win32.exe", item->configuration, as_text);
        item->failure.clear();
        refresh(); update_output();
    }

    vector<filesystem::path> running_logs() const
    {
        vector<filesystem::path> logs;
        for (const auto& item : machines)
            if (item->session.running()) logs.push_back(item->log);
        return logs;
    }

    bool can_suspend_all()
    {
        for (const auto& item : machines)
        {
            if (!item->session.running()) continue;
            item->saved = win32_saved_session(item->configuration);
            if (!item->can_suspend()) return false;
        }
        return true;
    }

    void close()
    {
        if (close_prompt || closing == close_suspend) return;
        close_prompt = true;
        struct prompt_guard { bool& active; ~prompt_guard() { active = false; } } guard{close_prompt};
        for (const auto& item : machines)
        {
            if (item->suspending()) return;
            if (!item->settings.running()) continue;
            const auto id = item->id;
            release_input();
            MessageBoxW(window, L"Save or cancel the open machine settings before closing " ES40_MANAGER_NAME L".",
                L"Machine settings are open", MB_OK | MB_ICONINFORMATION);
            auto* current = machine_by_id(id);
            if (window && current && current->settings.running()) current->settings.activate();
            return;
        }
        for (const auto& item : machines) if (!confirm_notes(*item)) return;
        if (!running()) { DestroyWindow(window); return; }
        release_input();
        if (closing)
        {
            if (MessageBoxW(window, L"Machines are still stopping. Force them to exit? Unsaved guest data may be lost.",
                L"Close " ES40_MANAGER_NAME, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
                for (const auto& item : machines) item->session.force_stop();
            return;
        }
        const auto logs = running_logs();
        close_action action = close_stop;
        if (can_suspend_all())
        {
            const int choice = manager_choice(window, L"Close " ES40_MANAGER_NAME,
                L"What should happen to the running machines?",
                L"Suspend and close\nSave each machine so you can resume it later.",
                L"Stop and close\nEnd emulation without saving. Unsaved guest data may be lost.",
                L"How should the running machines close?\n\nYes saves each machine.\n"
                L"No stops all machines without saving.\nCancel keeps them running.", IDCANCEL);
            if (choice != IDYES && choice != IDNO) return;
            if (choice == IDYES) action = close_suspend;
        }
        else if (MessageBoxW(window, L"Some machines cannot suspend.\n\nStop all running machines and close? "
            L"Unsaved guest data may be lost.", L"Close " ES40_MANAGER_NAME,
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;

        // A launch can end or restart while the dialog pumps messages.
        if (!window) return;
        if (logs != running_logs() || any_of(machines.begin(), machines.end(),
            [](const auto& item) { return item->settings.running() || item->suspending(); }) ||
            (action == close_suspend && !can_suspend_all()))
        {
            refresh();
            report("Machine state changed. Review the machines and try closing again.");
            return;
        }
        closing = action;
        for (const auto& item : machines)
        {
            if (!item->session.running()) continue;
            item->restart = false;
            if (action == close_stop) item->session.stop();
            else if (!item->request_suspend()) closing = close_none;
        }
        refresh();
    }

    LRESULT event(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case WM_DRAWITEM:
            if (wparam != manager_thumbnail) break;
            draw_thumbnail(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        case WM_SHOWWINDOW:
            if (!wparam) watch_thumbnail(false);
            break;
        case WM_DPICHANGED:
            if (!lparam) return 0;
            if (HIWORD(wparam) && HIWORD(wparam) != dpi)
            {
                cancel_tab_drag();
                if (drag_offset >= 0) ReleaseCapture();
                dpi = HIWORD(wparam);
                update_fonts();
                if (toolbar) update_toolbar();
                update_details_metrics();
                update_library_icons();
                splitter = {};
            }
            win32_set_dpi_bounds(hwnd, *reinterpret_cast<const RECT*>(lparam));
            layout();
            if (status) update_activity(true);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            return 0;
        case WM_MOVE:
            // Moving the top-level window does not move the child within its host.
            if (auto* item = selected(); item && item->page == manager_show_console)
            {
                HWND display = item->session.display();
                if (display && GetParent(display) == item->host)
                    PostMessageW(display, win32_manager_host_moved, 0, 0);
            }
            break;
        case WM_DISPLAYCHANGE:
            cancel_tab_drag();
            win32_refit_window(hwnd);
            return 0;
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) release_input();
            layout();
            if (status) update_activity(true);
            return 0;
        case WM_DROPFILES: drop_files((HDROP)wparam); return 0;
        case WM_SETCURSOR:
        {
            POINT pt;
            if (library_visible && LOWORD(lparam) == HTCLIENT && GetCursorPos(&pt) &&
                ScreenToClient(hwnd, &pt) && PtInRect(&splitter, pt))
            {
                SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN:
        {
            POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
            if (!library_visible || !PtInRect(&splitter, pt)) break;
            release_input();
            drag_offset = pt.x - splitter.left;
            SetCapture(hwnd);
            return 0;
        }
        case WM_MOUSEMOVE:
        {
            if (drag_offset < 0) break;
            RECT bounds = {};
            GetClientRect(hwnd, &bounds);
            library_width = clamp(MulDiv((short)LOWORD(lparam) - drag_offset, 96, dpi),
                library_min, max(library_min, MulDiv(bounds.right / 2, 96, dpi)));
            layout();
            return 0;
        }
        case WM_LBUTTONUP:
            if (drag_offset < 0) break;
            ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED: drag_offset = -1; break;
        case WM_ENTERSIZEMOVE: release_input(); return 0;
        case WM_CANCELMODE: cancel_tab_drag(); break;
        case WM_ACTIVATE:
            if (LOWORD(wparam) == WA_INACTIVE) cancel_tab_drag();
            else if (selected()) refresh();
            break;
        case WM_ENTERMENULOOP: cancel_tab_drag(); release_input(); return 0;
        case WM_INITMENUPOPUP: refresh(); return 0;
        case WM_SYSCOMMAND:
            if (((wparam & 0xfff0) == SC_SCREENSAVE || (wparam & 0xfff0) == SC_MONITORPOWER) && running()) return 0;
            break;
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            update_colors();
            if (toolbar) { update_toolbar(); layout(); }
            break;
        case WM_CTLCOLORBTN:
            for (const auto& link : links)
                if ((HWND)lparam == link.button) return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
            break;
        case WM_CTLCOLORSTATIC:
            if ((HWND)lparam == heading || (HWND)lparam == subtitle || (HWND)lparam == notes_label)
            {
                SetBkColor((HDC)wparam, GetSysColor(COLOR_WINDOW));
                SetTextColor((HDC)wparam, text_color);
                return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
            }
            if ((HWND)lparam == panel_label)
            { SetBkColor((HDC)wparam, background_color); SetTextColor((HDC)wparam, text_color); return (LRESULT)background; }
            if ((HWND)lparam == inspector || (HWND)lparam == details || (HWND)lparam == output || (HWND)lparam == module_leds)
            { SetBkColor((HDC)wparam, GetSysColor(COLOR_WINDOW)); SetTextColor((HDC)wparam, GetSysColor(COLOR_WINDOWTEXT)); return (LRESULT)GetSysColorBrush(COLOR_WINDOW); }
            break;
        case WM_ERASEBKGND:
        {
            RECT bounds = {}; GetClientRect(hwnd, &bounds);
            FillRect((HDC)wparam, &bounds, background ? background : GetSysColorBrush(COLOR_WINDOW));
            FillRect((HDC)wparam, &page_background, GetSysColorBrush(COLOR_WINDOW));
            return 1;
        }
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = minimum_size(hwnd);
            return 0;
        case WM_COMMAND:
        {
            if (LOWORD(wparam) == manager_thumbnail && HIWORD(wparam) == STN_CLICKED)
            {
                if (current_page() == manager_show_details && graphics_ready()) select_page(manager_show_console);
                return 0;
            }
            if (LOWORD(wparam) == manager_notes)
            {
                if (notes_id && HIWORD(wparam) == EN_CHANGE) SetWindowTextW(notes_label, L"Notes (edited)");
                if (HIWORD(wparam) == EN_MAXTEXT)
                    MessageBoxW(window, L"The note is full. Additional text was not entered.", L"Machine notes", MB_OK | MB_ICONWARNING);
                if (HIWORD(wparam) == EN_KILLFOCUS)
                {
                    if (auto* item = machine_by_id(notes_id)) save_notes(*item);
                }
                return 0;
            }
            if (LOWORD(wparam) == manager_filter && HIWORD(wparam) == EN_CHANGE)
            {
                sync_library(true);
                return 0;
            }
            const int id = LOWORD(wparam);
            if (id >= manager_machine_fit && id <= manager_no_capture)
            {
                win32_view_overrides change = {};
                if (id <= manager_all_actual)
                {
                    picture = &picture_choices[id - manager_machine_fit];
                    save_preference(L"Fit", picture->setting);
                    change.fit = picture->value;
                }
                else
                {
                    capture = &capture_choices[id - manager_machine_capture];
                    save_preference(L"CaptureOnClick", capture->setting);
                    change.capture = capture->value;
                }
                for (const auto& item : machines) item->session.set_view(change);
                refresh();
                return 0;
            }
            const auto* command = manager_find_command(id);
            if (!command || !command_enabled(*command)) return 0;
            if (command->action) { console_command(command->action); return 0; }
            switch (command->id)
            {
            case manager_new: new_machine(); break;
            case manager_copy: copy_configuration(); break;
            case manager_add: choose_configuration(); break;
            case manager_autofit:
                autofit = !autofit;
                save_preference(L"Autofit", autofit ? L"1" : L"0");
                refresh();
                break;
            case manager_show_library:
                show_library(!library_visible);
                save_preference(L"Library", library_visible ? L"1" : L"0");
                if (library_visible && !IsZoomed(window) && !IsIconic(window))
                {
                    RECT outer;
                    const POINT minimum = minimum_size(window);
                    if (GetWindowRect(window, &outer) && outer.right - outer.left < minimum.x)
                        win32_set_dpi_bounds(window, outer, { minimum.x, outer.bottom - outer.top }, true);
                }
                layout(); refresh();
                break;
            case manager_show_console:
            case manager_show_details:
            case manager_show_log: select_page(id); break;
            case manager_show_tree:
                show_tree = !show_tree;
                layout(); refresh();
                if (IsWindowVisible(hardware)) SetFocus(hardware);
                else if (IsWindowVisible(devices)) SetFocus(devices);
                break;
            case manager_rename: rename_machine(); break;
            case manager_close_tab: select(remove_tab(selected_id)); break;
            case manager_remove: remove_configuration(); break;
            case manager_settings: edit_settings(); break;
            case manager_edit_text: edit_settings(true); break;
            case manager_start: start(); break;
            case manager_resume: if (auto* item = selected()) start(*item, true); break;
            case manager_discard: discard(); break;
            case manager_suspend: suspend(); break;
            case manager_halt: request_halt(); break;
            case manager_stop: stop(); break;
            case manager_restart: stop(true); break;
            case manager_force_stop: force_stop(); break;
            case manager_copy_screen: request_screen(false); break;
            case manager_save_screen: request_screen(true); break;
            case manager_folder: open_machine_path(false); break;
            case manager_open_log: open_machine_path(true); break;
            case manager_about:
                release_input();
                MessageBoxW(window, ES40_MANAGER_NAME L"\nNative Windows manager for ES40-Emu.\n\n"
                    L"Create or add a machine, edit its hardware in Settings, then select Start. "
                    L"Drag a machine tab out of the strip or use View > Open in own window to move display #0. "
                    L"Close that window to return it. Additional displays open separately.\n\n"
                    L"Use the Machine menu to capture or release input, and View for full screen. "
                    L"Console hotkeys follow the machine configuration.\n\n"
                    L"Shut down the guest OS before Stop. Stop ends emulation and flushes storage.",
                    L"About " ES40_MANAGER_NAME, MB_OK | MB_ICONINFORMATION);
                break;
            case manager_exit: close(); break;
            }
            return 0;
        }
        case WM_NOTIFY:
        {
            const auto* notice = reinterpret_cast<NMHDR*>(lparam);
            if (notice->hwndFrom == status && notice->code == NM_CLICK)
            {
                const auto part = reinterpret_cast<NMMOUSE*>(lparam)->dwItemSpec;
                if (part < _countof(status_actions) && status_actions[part])
                    SendMessageW(window, WM_COMMAND, status_actions[part], 0);
                return TRUE;
            }
            if (notice->hwndFrom == toolbar && notice->code == TBN_GETINFOTIPW)
            {
                auto& tip = *reinterpret_cast<NMTBGETINFOTIPW*>(lparam);
                if (const auto* command = manager_find_command(tip.iItem))
                {
                    wstring text = command->label();
                    text.erase(remove(text.begin(), text.end(), L'&'), text.end());
                    replace(text.begin(), text.end(), L'\t', L' ');
                    lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
                }
                return 0;
            }
            if (notice->idFrom == manager_machine_tabs && notice->code == TCN_SELCHANGE)
            {
                select(tab_id(TabCtrl_GetCurSel(machine_tabs)));
                return 0;
            }
            if (notice->code == TTN_GETDISPINFOW && notice->hwndFrom == TabCtrl_GetToolTips(machine_tabs))
            {
                if (const auto* item = machine_by_id(tab_id((int)notice->idFrom)))
                    reinterpret_cast<NMTTDISPINFOW*>(lparam)->lpszText = const_cast<LPWSTR>(item->configuration.c_str());
                return 0;
            }
            if (notice->idFrom == manager_hardware && notice->code == TVN_SELCHANGEDW)
            {
                const size_t index = (size_t)reinterpret_cast<NMTREEVIEWW*>(lparam)->itemNew.lParam;
                if (!preview_dirty && index > 1 && index <= config_preview.tree.rows.size())
                    SetWindowTextW(inspector, config_preview.tree.rows[index - 1].inspector.c_str());
                if (!preview_dirty && current_page() == manager_show_details) show_inspector(true);
                return 0;
            }
            if (notice->idFrom != manager_library) break;
            if (notice->code == NM_CUSTOMDRAW)
                return draw_library(reinterpret_cast<NMTVCUSTOMDRAW*>(lparam)->nmcd);
            if (notice->code == TVN_BEGINLABELEDITW)
                return !renaming_id || renaming_id != library_id(reinterpret_cast<NMTVDISPINFOW*>(lparam)->item.hItem);
            if (notice->code == TVN_ENDLABELEDITW)
            {
                finish_rename(reinterpret_cast<NMTVDISPINFOW*>(lparam)->item.pszText);
                return FALSE;
            }
            if (notice->code == TVN_GETINFOTIPW)
            {
                auto& tip = *reinterpret_cast<NMTVGETINFOTIPW*>(lparam);
                if (const auto* item = machine_by_id(tip.lParam))
                {
                    const wstring text = item->display_name() + L"  /  " + item->state() + L"\r\n" + item->configuration.wstring();
                    lstrcpynW(tip.pszText, text.c_str(), tip.cchTextMax);
                }
            }
            if (changing_selection) break;
            if (notice->code == TVN_SELCHANGEDW)
            {
                const auto id = reinterpret_cast<NMTREEVIEWW*>(lparam)->itemNew.lParam;
                if (id != selected_id) select(id);
            }
            else if (notice->code == NM_DBLCLK || notice->code == NM_RCLICK)
            {
                const DWORD pos = GetMessagePos();
                const POINT point = { (short)LOWORD(pos), (short)HIWORD(pos) };
                TVHITTESTINFO hit = { point };
                ScreenToClient(library, &hit.pt);
                const auto id = library_id(TreeView_HitTest(library, &hit));
                if (!id || !(hit.flags & (TVHT_ONITEM | TVHT_ONITEMRIGHT))) break;
                if (notice->code == NM_RCLICK)
                {
                    select(id);
                    TrackPopupMenu(GetSubMenu(GetMenu(window), machine_menu), TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr);
                    return TRUE;
                }
                if (auto* item = selected(); item && item->id == id)
                {
                    if (item->session.running()) select_page(manager_show_console);
                    else SendMessageW(window, WM_COMMAND, manager_start, 0);
                    return TRUE;
                }
            }
            return 0;
        }
        case WM_TIMER:
        {
            bool changed = false;
            for (const auto& item : machines)
            {
                const bool stopping = item->session.stopping();
                if (item->session.poll())
                {
                    item->saved = win32_saved_session(item->configuration);
                    item->screen_status = nullptr;
                    item->completed = true;
                    item->waiting_port = -1;
                    item->output_count = -1;
                    item->dimensions = 0;
                    const bool restart = item->restart;
                    item->restart = false;
                    if (stopping) item->failure.clear();
                    if (item->suspending())
                    {
                        if (item->session.suspend_state() != win32_suspend::published ||
                            item->session.exit_code() || !item->saved.recoverable())
                        {
                            item->failure = L"Suspend did not complete. Check the session log.";
                            if (closing == close_suspend) closing = close_none;
                        }
                    }
                    else if (item->resuming && (item->saved || item->session.exit_code()))
                        item->failure = manager_resume_failure(item->log);
                    else if (item->session.exit_code())
                    {
                        const auto log = manager_read_log(item->log);
                        const auto pos = log.find(L"serial address ", log.rfind(L"Emulator Failure:"));
                        const auto end = log.find(L" bind failed:", pos);
                        item->failure = end == wstring::npos ?
                            L"Emulator exited with code " + to_wstring(item->session.exit_code()) + L"." :
                            L"Cannot bind " + log.substr(pos, end - pos) + L". Check the port in Settings.";
                    }
                    item->resuming = false;
                    item->suspend = win32_suspend::unsupported;
                    if (restart && !closing && !item->saved)
                    {
                        try { start(*item); }
                        catch (const exception& error) { item->failure = win32_config_text(error.what()); }
                    }
                    if (!item->session.running() && item->page == manager_show_console)
                        set_machine_page(*item, manager_show_details);
                    changed = true;
                }
                const LONG controls = item->session.controls();
                const DWORD size = item->session.display_size();
                if (item->last_controls != controls || item->dimensions != size)
                {
                    item->dimensions = size;
                    item->last_controls = controls;
                    changed = true;
                }
                const auto halt = item->session.halt_state();
                if (item->halt != halt)
                {
                    item->halt = halt;
                    changed = true;
                }
                const auto suspend_state = item->session.suspend_state();
                if (item->resuming && suspend_state != win32_suspend::checking &&
                    !win32_saved_session(item->configuration))
                {
                    item->resuming = false;
                    item->saved = {};
                    changed = true;
                }
                if (item->session.running() && item->suspend != suspend_state)
                {
                    item->suspend = suspend_state;
                    item->waiting_port = -1;
                    if (suspend_state == win32_suspend::failed)
                    {
                        if (closing == close_suspend) closing = close_none;
                        const string reason = item->session.suspend_error();
                        // Keep the source location in the log.
                        const auto line = reason.rfind(", line ");
                        const auto end = line == string::npos ? line : reason.rfind(": ", line);
                        item->failure = L"Suspend failed. " + win32_config_text(reason.substr(0, end));
                    }
                    changed = true;
                }
                if (item->screen_status && GetTickCount64() >= item->screen_until)
                {
                    item->screen_status = nullptr;
                    if (item->session.screen_pending())
                    {
                        item->session.cancel_screen();
                        item->screen_notice(L"Screen capture timed out.");
                    }
                    changed = true;
                }
                if (item->settings.poll())
                {
                    item->reload_enclosure();
                    if (item.get() == selected()) preview_dirty = true;
                    if (item->settings.exit_code())
                        item->failure = L"Settings editor exited with code " + to_wstring(item->settings.exit_code()) + L".";
                    changed = true;
                }
            }
            if (changed) refresh();
            else { update_panel(); update_activity(); }
            watch_thumbnail(IsWindowVisible(thumbnail));
            if (thumbnail_image && selected()->session.read_thumbnail(thumbnail_id, *thumbnail_image))
                InvalidateRect(thumbnail, nullptr, FALSE);
            update_output();
            if (closing && !running()) DestroyWindow(hwnd);
            return 0;
        }
        case WM_CLOSE: close(); return 0;
        case WM_QUERYENDSESSION:
            if (close_prompt) return FALSE;
            for (const auto& item : machines) if (item->settings.running() || item->suspending()) return FALSE;
            for (const auto& item : machines) if (!save_notes(*item)) return FALSE;
            for (const auto& item : machines) { item->restart = false; item->session.stop(); }
            return TRUE;
        case WM_DESTROY:
            save_layout();
            KillTimer(hwnd, 1); window = nullptr; PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* self = reinterpret_cast<win32_manager_window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            self = static_cast<win32_manager_window*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            self->window = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(hwnd, message, wparam, lparam);
        try { return self->event(hwnd, message, wparam, lparam); }
        catch (const exception& error) { self->report(error.what()); }
        catch (...) { self->report("An unexpected manager error occurred."); }
        return 0;
    }

    static LRESULT CALLBACK host_procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* item = reinterpret_cast<win32_manager_machine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            item = static_cast<win32_manager_machine*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            item->host = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)item);
        }
        if (!item) return DefWindowProcW(hwnd, message, wparam, lparam);
        auto* self = item->owner;
        try
        {
            switch (message)
            {
            case win32_manager_display_ready:
                if (item->session.attach_display((HWND)wparam, (DWORD)lparam, item->output_count))
                {
                    item->waiting_port = -1;
                    self->fit_display(*item);
                    self->refresh();
                }
                return 0;
            case win32_manager_waiting:
                if (item->output_count < 0 && item->session.running() && !item->session.stopping() &&
                    item->suspend == win32_suspend::checking &&
                    (DWORD)lparam == item->session.process_id() && (wparam == (WPARAM)-1 || wparam <= win32_manager_choice))
                {
                    item->waiting_port = (int)wparam;
                    self->refresh();
                }
                return 0;
            case win32_manager_screen_ready:
                self->screen_ready(*item, (HWND)wparam, lparam);
                return 0;
            case win32_manager_auto_size:
                if (!self->autofit || IsZoomed(self->window)) return 0;
                [[fallthrough]];
            case win32_manager_display_size:
                self->match_window(*item, (HWND)wparam, lparam);
                return 0;
            case win32_manager_request:
            {
                // A posted request may arrive after a machine or tab switch.
                const HWND display = item->session.display();
                DWORD pid = 0;
                if (wparam == win32_manager_focus_shell && item == self->selected() &&
                    item->page == manager_show_console && self->graphics_ready() && display == (HWND)lparam &&
                    GetWindowThreadProcessId(display, &pid) && pid == item->session.process_id() &&
                    GetParent(display) == hwnd && GetForegroundWindow() == self->window && GetFocus() == display)
                    SetFocus(self->library_visible ? self->library : self->machine_tabs);
                return 0;
            }
            case WM_SIZE: self->fit_display(*item); return 0;
            case WM_SETFOCUS:
                if (item->output_count > 0 && item->session.display() && GetParent(item->session.display()) == hwnd)
                    SetFocus(item->session.display());
                return 0;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT:
            {
                PAINTSTRUCT paint;
                HDC dc = BeginPaint(hwnd, &paint);
                RECT bounds = {}; GetClientRect(hwnd, &bounds);
                FillRect(dc, &bounds, (HBRUSH)GetStockObject(BLACK_BRUSH));
                SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(185, 195, 208));
                HGDIOBJ old = SelectObject(dc, self->font);
                wstring text;
                if (item->session.stopping())
                    text = item->restart ? L"Restarting machine..." : L"Stopping machine...";
                else if (item->waiting_port == win32_manager_choice)
                    text = L"Waiting for a network adapter choice.\nChoose an adapter or select Stop.";
                else if (item->waiting_port >= 0)
                {
                    text = L"Waiting for a terminal";
                    if (item->waiting_port) text += L" on port " + to_wstring(item->waiting_port);
                    text += L".\nConnect a terminal to continue, or select Stop.";
                    const auto serial = item->session.serial_hint(item->waiting_port);
                    if (!serial.empty()) text += L"\n" + serial;
                }
                else if (item->output_count == 0)
                {
                    text = L"This machine is running without a graphics output.";
                    const auto serial = item->session.serial_hint();
                    if (!serial.empty()) text += L"\n" + serial;
                }
                else if (item->session.controls() & win32_manager_panel::detached)
                    text = L"The console is open in its own window.\nClose it or choose View > Return to manager.";
                else if (item->session.running())
                    text = L"Starting machine...";
                else if (item->saved)
                {
                    text = win32_config_text(item->saved.message());
                    if (!item->failure.empty()) text = item->failure + L"\n\n" + text;
                }
                else
                    text = item->failure.empty() ? L"This machine is powered off.\nSelect Start to open its console." :
                        L"The machine could not continue.\nOpen Session log for details.";
                RECT text_bounds = bounds;
                DrawTextW(dc, text.c_str(), -1, &text_bounds, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
                bounds.top = max(0L, (bounds.bottom - text_bounds.bottom) / 2);
                DrawTextW(dc, text.c_str(), -1, &bounds, DT_CENTER | DT_WORDBREAK);
                SelectObject(dc, old); EndPaint(hwnd, &paint); return 0;
            }
            case WM_NCDESTROY: item->host = nullptr; break;
            }
        }
        catch (const exception& error) { self->report(error.what()); return 0; }
        catch (...) { self->report("An unexpected console error occurred."); return 0; }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

public:
    ~win32_manager_window()
    {
        if (IsWindow(window)) DestroyWindow(window);
        if (tools) ImageList_Destroy(tools);
        if (disabled_tools) ImageList_Destroy(disabled_tools);
        if (tab_images) ImageList_Destroy(tab_images);
        if (library_images) ImageList_Destroy(library_images);
        for (auto icon : status_icons) if (icon) DestroyIcon(icon);
        for (const auto& link : links) if (link.icon) DestroyIcon(link.icon);
        if (accelerators) DestroyAcceleratorTable(accelerators);
        machines.clear();
        if (font) DeleteObject(font);
        if (heading_font) DeleteObject(heading_font);
        if (panel_font) DeleteObject(panel_font);
        if (log_font) DeleteObject(log_font);
        if (background) DeleteObject(background);
    }

    int run(const char* initial_config)
    {
        DWORD console[2] = {};
        if (GetConsoleProcessList(console, 2) == 1 && console[0] == GetCurrentProcessId()) FreeConsole();
        vector<wchar_t> path(32768);
        DWORD length = GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
        if (!length || length >= path.size()) throw runtime_error("Unable to locate the emulator executable.");
        executable = path.data();
        store = manager_store_directory();
        layout_file = store / L"layout.ini";
        int argc = 0;
        struct arguments_guard
        {
            LPWSTR* values;
            ~arguments_guard() { if (values) LocalFree(values); }
        } arguments{CommandLineToArgvW(GetCommandLineW(), &argc)};
        if (!arguments.values || (!initial_config && (argc < 2 || argc > 3 || wcscmp(arguments.values[1], L"--manager"))))
            throw runtime_error("Usage: es40.exe --manager [configuration.cfg]");
        dpi = win32_window_dpi(nullptr);
        update_colors();
        INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES |
            ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES };
        if (!InitCommonControlsEx(&controls)) throw runtime_error("Unable to initialize the manager controls.");
        for (const auto& definition : { pair<const wchar_t*, WNDPROC>(manager_class, procedure),
            {win32_manager_host_class, host_procedure} })
        {
            WNDCLASSEXW type = { sizeof(type) };
            type.hInstance = GetModuleHandleW(nullptr); type.lpfnWndProc = definition.second;
            type.lpszClassName = definition.first;
            type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            type.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
            type.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
            if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                throw runtime_error("Unable to register the manager window.");
        }
        const RECT work = win32_work_area(nullptr);
        const int width = min((LONG)px(1240), work.right - work.left), height = min((LONG)px(820), work.bottom - work.top);
        window = CreateWindowExW(0, manager_class, ES40_MANAGER_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            work.left + (work.right - work.left - width) / 2, work.top + (work.bottom - work.top - height) / 2,
            width, height, nullptr, nullptr, GetModuleHandleW(nullptr), this);
        if (!window) throw runtime_error("Unable to create the manager window.");
        dpi = win32_window_dpi(window);
        update_fonts();
        heading = control(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS);
        SendMessageW(heading, WM_SETFONT, (WPARAM)heading_font, TRUE);
        subtitle = control(L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
        panel_label = control(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE);
        panel = control(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX | SS_SUNKEN);
        SendMessageW(panel, WM_SETFONT, (WPARAM)panel_font, TRUE);
        ShowWindow(panel_label, SW_HIDE);
        ShowWindow(panel, SW_HIDE);
        toolbar = control(TOOLBARCLASSNAMEW, L"Machine commands", WS_TABSTOP | TBSTYLE_FLAT |
            TBSTYLE_TOOLTIPS | TBSTYLE_WRAPABLE | CCS_NORESIZE | CCS_NOPARENTALIGN | CCS_NODIVIDER);
        SendMessageW(toolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
        SendMessageW(toolbar, TB_SETUNICODEFORMAT, TRUE, 0);
        SendMessageW(toolbar, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS);
        divider = control(L"STATIC", L"", SS_ETCHEDVERT);
        filter = control(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, manager_filter);
        SendMessageW(filter, EM_SETCUEBANNER, TRUE, (LPARAM)L"Find a machine");
        SendMessageW(filter, EM_SETLIMITTEXT, 255, 0);
        library = control(WC_TREEVIEWW, L"Machine list", WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT |
            TVS_FULLROWSELECT | TVS_SHOWSELALWAYS | TVS_EDITLABELS | TVS_TRACKSELECT | TVS_INFOTIP | TVS_NOHSCROLL, manager_library);
        if (!SetWindowSubclass(library, library_procedure, 0, (DWORD_PTR)this))
            throw runtime_error("Unable to initialize machine selection.");
        SendMessageW(library, TVM_SETUNICODEFORMAT, TRUE, 0);
        SendMessageW(library, TVM_SETEXTENDEDSTYLE, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
        update_library_icons();
        machine_tabs = control(WC_TABCONTROLW, L"Open machines", WS_TABSTOP | TCS_TOOLTIPS, manager_machine_tabs);
        TCITEMW home_tab = {};
        home_tab.mask = TCIF_TEXT | TCIF_PARAM | TCIF_IMAGE;
        home_tab.pszText = const_cast<LPWSTR>(L"Home");
        if (SendMessageW(machine_tabs, TCM_INSERTITEMW, 0, (LPARAM)&home_tab) < 0)
            throw runtime_error("Unable to create the Home tab.");
        if (!SetWindowSubclass(machine_tabs, tab_procedure, 0, (DWORD_PTR)this))
            throw runtime_error("Unable to enable dragging machine tabs.");
        for (auto& link : links)
        {
            link.button = control(L"BUTTON", link.title, WS_TABSTOP | BS_COMMANDLINK, link.id);
            if (!SendMessageW(link.button, BCM_SETNOTE, 0, (LPARAM)link.note))
                SendMessageW(link.button, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
        }
        devices = control(WC_LISTVIEWW, L"Devices", WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER |
            LVS_SINGLESEL, manager_devices);
        ListView_SetExtendedListViewStyle(devices, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        for (int i = 0; i < 2; ++i)
        {
            LVCOLUMNW column = {};
            column.mask = LVCF_WIDTH;
            column.cx = px(150);
            if (SendMessageW(devices, LVM_INSERTCOLUMNW, i, (LPARAM)&column) == -1)
                throw runtime_error("Unable to create the device list.");
        }
        hardware = control(WC_TREEVIEWW, L"", WS_TABSTOP | TVS_HASLINES | TVS_HASBUTTONS |
            TVS_LINESATROOT | TVS_SHOWSELALWAYS, manager_hardware);
        SendMessageW(hardware, TVM_SETUNICODEFORMAT, TRUE, 0);
        const DWORD read_only = WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
        module_leds = control(L"EDIT", L"", read_only | WS_HSCROLL | ES_AUTOHSCROLL);
        inspector = control(L"EDIT", L"", read_only);
        thumbnail = control(L"STATIC", L"Console preview", SS_OWNERDRAW | SS_NOTIFY, manager_thumbnail);
        details = control(L"EDIT", L"", read_only);
        for (HWND field : { module_leds, inspector, details })
            SendMessageW(field, WM_SETFONT, (WPARAM)log_font, TRUE);
        notes_label = control(L"STATIC", L"Machine notes", SS_LEFT);
        notes = control(L"EDIT", L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_WANTRETURN, manager_notes);
        SendMessageW(notes, EM_SETLIMITTEXT, 16 * 1024, 0);
        update_details_metrics();
        output = control(L"EDIT", L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL |
            ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL);
        SendMessageW(details, EM_SETLIMITTEXT, 512 * 1024, 0);
        SendMessageW(output, EM_SETLIMITTEXT, 256 * 1024, 0);
        SendMessageW(output, WM_SETFONT, (WPARAM)log_font, TRUE);
        update_toolbar();
        status = control(STATUSCLASSNAMEW, L"Ready", SBARS_SIZEGRIP | SBARS_TOOLTIPS);
        create_menus();
        if (!SetTimer(window, 1, 250, nullptr)) throw runtime_error("Unable to initialize session updates.");
        DragAcceptFiles(window, TRUE);
        restore_layout();
        sync_library(true);
        layout(); refresh();
        ShowWindow(window, window_flag(L"Maximized") ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        UpdateWindow(window);
        try
        {
            for (const auto& configuration : win32_library_load(store)) load_configuration(configuration, false);
        }
        catch (const exception& error) { report(error.what()); }
        try
        {
            if (!machines.empty())
                select(machines.size() == 1 && !initial_config && argc == 2 ? machines.front()->id : 0, true);
            else if (!initial_config && argc == 2)
            {
                for (const auto& directory : { filesystem::current_path(), executable.parent_path() })
                {
                    const filesystem::path candidate = directory / L"es40.cfg";
                    if (!filesystem::is_regular_file(candidate) || filesystem::file_size(candidate) == 0) continue;
                    add_configuration(candidate);
                    break;
                }
            }
        }
        catch (const exception& error) { report(error.what()); }
        if (initial_config || argc == 3)
        {
            try { add_configuration(initial_config ? filesystem::path(initial_config) : filesystem::path(arguments.values[2])); }
            catch (const exception& error) { report(error.what()); }
        }
        MSG message = {};
        int result;
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0)
        {
            if (drag_tab && message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
            {
                cancel_tab_drag();
                continue;
            }
            // Guest keystrokes bypass manager dialog navigation.
            DWORD focus_pid = 0; GetWindowThreadProcessId(GetFocus(), &focus_pid);
            const bool read_only = message.hwnd == inspector || message.hwnd == details ||
                message.hwnd == module_leds || message.hwnd == output;
            if (focus_pid == GetCurrentProcessId() && message.message == WM_KEYDOWN)
            {
                if (message.hwnd == TreeView_GetEditControl(library))
                {
                    TranslateMessage(&message); DispatchMessageW(&message);
                    continue;
                }
                const bool editing = message.hwnd == filter || message.hwnd == notes;
                if (message.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0)
                {
                    if (editing) continue;
                    const int count = TabCtrl_GetItemCount(machine_tabs);
                    if (count)
                    {
                        const int index = TabCtrl_GetCurSel(machine_tabs);
                        const int step = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
                        const int next = index < 0 ? (step < 0 ? count - 1 : 0) : (index + step + count) % count;
                        TabCtrl_SetCurFocus(machine_tabs, next);
                    }
                    continue;
                }
                if (message.hwnd == library && message.wParam == VK_RETURN &&
                    GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0)
                {
                    const auto row = TreeView_GetSelection(library);
                    if (selected_id && library_id(row) == selected_id && !(message.lParam & (1L << 30)))
                        SendMessageW(window, WM_COMMAND, manager_start, 0);
                    continue;
                }
                const bool close_tab_key = message.wParam == manager_find_command(manager_close_tab)->key &&
                    GetKeyState(VK_CONTROL) < 0;
                if (close_tab_key && (message.lParam & (1L << 30))) continue;
                const bool page_key = message.wParam >= '1' && message.wParam <= '3';
                if (!editing && (!read_only || page_key || close_tab_key || message.wParam == VK_F2) &&
                    TranslateAcceleratorW(window, accelerators, &message)) continue;
            }
            if (focus_pid == GetCurrentProcessId() && message.message == WM_SYSCHAR &&
                (message.wParam == L'f' || message.wParam == L'F' ||
                 message.wParam == L'm' || message.wParam == L'M' ||
                 message.wParam == L'v' || message.wParam == L'V' ||
                 message.wParam == L'h' || message.wParam == L'H'))
            {
                SendMessageW(window, WM_SYSCOMMAND, SC_KEYMENU, message.wParam);
                continue;
            }
            // Keep Tab navigation in multiline fields.
            if (message.message == WM_KEYDOWN && message.wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0 &&
                (read_only || message.hwnd == notes))
            {
                if (HWND next = GetNextDlgTabItem(window, message.hwnd, GetKeyState(VK_SHIFT) < 0)) SetFocus(next);
                continue;
            }
            if (focus_pid != GetCurrentProcessId() || !IsDialogMessageW(window, &message))
            { TranslateMessage(&message); DispatchMessageW(&message); }
        }
        if (result < 0) throw runtime_error("Unable to read manager window messages.");
        return (int)message.wParam;
    }
};

int win32_manager_main(const char* initial_config)
{
    win32_enable_dpi_awareness();
    try { win32_manager_window manager; return manager.run(initial_config); }
    catch (const exception& error)
    {
        try { MessageBoxW(nullptr, win32_config_text(error.what()).c_str(), ES40_MANAGER_NAME, MB_OK | MB_ICONERROR); }
        catch (...) { MessageBoxW(nullptr, L"Unable to start " ES40_MANAGER_NAME L".", ES40_MANAGER_NAME, MB_OK | MB_ICONERROR); }
    }
    catch (...) { MessageBoxW(nullptr, L"Unable to start " ES40_MANAGER_NAME L".", ES40_MANAGER_NAME, MB_OK | MB_ICONERROR); }
    return 1;
}
#endif
