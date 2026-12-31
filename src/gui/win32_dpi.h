/* ES40 native Windows DPI and frame sizing.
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
#pragma once

#if defined(_WIN32)
#include <windows.h>
#include <algorithm>

// Set the process policy before creating any native windows.
inline void win32_enable_dpi_awareness()
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using set_context = BOOL (WINAPI*)(HANDLE);
    const auto set = reinterpret_cast<set_context>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 on older SDKs.
    const auto per_monitor_v2 = reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4));
    if (set && (set(per_monitor_v2) || GetLastError() == ERROR_ACCESS_DENIED)) return;

    using set_aware = BOOL (WINAPI*)();
    const auto legacy = reinterpret_cast<set_aware>(GetProcAddress(user32, "SetProcessDPIAware"));
    if (legacy) legacy();
}

inline int win32_window_dpi(HWND window)
{
    using query_dpi = UINT (WINAPI*)(HWND);
    static const auto query = reinterpret_cast<query_dpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (window && query)
    {
        const UINT dpi = query(window);
        if (dpi) return (int)dpi;
    }

    HDC dc = GetDC(nullptr);
    if (!dc) return 96;
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}

inline int win32_system_metric(int index, int dpi)
{
    using metric_for_dpi = int (WINAPI*)(int, UINT);
    static const auto query = reinterpret_cast<metric_for_dpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi"));
    return query ? query(index, dpi) : GetSystemMetrics(index);
}

// Only the frame scales with DPI. The caller supplies the client size in pixels.
inline BOOL win32_adjust_window_rect(RECT& bounds, DWORD style, BOOL menu, DWORD extended, int dpi)
{
    using adjust_rect = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const auto adjust = reinterpret_cast<adjust_rect>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    RECT frame = bounds;
    if (adjust && adjust(&frame, style, menu, extended, dpi))
    {
        bounds = frame;
        return TRUE;
    }
    return AdjustWindowRectEx(&bounds, style, menu, extended);
}

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef WM_DPICHANGED_AFTERPARENT
#define WM_DPICHANGED_AFTERPARENT 0x02E3
#endif

inline RECT win32_work_area(HWND window)
{
    MONITORINFO monitor = { sizeof(monitor) };
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return monitor.rcWork;
    return { 0, 0, GetSystemMetrics(SM_CXFULLSCREEN), GetSystemMetrics(SM_CYFULLSCREEN) };
}

inline BOOL win32_set_dpi_bounds(HWND window, const RECT& suggested, SIZE fixed = {},
    bool limit_to_work_area = false)
{
    LONG x = suggested.left, y = suggested.top;
    LONG width = fixed.cx ? fixed.cx : suggested.right - x;
    LONG height = fixed.cy ? fixed.cy : suggested.bottom - y;
    MONITORINFO monitor = { sizeof(monitor) };
    if (!IsZoomed(window) && GetMonitorInfoW(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST), &monitor))
    {
        const RECT& work = monitor.rcWork;
        if (!fixed.cx || limit_to_work_area) width = (std::min)(width, work.right - work.left);
        if (!fixed.cy || limit_to_work_area) height = (std::min)(height, work.bottom - work.top);
        x = (std::max)(work.left, (std::min)(x, work.right - width));
        y = (std::max)(work.top, (std::min)(y, work.bottom - height));
    }
    return SetWindowPos(window, nullptr, x, y, width, height,
        SWP_NOZORDER | SWP_NOACTIVATE | (fixed.cx ? SWP_NOSENDCHANGING : 0));
}

inline void win32_refit_window(HWND window)
{
    RECT bounds;
    if (!IsIconic(window) && !IsZoomed(window) && GetWindowRect(window, &bounds))
        win32_set_dpi_bounds(window, bounds);
}

inline HFONT win32_create_font(int height, int weight, const wchar_t* face)
{
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

inline void win32_replace_font(HWND window, HFONT& current, HFONT replacement)
{
    if (!replacement) return;
    if (current)
    {
        // Embedded consoles belong to a different UI thread.
        const HFONT fonts[] = { current, replacement };
        EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL {
            const auto pair = reinterpret_cast<const HFONT*>(data);
            if (GetWindowThreadProcessId(child, nullptr) == GetCurrentThreadId() &&
                (HFONT)SendMessageW(child, WM_GETFONT, 0, 0) == pair[0])
                SendMessageW(child, WM_SETFONT, (WPARAM)pair[1], FALSE);
            return TRUE;
        }, (LPARAM)fonts);
        DeleteObject(current);
    }
    current = replacement;
}
#endif
