/* ES40 emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2025-2026 by gdwnldsKSC
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 *  This file is based upon Bochs.
 *
 *  Copyright (C) 2002  MandrakeSoft S.A.
 *
 *    MandrakeSoft S.A.
 *    43, rue d'Aboukir
 *    75002 Paris - France
 *    http://www.linux-mandrake.com/
 *    http://www.mandrakesoft.com/
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Lesser General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307 USA
 *
 *  Much of this file was written by:
 *  David Ross
 *  dross@pobox.com
 */

/** \file
 * Win32 hotkey parsing shared by the GUI and configuration editor.
 */
#pragma once

#include <cctype>
#include <cstring>
#include <string>

enum win32_hotkey_modifier : unsigned
{
	WIN32_HOTKEY_CTRL = 1, WIN32_HOTKEY_ALT = 2,
	WIN32_HOTKEY_SHIFT = 4, WIN32_HOTKEY_GUI = 8
};

inline std::string trim_win32_hotkey(const std::string& text)
{
	size_t first = 0, last = text.size();
	while (first < last && std::isspace((unsigned char)text[first])) ++first;
	while (last > first && std::isspace((unsigned char)text[last - 1])) --last;
	return text.substr(first, last - first);
}

inline bool win32_hotkey_text_equals(const std::string& text, const char* name)
{
	if (text.size() != std::strlen(name)) return false;
	for (size_t i = 0; i < text.size(); ++i)
		if (std::tolower((unsigned char)text[i]) !=
			std::tolower((unsigned char)name[i])) return false;
	return true;
}

inline unsigned parse_win32_hotkey_modifier(const std::string& text)
{
	if (win32_hotkey_text_equals(text, "Ctrl") ||
		win32_hotkey_text_equals(text, "Control")) return WIN32_HOTKEY_CTRL;
	if (win32_hotkey_text_equals(text, "Alt") ||
		win32_hotkey_text_equals(text, "Option")) return WIN32_HOTKEY_ALT;
	if (win32_hotkey_text_equals(text, "Shift")) return WIN32_HOTKEY_SHIFT;
	for (const char* name : { "GUI", "Super", "Win", "Windows", "Cmd", "Command", "Meta" })
		if (win32_hotkey_text_equals(text, name)) return WIN32_HOTKEY_GUI;
	return 0;
}

// A single modifier would release input during ordinary typing.
inline bool parse_win32_release_chord(const std::string& text, unsigned& modifiers)
{
	modifiers = 0;
	if (win32_hotkey_text_equals(trim_win32_hotkey(text), "none")) return true;
	unsigned mask = 0;
	size_t start = 0;
	for (;;)
	{
		const size_t end = text.find('+', start);
		const unsigned modifier = parse_win32_hotkey_modifier(
			trim_win32_hotkey(text.substr(start, end - start)));
		if (!modifier || (mask & modifier)) return false;
		if (end == std::string::npos)
		{
			if (!mask) return false;
			modifiers = mask | modifier;
			return true;
		}
		mask |= modifier;
		start = end + 1;
	}
}
