/* ES40 native machine sessions.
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
#include "win32_manager.h"
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>

struct win32_saved_session
{
    win32_saved_session() = default;
    explicit win32_saved_session(const std::filesystem::path& configuration);
    explicit operator bool() const { return error != ERROR_FILE_NOT_FOUND; }
    bool recoverable() const { return !error && !alias; }
    std::string message() const;
    void require_clear() const;
    void require_saved() const;
    DWORD error = ERROR_FILE_NOT_FOUND;
    bool alias = false;
};

class win32_configuration_lock
{
public:
    explicit win32_configuration_lock(const std::filesystem::path& configuration, bool check_inherited = false);
    ~win32_configuration_lock();
    win32_configuration_lock(const win32_configuration_lock&) = delete;
    win32_configuration_lock& operator=(const win32_configuration_lock&) = delete;
    bool resuming() const { return resume; }

    static std::wstring mutex_name(const std::filesystem::path& configuration)
    {
        std::wstring canonical = std::filesystem::weakly_canonical(configuration).wstring();
        CharLowerBuffW(canonical.data(), (DWORD)canonical.size());
        uint64_t identity = 14695981039346656037ULL;
        for (wchar_t c : canonical) { identity ^= (uint16_t)c; identity *= 1099511628211ULL; }
        std::wostringstream name;
        name << L"Local\\ES40.Workstation.Config." << std::hex << identity;
        return name.str();
    }

    static bool matches(HANDLE expected, HANDLE inherited)
    {
        DWORD flags = 0;
        if (!GetHandleInformation(inherited, &flags) || !(flags & HANDLE_FLAG_INHERIT)) return false;

        // Acquiring through one handle and releasing through the other verifies the mutex.
        const DWORD result = WaitForSingleObject(inherited, 0);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) return false;
        if (!ReleaseMutex(expected))
        {
            ReleaseMutex(inherited);
            return false;
        }
        return true;
    }
private:
    friend class win32_session;
    friend class win32_settings_session;
    HANDLE handle = nullptr;
    bool resume = false;
};

// UI-thread owner; destruction terminates a live child.
class win32_session
{
public:
    win32_session();
    ~win32_session();
    win32_session(const win32_session&) = delete;
    win32_session& operator=(const win32_session&) = delete;

    void start(const std::filesystem::path& executable,
        const std::filesystem::path& configuration,
        const std::filesystem::path& log, HWND host, bool resume, win32_view_overrides view);
    void set_view(win32_view_overrides view);
    bool attach_display(HWND display, DWORD announced_pid, int& outputs);
    DWORD display_size() const;
    LONG controls() const;
    std::wstring serial_hint(int port = -1) const;
    bool send(win32_manager_action action, LPARAM payload = 0) const;
    win32_halt::state halt_state() const;
    bool request_halt();
    bool can_suspend(win32_suspend::state expected) const;
    bool request_suspend();
    win32_suspend::state suspend_state() const;
    std::string suspend_error() const;
    void request_screen(DWORD id);
    bool screen_pending() const;
    win32_manager_screen::view take_screen(HWND sender, LPARAM id);
    void cancel_screen();
    void watch_thumbnail(LONG id);
    bool read_thumbnail(LONG id, win32_manager_thumbnail::image& image);
    void stop();
    void force_stop();
    bool poll(); // Returns true once per completed session.

    bool running() const;
    bool stopping() const;
    DWORD process_id() const;
    DWORD exit_code() const;
    HWND display() const;
    win32_manager_panel::reading panel_reading() const;
    win32_manager_activity::reading activity() const;
private:
    struct state;
    std::unique_ptr<state> impl;
};

// Destruction leaves the editor process and its inherited lock alive.
class win32_settings_session
{
public:
    win32_settings_session();
    ~win32_settings_session();
    win32_settings_session(const win32_settings_session&) = delete;
    win32_settings_session& operator=(const win32_settings_session&) = delete;

    void start(const std::filesystem::path& executable,
        const std::filesystem::path& configuration, bool as_text);
    void activate();
    bool running() const;
    bool poll();
    DWORD exit_code() const;
private:
    struct state;
    std::unique_ptr<state> impl;
};
#endif
