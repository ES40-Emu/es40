/* ES40 emulator -- Windows file picker for the graphical configuration editors.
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
#include <commdlg.h>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

inline std::filesystem::path win32_choose_editor_file(HWND owner, const std::wstring& title,
    const std::filesystem::path& initial, bool allow_new)
{
    const auto directory = initial.parent_path().wstring();
    const auto name = initial.filename().wstring();
    std::vector<wchar_t> path(32768);
    if (name.size() < path.size() && name.find_first_of(L"<>:\"|?*") == std::wstring::npos)
        name.copy(path.data(), name.size());

    OPENFILENAMEW dialog = {sizeof(dialog)};
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = title.c_str();
    dialog.lpstrFilter = L"All files\0*.*\0";
    dialog.lpstrInitialDir = directory.c_str();
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = (DWORD)path.size();
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST |
        (allow_new ? OFN_NOTESTFILECREATE : OFN_FILEMUSTEXIST);
    if (allow_new ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
        return path.data();
    const DWORD error = CommDlgExtendedError();
    if (error) throw std::runtime_error("Unable to open the file chooser (code " + std::to_string(error) + ").");
    return {};
}
