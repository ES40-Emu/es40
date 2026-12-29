/* ES40 emulator -- text and file selection for native Windows settings.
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

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>
#include <stdexcept>
#include <string>

namespace win32_editor
{
inline std::wstring wide(const std::string& text, UINT encoding = CP_ACP)
{
    if (text.empty()) return {};
    const int count = MultiByteToWideChar(encoding, 0, text.data(), (int)text.size(), nullptr, 0);
    if (!count) throw std::runtime_error("Unable to decode configuration text.");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(encoding, 0, text.data(), (int)text.size(), result.data(), count);
    return result;
}

inline std::string narrow(const std::wstring& text, UINT encoding = CP_ACP)
{
    if (text.empty()) return {};
    const bool utf8 = encoding == CP_UTF8 || (encoding == CP_ACP && GetACP() == CP_UTF8);
    BOOL substituted = FALSE;
    const DWORD flags = utf8 ? 0 : WC_NO_BEST_FIT_CHARS;
    const int count = WideCharToMultiByte(encoding, flags, text.data(), (int)text.size(), nullptr, 0,
        nullptr, utf8 ? nullptr : &substituted);
    if (!count || substituted) throw std::runtime_error("This value cannot be represented in the active Windows code page.");
    std::string result(count, '\0');
    if (!WideCharToMultiByte(encoding, flags, text.data(), (int)text.size(), result.data(), count,
        nullptr, utf8 ? nullptr : &substituted) || substituted)
        throw std::runtime_error("This value cannot be represented in the active Windows code page.");
    return result;
}

inline std::wstring control_text(const char* source, UINT encoding = CP_ACP)
{
    const std::wstring text = wide(source ? source : "", encoding);
    std::wstring result;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == L'\r')
        { if (i + 1 < text.size() && text[i + 1] == L'\n') ++i; result += L"\r\n"; }
        else if (text[i] == L'\n') result += L"\r\n";
        else result += text[i];
    }
    return result;
}

inline std::wstring window_text(HWND control)
{
    std::wstring text(GetWindowTextLengthW(control) + 1, L'\0');
    GetWindowTextW(control, text.data(), (int)text.size());
    text.resize(wcslen(text.c_str()));
    return text;
}

inline HWND combo_edit(HWND control)
{
    COMBOBOXINFO info = {sizeof(info)};
    if (!GetComboBoxInfo(control, &info) || !info.hwndItem)
        throw std::runtime_error("Unable to access the editable settings control.");
    return info.hwndItem;
}

inline void set_file_selection(HWND input, const std::wstring& value)
{
    narrow(value); // Reject lossy conversions before replacing the draft.
    SetWindowTextW(input, value.c_str());
    SendMessageW(input, EM_SETSEL, 0, -1);
}
}
