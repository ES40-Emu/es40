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
#pragma once

#if defined(_WIN32)
// The Windows 8.1 SDK uses IUnknown before declaring it under C++20.
struct IUnknown;
#include <windows.h>
#include <array>
#include <cstring>
#include <cwchar>
#include <memory>

// Accept only HWNDs from managed children.
constexpr UINT win32_manager_display_ready = WM_APP + 0x240;
constexpr UINT win32_manager_command = WM_APP + 0x241;
// wParam is the primary display, lParam is its window scale.
constexpr UINT win32_manager_display_size = WM_APP + 0x242;
constexpr UINT win32_manager_auto_size = WM_APP + 0x243;
constexpr UINT win32_manager_request = WM_APP + 0x244;
// wParam is a port, a startup choice or -1 when the wait ends. lParam is the child PID.
constexpr int win32_manager_choice = 65536;
constexpr UINT win32_manager_waiting = WM_APP + 0x246;
constexpr UINT win32_manager_output_count = WM_APP + 0x247; // Reserved.
// wParam is the primary display, lParam echoes the screen request ID.
constexpr UINT win32_manager_screen_ready = WM_APP + 0x248;
constexpr UINT win32_manager_host_moved = WM_APP + 0x249;
constexpr wchar_t win32_manager_host_class[] = L"ES40.ManagerHost";

// Separate from panel text. A zero deadline means absent, 1 means attached
// and idle, and a future GetTickCount64 value holds a pulse across UI polls.
struct win32_manager_activity
{
    enum device { disk, cdrom, floppy, network, count };
    enum state { absent, idle, active };
    using reading = std::array<state, count>;
    alignas(8) LONG64 until[count];

    reading read()
    {
        reading result{};
        const LONG64 now = GetTickCount64();
        for (int i = 0; i < count; ++i)
        {
            const LONG64 deadline = InterlockedCompareExchange64(&until[i], 0, 0);
            if (deadline) result[i] = deadline > now ? active : idle;
        }
        return result;
    }
};

// One producer and one consumer per launch. Zero is off, a positive ID lets
// the display write, and its negative holds the image until the manager reads it.
struct win32_manager_thumbnail
{
    static constexpr unsigned max_width = 320, max_height = 180;
    struct image
    {
        unsigned width, height;
        DWORD pixels[max_width * max_height];
    };
    LONG state;
    image frame;
};

struct win32_halt
{
    enum state : LONG { unsupported, ready, requested, pending, busy, expired, masked, asserted };
    LONG status;

    state read() { return (state)InterlockedCompareExchange(&status, 0, 0); }
    static bool available(state value) { return value == ready || value == busy || value == expired; }
};

struct win32_suspend
{
    enum state : LONG { checking, ready, requested, saving, failed, published, unsupported };
    LONG status;
    char error[512];

    state read() { return (state)InterlockedCompareExchange(&status, 0, 0); }

    void finish(const char* reason) noexcept
    {
        if (reason) strncpy_s(error, reason, _TRUNCATE);
        InterlockedExchange(&status, reason ? failed : published);
    }
};

// Each nonzero request is consumed once when the corresponding control is ready.
struct win32_view_overrides
{
    enum { machine = 1, aspect, fill, actual, capture_on, capture_off };
    LONG fit, capture;
};

// One zero-filled mapping per launch. The child may replace an unread panel
// message, but neither process waits for the other or sees a partial update.
struct win32_manager_panel
{
    enum class kind : unsigned char { none, es40, jensen, pelican, sandpiper, flamingo, ruby };
    struct reading
    {
        kind type;
        unsigned char code;
        std::array<char, 16> text;
        std::array<unsigned char, 6> ruby_leds{};
        unsigned char ruby_present = 0;

        bool populated(size_t slot) const { return (ruby_present & (1u << slot)) != 0; }

        bool operator==(const reading& other) const
        {
            return type == other.type && code == other.code && text == other.text &&
                ruby_present == other.ruby_present && ruby_leds == other.ruby_leds;
        }
    };

    enum { empty, ready, busy };
    LONG state;
    reading current;
    win32_manager_activity activity;
    // Private to this launch. A timed-out request never reuses a mapping.
    wchar_t screen_key[40];
    LONG screen_request;
    win32_manager_thumbnail thumbnail;
    HANDLE configuration_lock;
    bool resume;
    win32_suspend suspend;
    win32_halt halt;
    enum
    {
        media_ready = 1, keyboard_ready = 2, capture_ready = 4, reset_ready = 8,
        video_ready = 16, screen_ready = 32, displays_ready = 64,
        captured = 128, focused = 256, fullscreen = 512,
        view_fill = 1024, view_actual = 2048, capture_on_click = 4096, view_changed = 8192,
        detached = 16384
    };
    LONG controls;
    // Publish each bound endpoint once per launch, with the port written last.
    struct { LONG port; wchar_t hint[96]; } serial[2];

    // The primary command window and its output count are fixed for this launch.
    PVOID command_window;
    int output_count;
    LONG dimensions;
    win32_view_overrides pending_view;

    void screen_name(wchar_t (&name)[80], DWORD id) const
    {
        swprintf_s(name, _countof(name), L"Local\\ES40.Screen.%.38ls.%lu", screen_key, id);
    }

    bool publish(const reading& value)
    {
        if (InterlockedExchange(&state, busy) == busy) return false;
        current = value;
        InterlockedExchange(&state, ready);
        return true;
    }

    bool read(reading& value)
    {
        if (InterlockedCompareExchange(&state, busy, ready) != ready) return false;
        value = current;
        InterlockedExchange(&state, empty);
        return true;
    }

    struct unmap { void operator()(void* p) const { UnmapViewOfFile(p); } };
    using view = std::unique_ptr<win32_manager_panel, unmap>;
    static view map(HANDLE file)
    {
        return view(static_cast<win32_manager_panel*>(MapViewOfFile(file, FILE_MAP_WRITE, 0, 0,
            sizeof(win32_manager_panel))));
    }
};

// One mapping per request, held by the manager until reply, timeout or stop.
// The display publishes packed, top-down 32-bit pixels before posting ready.
struct win32_manager_screen
{
    static constexpr DWORD max_pixels = 4096 * 4096;
    enum { empty, ready, blank };
    LONG state;
    DWORD width, height, stride, bytes;
    DWORD pixels[max_pixels];

    using view = std::unique_ptr<win32_manager_screen, win32_manager_panel::unmap>;
    static view map(HANDLE file)
    {
        return view(static_cast<win32_manager_screen*>(MapViewOfFile(file, FILE_MAP_WRITE,
            0, 0, sizeof(win32_manager_screen))));
    }
};

enum win32_manager_action : WPARAM
{
    win32_manager_shutdown = 1,
    win32_manager_capture = 2,
    win32_manager_release = 3,
    win32_manager_ctrl_alt_delete = 4,
    win32_manager_media = 5,
    win32_manager_fullscreen = 6,
    win32_manager_reset_size = 7,
    win32_manager_show_displays = 8,
    win32_manager_copy_screen = 9,
    win32_manager_reset_guest = 10,
    win32_manager_fit = 11,
    win32_manager_fill = 12,
    win32_manager_actual = 13,
    win32_manager_capture_on_click = 14,
    win32_manager_use_settings = 15,
    win32_manager_detach = 16,
    win32_manager_return = 17,
    win32_manager_rename = 18,
    win32_manager_detach_at = 19 // lParam: signed screen coordinates
};

enum win32_manager_request_kind : WPARAM
{
    win32_manager_focus_shell = 1 // lParam: display returning keyboard focus
};

int win32_manager_main(const char* initial_config = nullptr);

#endif
