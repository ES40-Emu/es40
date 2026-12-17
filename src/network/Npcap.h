/* ES40 Emulator. SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <windows.h>
#include <string>

// Keep wpcap.dll loaded for the lifetime of the resolved functions.
inline HMODULE load_npcap(std::string &error)
{
	static HMODULE module = nullptr;
	if (module)
		return module;

	// Include System32\Npcap for installations without WinPcap compatibility.
	wchar_t system_dir[MAX_PATH];
	const UINT length = GetSystemDirectoryW(system_dir, MAX_PATH);
	if (length && length < MAX_PATH)
		SetDllDirectoryW((std::wstring(system_dir) + L"\\Npcap").c_str());
	module = LoadLibraryW(L"wpcap.dll");
	const DWORD code = GetLastError(); // Save before resetting the DLL search path.
	SetDllDirectoryW(nullptr);
	if (!module) {
		error = "Could not load Npcap (wpcap.dll, Windows error " +
		        std::to_string(code) + ").\n"
		        "Install or repair the Npcap runtime from https://npcap.com/#download\n"
		        "or use an ES40 NN build if you don't need networking.";
	}
	return module;
}
