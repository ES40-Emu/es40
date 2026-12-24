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
#include <memory>

// Accept only HWNDs from managed children.
constexpr UINT win32_manager_display_ready = WM_APP + 0x240;
constexpr UINT win32_manager_command = WM_APP + 0x241;
constexpr UINT win32_manager_display_size = WM_APP + 0x242;
constexpr UINT win32_manager_request = WM_APP + 0x244;
// wParam is the serial port or -1 when the wait ends. lParam is the child PID.
constexpr UINT win32_manager_waiting = WM_APP + 0x246;
// Posted after display_ready. wParam counts bound outputs, lParam is the command window.
constexpr UINT win32_manager_output_count = WM_APP + 0x247;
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

enum win32_manager_action : WPARAM
{
    win32_manager_shutdown = 1,
    win32_manager_capture = 2,
    win32_manager_release = 3,
    win32_manager_ctrl_alt_delete = 4,
    win32_manager_media = 5,
    win32_manager_fullscreen = 6,
    win32_manager_reset_size = 7,
    win32_manager_show_displays = 8
};

enum win32_manager_request_kind : WPARAM
{
    win32_manager_focus_shell = 1 // lParam: display returning keyboard focus
};

int win32_manager_main(const char* initial_config = nullptr);

#endif
