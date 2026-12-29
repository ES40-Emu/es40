/* ES40 native machine library.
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
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

std::vector<std::filesystem::path> win32_library_load(const std::filesystem::path& store);
void win32_library_update(const std::filesystem::path& store,
    const std::filesystem::path& configuration, bool add,
    const std::function<void(const std::vector<std::filesystem::path>&)>& create = {});
bool win32_library_same_configuration(const std::filesystem::path& first,
    const std::filesystem::path& second);
std::wstring win32_library_name(const std::filesystem::path& store, const std::filesystem::path& configuration);
void win32_library_rename(const std::filesystem::path& store, const std::filesystem::path& configuration,
    const std::wstring& name);
std::wstring win32_library_notes(const std::filesystem::path& store, const std::filesystem::path& configuration);
void win32_library_save_notes(const std::filesystem::path& store, const std::filesystem::path& configuration,
    const std::wstring& notes);
#endif
