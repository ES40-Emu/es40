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
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "win32_session.h"
#include <objbase.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using namespace std;

struct win32_session_handle
{
    HANDLE value = nullptr;
    explicit win32_session_handle(HANDLE handle = nullptr) : value(handle) {}
    win32_session_handle(const win32_session_handle&) = delete;
    win32_session_handle& operator=(const win32_session_handle&) = delete;
    ~win32_session_handle() { reset(); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    HANDLE release() { HANDLE handle = value; value = nullptr; return handle; }
    void reset(HANDLE handle = nullptr)
    {
        if (*this) CloseHandle(value);
        value = handle;
    }
};

static void session_error(const char* message, DWORD error = GetLastError())
{
    throw std::system_error(static_cast<int>(error), std::system_category(), message);
}

static std::wstring session_quote(const std::wstring& value)
{
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : value)
    {
        if (c == L'\\') { ++slashes; continue; }
        result.append(slashes * (c == L'"' ? 2 : 1), L'\\');
        slashes = 0;
        if (c == L'"') result += L'\\';
        result += c;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}

static void session_check_path(const std::wstring& path)
{
    if (GetACP() == CP_UTF8) return;
    BOOL substituted = FALSE;
    int count = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS,
        path.data(), (int)path.size(), nullptr, 0, nullptr, &substituted);
    std::string bytes(count, '\0');
    if (!count || !WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS,
        path.data(), (int)path.size(), bytes.data(), count, nullptr, &substituted) || substituted)
        throw std::runtime_error("The configuration path is not representable in the Windows code page.");
}

win32_saved_session::win32_saved_session(const filesystem::path& configuration)
{
    const auto probe = [](filesystem::path path) -> DWORD
    {
        path += L".suspend";
        win32_session_handle file(CreateFileW(path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        return file ? ERROR_SUCCESS : GetLastError();
    };
    error = probe(configuration);
    if (*this) return;

    // A short name or a symlink can hide the original configuration's save.
    error_code ec;
    const auto canonical = filesystem::weakly_canonical(configuration, ec);
    if (ec) error = ec.value();
    else if (canonical != configuration)
    {
        error = probe(canonical);
        alias = !error;
    }
}

string win32_saved_session::message() const
{
    if (!*this) return {};
    if (error) return "Cannot check the .suspend file (Windows error " + to_string(error) +
        "). Check permissions and close any program holding the file.";
    if (alias) return "Open the original configuration to resume or discard its saved session.";
    return "This machine has a saved session. Select Resume to continue. "
        "Keep its configuration, firmware and disks unchanged.";
}

void win32_saved_session::require_clear() const
{
    if (*this) throw runtime_error(message());
}

void win32_saved_session::require_saved() const
{
    if (!*this) throw runtime_error("The saved session is no longer available.");
    if (!recoverable()) throw runtime_error(message());
}

static std::wstring session_mutex_name(const filesystem::path& configuration)
{
    std::wstring canonical = filesystem::weakly_canonical(configuration).wstring();
    CharLowerBuffW(canonical.data(), (DWORD)canonical.size());
    uint64_t identity = 14695981039346656037ULL;
    for (wchar_t c : canonical) { identity ^= (uint16_t)c; identity *= 1099511628211ULL; }
    std::wostringstream name;
    name << L"Local\\ES40.Workstation.Config." << std::hex << identity;
    return name.str();
}

static bool session_inherited_lock(HANDLE expected, bool& resume)
{
    wchar_t value[24];
    const DWORD length = GetEnvironmentVariableW(L"ES40_MANAGER_PANEL", value, _countof(value));
    if (!length || length >= _countof(value) || *value < L'0' || *value > L'9') return false;
    wchar_t* end = nullptr;
    const auto number = wcstoull(value, &end, 10);
    if (*end || !number || number >= UINTPTR_MAX) return false;
    HANDLE file = reinterpret_cast<HANDLE>((UINT_PTR)number);
    DWORD flags = 0;
    if (!GetHandleInformation(file, &flags) || !(flags & HANDLE_FLAG_INHERIT)) return false;
    auto panel = win32_manager_panel::map(file);
    if (!panel) return false;
    HANDLE inherited = panel->configuration_lock;
    if (!GetHandleInformation(inherited, &flags) || !(flags & HANDLE_FLAG_INHERIT)) return false;

    // Acquiring through one handle and releasing through the other verifies the mutex.
    const DWORD result = WaitForSingleObject(inherited, 0);
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) return false;
    if (!ReleaseMutex(expected))
    {
        ReleaseMutex(inherited);
        return false;
    }
    CloseHandle(inherited);
    resume = panel->resume;
    return true;
}

win32_configuration_lock::win32_configuration_lock(const filesystem::path& configuration, bool check_inherited)
{
    const std::wstring name = session_mutex_name(configuration);
    win32_session_handle candidate(CreateMutexW(nullptr, FALSE, name.c_str()));
    const DWORD error = GetLastError();
    if (!candidate) session_error("Unable to lock the machine configuration", error);
    if (check_inherited && GetEnvironmentVariableW(L"ES40_MANAGER_PANEL", nullptr, 0))
    {
        if (error != ERROR_ALREADY_EXISTS || !session_inherited_lock(candidate.value, resume))
            throw runtime_error("The manager's configuration lock does not match this machine.");
    }
    else if (error == ERROR_ALREADY_EXISTS)
        throw std::runtime_error("This machine is already running or its configuration is in use.");
    handle = candidate.release();
}

win32_configuration_lock::~win32_configuration_lock()
{
    if (handle) CloseHandle(handle);
}

static std::vector<wchar_t> session_environment(HWND host, HANDLE stop_request, HANDLE panel)
{
    struct nocase
    {
        bool operator()(const std::wstring& a, const std::wstring& b) const
        { return _wcsicmp(a.c_str(), b.c_str()) < 0; }
    };
    std::map<std::wstring, std::wstring, nocase> values;
    struct environment_guard
    {
        LPWCH block = GetEnvironmentStringsW();
        ~environment_guard() { if (block) FreeEnvironmentStringsW(block); }
    } source;
    if (!source.block) session_error("Unable to read the process environment");
    for (const wchar_t* entry = source.block; *entry; entry += wcslen(entry) + 1)
    {
        const wchar_t* separator = wcschr(entry + (*entry == L'=' ? 1 : 0), L'=');
        if (separator) values[std::wstring(entry, separator)] = separator + 1;
    }
    values[L"ES40_MANAGER_HOST"] = std::to_wstring(reinterpret_cast<uintptr_t>(host));
    values[L"ES40_MANAGER_PID"] = std::to_wstring(GetCurrentProcessId());
    values[L"ES40_MANAGER_STOP"] = std::to_wstring(reinterpret_cast<uintptr_t>(stop_request));
    values[L"ES40_MANAGER_PANEL"] = std::to_wstring(reinterpret_cast<uintptr_t>(panel));
    values[L"ES40_GUI"] = L"win32";
    values.erase(L"ES40_RESTORE"); // Restore requests belong to individual sessions.
    std::vector<wchar_t> result;
    for (const auto& entry : values)
    {
        const std::wstring line = entry.first + L"=" + entry.second;
        result.insert(result.end(), line.begin(), line.end());
        result.push_back(0);
    }
    result.push_back(0);
    return result;
}

struct win32_session::state
{
    std::unique_ptr<win32_configuration_lock> config_lock;
    win32_session_handle process, job, stop_request;
    win32_session_handle screen;
    DWORD screen_id = 0;
    win32_manager_panel::view panel;
    win32_manager_panel::reading reading{};
    HWND host = nullptr, display = nullptr;
    DWORD pid = 0, exit_code = 0;
    bool stopping = false;
    win32_suspend::state final_suspend = win32_suspend::unsupported;

    ~state() { clear(); }
    void clear()
    {
        job.reset();
        process.reset();
        stop_request.reset();
        screen.reset();
        panel.reset();
        reading = {};
        config_lock.reset();
        host = display = nullptr;
        pid = 0;
        stopping = false;
    }
};

win32_session::win32_session() : impl(std::make_unique<state>()) {}
win32_session::~win32_session() = default;
bool win32_session::running() const { return !!impl->process; }
bool win32_session::stopping() const { return impl->stopping; }
DWORD win32_session::process_id() const { return impl->pid; }
DWORD win32_session::exit_code() const { return impl->exit_code; }
HWND win32_session::display() const
{
    const HWND window = impl->display;
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || pid != impl->pid ||
        WaitForSingleObject(impl->process.value, 0) != WAIT_TIMEOUT) return nullptr;
    const HWND parent = GetParent(window);
    if (parent == impl->host) return window;
    // Fullscreen temporarily detaches the primary window from its host.
    return !parent && (controls() & win32_manager_panel::fullscreen) &&
        (GetWindowLongPtrW(window, GWL_STYLE) & WS_POPUP) ? window : nullptr;
}

win32_manager_panel::reading win32_session::panel_reading() const { return impl->reading; }

win32_manager_activity::reading win32_session::activity() const
{
    return impl->panel ? impl->panel->activity.read() : win32_manager_activity::reading{};
}

void win32_session::start(const filesystem::path& executable, const filesystem::path& configuration,
    const filesystem::path& log, HWND host, bool resume)
{
    if (running()) throw std::logic_error("The machine session is already active.");
    DWORD host_pid = 0;
    wchar_t host_class[64] = {};
    if (!GetWindowThreadProcessId(host, &host_pid) || host_pid != GetCurrentProcessId() ||
        !GetClassNameW(host, host_class, 64) || wcscmp(host_class, win32_manager_host_class))
        throw std::runtime_error("The machine console host is invalid.");
    const filesystem::path program = filesystem::absolute(executable).lexically_normal();
    const filesystem::path config = filesystem::absolute(configuration).lexically_normal();
    const filesystem::path output = filesystem::absolute(log).lexically_normal();
    const filesystem::path directory = config.parent_path();
    if (!filesystem::is_regular_file(config)) throw std::runtime_error("The configuration file is missing.");
    session_check_path(config.wstring());
    auto config_lock = std::make_unique<win32_configuration_lock>(config);
    const win32_saved_session saved(config);
    if (resume) saved.require_saved();
    else saved.require_clear();
    SECURITY_ATTRIBUTES security = { sizeof(security), nullptr, TRUE };
    win32_session_handle log_file(CreateFileW(output.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!log_file) session_error("Unable to create the session log");
    win32_session_handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, 0, nullptr));
    if (!input) session_error("Unable to create the child input stream");
    // Keep the configuration locked through manager failure.
    win32_session_handle child_lock;
    if (!DuplicateHandle(GetCurrentProcess(), config_lock->handle, GetCurrentProcess(),
        &child_lock.value, 0, TRUE, DUPLICATE_SAME_ACCESS))
        session_error("Unable to inherit the configuration lock");
    // Stop can precede both the first serial wait and the display window.
    win32_session_handle stop_request(CreateEventW(&security, TRUE, FALSE, nullptr));
    if (!stop_request) session_error("Unable to create the machine stop event");
    win32_session_handle panel_file(CreateFileMappingW(INVALID_HANDLE_VALUE, &security, PAGE_READWRITE,
        0, sizeof(win32_manager_panel), nullptr));
    if (!panel_file) session_error("Unable to create the operator panel");
    auto panel = win32_manager_panel::map(panel_file.value);
    if (!panel) session_error("Unable to map the operator panel");
    panel->configuration_lock = child_lock.value;
    panel->resume = resume;
    GUID key;
    if (SUCCEEDED(CoCreateGuid(&key)))
        StringFromGUID2(key, panel->screen_key, _countof(panel->screen_key));
    win32_session_handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        session_error("Unable to create the machine process job");
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = log_file.value;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<unsigned char> attributes(bytes);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes))
        session_error("Unable to initialize child process attributes");
    struct attribute_guard
    {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~attribute_guard() { DeleteProcThreadAttributeList(list); }
    } attribute_cleanup{startup.lpAttributeList};
    HANDLE handles[] = { input.value, log_file.value, child_lock.value, stop_request.value, panel_file.value };
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        handles, sizeof(handles), nullptr, nullptr))
        session_error("Unable to isolate child process handles");
    std::wstring command = session_quote(program.wstring()) + L" --run " + session_quote(config.wstring());
    std::vector<wchar_t> environment = session_environment(host, stop_request.value, panel_file.value);
    struct child_guard
    {
        PROCESS_INFORMATION info = {};
        ~child_guard()
        {
            if (info.hProcess)
            {
                TerminateProcess(info.hProcess, 1);
                CloseHandle(info.hProcess);
            }
            if (info.hThread) CloseHandle(info.hThread);
        }
    } child;
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
        environment.data(), directory.c_str(), &startup.StartupInfo, &child.info))
        session_error("Unable to start the virtual machine");
    if (!SetHandleInformation(stop_request.value, HANDLE_FLAG_INHERIT, 0))
        session_error("Unable to isolate the machine stop event");
    if (!AssignProcessToJobObject(job.value, child.info.hProcess))
        session_error("Unable to manage the virtual machine process");
    if (ResumeThread(child.info.hThread) == (DWORD)-1)
        session_error("Unable to resume the virtual machine");
    impl->config_lock = std::move(config_lock);
    impl->job.reset(job.release());
    impl->stop_request.reset(stop_request.release());
    impl->panel = std::move(panel);
    impl->process.reset(child.info.hProcess);
    child.info.hProcess = nullptr;
    impl->pid = child.info.dwProcessId;
    impl->host = host;
    impl->display = nullptr;
    impl->exit_code = 0;
    impl->stopping = false;
    impl->final_suspend = win32_suspend::unsupported;
}

bool win32_session::attach_display(HWND display, DWORD announced_pid, int& outputs)
{
    DWORD pid = 0;
    if (!running() || stopping() || impl->display || announced_pid != impl->pid ||
        InterlockedCompareExchangePointer(&impl->panel->command_window, nullptr, nullptr) != display ||
        GetParent(display) != impl->host ||
        !GetWindowThreadProcessId(display, &pid) || pid != impl->pid ||
        WaitForSingleObject(impl->process.value, 0) != WAIT_TIMEOUT) return false;
    impl->display = display;
    outputs = impl->panel->output_count;
    return true;
}

std::wstring win32_session::serial_hint(int port) const
{
    wstring hint;
    if (!impl->panel || stopping()) return hint;
    for (auto& endpoint : impl->panel->serial)
    {
        const LONG bound = InterlockedCompareExchange(&endpoint.port, 0, 0);
        if (!bound || (port >= 0 && bound != port)) continue;
        if (!hint.empty()) hint += L", ";
        hint += endpoint.hint;
    }
    return hint;
}

LONG win32_session::controls() const
{
    return impl->display ? InterlockedCompareExchange(&impl->panel->controls, 0, 0) : 0;
}

DWORD win32_session::display_size() const
{
    if (!display() || stopping()) return 0;
    const DWORD size = InterlockedCompareExchange(&impl->panel->dimensions, 0, 0);
    const unsigned width = LOWORD(size), height = HIWORD(size);
    return width && height && width * height <= win32_manager_screen::max_pixels ? size : 0;
}

bool win32_session::send(win32_manager_action action, LPARAM payload) const
{
    const HWND window = display();
    return window && PostMessageW(window, win32_manager_command, action, payload) != 0;
}

win32_halt::state win32_session::halt_state() const
{
    return impl->panel ? impl->panel->halt.read() : win32_halt::unsupported;
}

bool win32_session::request_halt()
{
    const auto state = halt_state();
    return win32_halt::available(state) && running() && !stopping() &&
        WaitForSingleObject(impl->process.value, 0) == WAIT_TIMEOUT &&
        InterlockedCompareExchange(&impl->panel->halt.status, win32_halt::requested, state) == state;
}

bool win32_session::can_suspend(win32_suspend::state expected) const
{
    return (expected == win32_suspend::ready || expected == win32_suspend::failed) &&
        running() && !stopping() && WaitForSingleObject(impl->process.value, 0) == WAIT_TIMEOUT &&
        suspend_state() == expected;
}

bool win32_session::request_suspend()
{
    const auto state = suspend_state();
    return can_suspend(state) &&
        InterlockedCompareExchange(&impl->panel->suspend.status, win32_suspend::requested, state) == state;
}

win32_suspend::state win32_session::suspend_state() const
{
    return impl->panel ? impl->panel->suspend.read() : impl->final_suspend;
}

std::string win32_session::suspend_error() const
{
    return impl->panel && suspend_state() == win32_suspend::failed ? impl->panel->suspend.error : "";
}

void win32_session::request_screen(DWORD id)
{
    if (!id || !running() || stopping() || impl->screen || !impl->panel->screen_key[0])
        throw runtime_error("Screen capture is unavailable.");
    wchar_t name[80];
    impl->panel->screen_name(name, id);
    win32_session_handle file(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        0, sizeof(win32_manager_screen), name));
    if (!file || GetLastError() == ERROR_ALREADY_EXISTS)
        session_error("Unable to create the screen buffer");
    impl->screen_id = id;
    impl->screen.reset(file.release());
    InterlockedExchange(&impl->panel->screen_request, (LONG)id);
    if (!send(win32_manager_copy_screen, id))
    {
        cancel_screen();
        throw runtime_error("Unable to request the guest screen.");
    }
}

win32_manager_screen::view win32_session::take_screen(HWND sender, LPARAM id)
{
    DWORD pid = 0;
    if (!impl->screen || id != (LPARAM)impl->screen_id || sender != impl->display ||
        !GetWindowThreadProcessId(sender, &pid) || pid != impl->pid ||
        WaitForSingleObject(impl->process.value, 0) != WAIT_TIMEOUT) return {};
    auto screen = win32_manager_screen::map(impl->screen.value);
    if (!screen) session_error("Unable to read the screen buffer");
    const LONG state = InterlockedCompareExchange(&screen->state, 0, 0);
    if (state != win32_manager_screen::ready && state != win32_manager_screen::blank) return {};
    cancel_screen();
    return screen;
}

bool win32_session::screen_pending() const { return !!impl->screen; }

void win32_session::cancel_screen()
{
    if (impl->screen) InterlockedExchange(&impl->panel->screen_request, 0);
    impl->screen.reset();
}

void win32_session::watch_thumbnail(LONG id)
{
    if (impl->panel) InterlockedExchange(&impl->panel->thumbnail.state, id);
}

bool win32_session::read_thumbnail(LONG id, win32_manager_thumbnail::image& image)
{
    if (!impl->panel || id <= 0) return false;
    auto& slot = impl->panel->thumbnail;
    if (InterlockedCompareExchange(&slot.state, 0, 0) != -id) return false;
    const unsigned width = slot.frame.width, height = slot.frame.height;
    if (width <= slot.max_width && height <= slot.max_height)
    {
        image.width = width;
        image.height = height;
        copy_n(slot.frame.pixels, width * height, image.pixels);
    }
    else image.width = image.height = 0;
    InterlockedExchange(&slot.state, id);
    return true;
}

void win32_session::stop()
{
    if (!running() || stopping()) return;
    if (!SetEvent(impl->stop_request.value) && !impl->display)
        session_error("Unable to signal the starting machine");
    watch_thumbnail(0);
    cancel_screen();
    impl->stopping = true;
    send(win32_manager_release);
    // A modal file dialog can dispatch messages while the main pump is blocked.
    send(win32_manager_shutdown);
}

void win32_session::force_stop()
{
    if (!running()) return;
    if (!TerminateJobObject(impl->job.value, 1)) session_error("Unable to stop the virtual machine");
    watch_thumbnail(0);
    cancel_screen();
    impl->stopping = true;
}

bool win32_session::poll()
{
    if (!running()) return false;
    const DWORD status = WaitForSingleObject(impl->process.value, 0);
    if (status == WAIT_FAILED) session_error("Unable to check the virtual machine");
    if (status == WAIT_TIMEOUT)
    {
        impl->panel->read(impl->reading);
        return false;
    }
    if (!GetExitCodeProcess(impl->process.value, &impl->exit_code))
        session_error("Unable to read the virtual machine exit code");
    impl->final_suspend = suspend_state();
    impl->clear();
    return true;
}

struct win32_settings_session::state
{
    unique_ptr<win32_configuration_lock> config_lock;
    win32_session_handle process;
    DWORD pid = 0, exit_code = 0;
};

win32_settings_session::win32_settings_session() : impl(make_unique<state>()) {}
win32_settings_session::~win32_settings_session() = default;
bool win32_settings_session::running() const { return !!impl->process; }
DWORD win32_settings_session::exit_code() const { return impl->exit_code; }

void win32_settings_session::start(const filesystem::path& executable,
    const filesystem::path& configuration)
{
    if (running()) { activate(); return; }
    const filesystem::path program = filesystem::absolute(executable).lexically_normal();
    const filesystem::path config = filesystem::absolute(configuration).lexically_normal();
    const filesystem::path directory = config.parent_path();
    if (!filesystem::is_regular_file(program)) throw runtime_error("The native configuration editor is missing.");
    if (!filesystem::is_regular_file(config)) throw runtime_error("The configuration file is missing.");
    session_check_path(config.wstring());
    auto config_lock = make_unique<win32_configuration_lock>(config);
    win32_saved_session(config).require_clear();
    win32_session_handle child_lock;
    if (!DuplicateHandle(GetCurrentProcess(), config_lock->handle, GetCurrentProcess(),
        &child_lock.value, 0, TRUE, DUPLICATE_SAME_ACCESS))
        session_error("Unable to inherit the settings configuration lock");
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    vector<unsigned char> attributes(bytes);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes))
        session_error("Unable to initialize settings process attributes");
    struct attribute_guard
    {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~attribute_guard() { DeleteProcThreadAttributeList(list); }
    } attribute_cleanup{startup.lpAttributeList};
    HANDLE handles[] = { child_lock.value };
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        handles, sizeof(handles), nullptr, nullptr))
        session_error("Unable to isolate settings process handles");
    const wstring config_argument = session_quote(config.wstring());
    wstring command = session_quote(program.wstring()) + L" " + config_argument + L" " + config_argument;
    PROCESS_INFORMATION information = {};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, directory.c_str(),
        &startup.StartupInfo, &information))
        session_error("Unable to open machine settings");
    win32_session_handle child(information.hProcess), thread(information.hThread);
    impl->config_lock = move(config_lock);
    impl->process.reset(child.release());
    impl->pid = information.dwProcessId;
    impl->exit_code = 0;
}

void win32_settings_session::activate()
{
    if (!running() || WaitForSingleObject(impl->process.value, 0) != WAIT_TIMEOUT) return;
    struct window_search { DWORD pid; HWND window; } found{impl->pid, nullptr};
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL
    {
        auto& search = *reinterpret_cast<window_search*>(parameter);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != search.pid || !IsWindowVisible(window)) return TRUE;
        search.window = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    if (!found.window) return;
    HWND popup = GetLastActivePopup(found.window);
    DWORD popup_pid = 0;
    if (popup && IsWindowVisible(popup) && GetWindowThreadProcessId(popup, &popup_pid) && popup_pid == impl->pid)
        found.window = popup;
    ShowWindow(found.window, IsIconic(found.window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(found.window);
}

bool win32_settings_session::poll()
{
    if (!running()) return false;
    const DWORD status = WaitForSingleObject(impl->process.value, 0);
    if (status == WAIT_FAILED) session_error("Unable to check the settings editor");
    if (status == WAIT_TIMEOUT) return false;
    if (!GetExitCodeProcess(impl->process.value, &impl->exit_code))
        session_error("Unable to read the settings editor exit code");
    impl->process.reset();
    impl->config_lock.reset();
    impl->pid = 0;
    return true;
}
#endif
