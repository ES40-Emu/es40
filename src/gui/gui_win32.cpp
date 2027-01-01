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

 /**
  * \file
  * Win32 GUI implementation. Allows use of gfx without SDL on WIndows
  *
  * $Id$
  *
  * X-1.5        Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.4        Camiel Vanderhoeven                             12-FEB-2008
  *      Moved keyboard code into it's own class (CKeyboard)
  *
  * X-1.3        Camiel Vanderhoeven                             22-JAN-2008
  *      Commented out mousewheel-code, doesn't work with older win32
  *      versions.
  *
  * X-1.2        Camiel Vanderhoeven                             19-JAN-2008
  *      Changed window title.
  *
  * X-1.1        Camiel Vanderhoeven                             19-JAN-2008
  *      Initial version for ES40 emulator.
  *
  **/
#include "../StdAfx.h"

#if defined(_WIN32)
#include <windowsx.h>
#if __has_include(<d3d11.h>) && __has_include(<d2d1_1.h>) && defined(LOAD_LIBRARY_SEARCH_SYSTEM32)
// The Windows 8.1 SDK uses IUnknown before declaring it under C++20.
struct IUnknown;
#include <d3d11.h>
#include <d2d1_1.h>
#define ES40_WIN32_D3D_PROBE
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "config/Configurator.h"
#include "io/KeyboardInput.h"
#include "io/MouseInput.h"
#include "storage/DiskFault.h"
#include "storage/DiskFile.h"
#include "system/System.h"
#include "system/DPR.h"
#include "system/System_flamingo.h"
#include "system/System_jensen.h"
#include "system/System_pelican.h"
#include "system/System_ruby.h"
#include "system/System_sandpiper.h"
#include "system/System_tsunami.h"
#include "keymap.h"
#include "gui.h"
#include "win32_dpi.h"
#include "win32_hotkey.h"
#include "win32_media.h"
#include "win32_manager.h"

class bx_win32_gui_c;
class win32_application;
static LRESULT CALLBACK win32_window_proc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK win32_dispatch_proc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK win32_keyboard_proc(int, WPARAM, LPARAM);
static win32_application* win32_keyboard_application = nullptr;
static const wchar_t win32_window_class[] = L"ES40 Display";
static const wchar_t win32_dispatch_class[] = L"ES40 Display Dispatcher";
static constexpr DWORD win32_window_style = WS_OVERLAPPEDWINDOW;
static constexpr UINT win32_invoke_message = WM_APP + 1;
static constexpr UINT win32_wake_message = WM_APP + 2;
static constexpr UINT win32_reconcile_message = WM_APP + 3;
static constexpr UINT win32_keyboard_message = WM_APP + 4;
static constexpr unsigned win32_print_screen_scan = 0x137;
static constexpr unsigned win32_pause_scan = 0x146;

// Embedded displays use the manager's foreground window.
static bool win32_display_active(HWND window)
{
	return window && IsWindowVisible(window) && GetFocus() == window &&
		GetForegroundWindow() == GetAncestor(window, GA_ROOT);
}

static unsigned win32_key_scan(unsigned key, unsigned scan, bool extended)
{
	// Some virtual keyboards send break codes or omit the scan entirely.
	extended = extended || (scan & 0xff00) == 0xe000;
	if (!(scan & 0x7f)) scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
	const unsigned prefix = scan & 0xff00;
	const unsigned make = scan & 0x7f;
	extended = extended || prefix == 0xe000;
	// Windows appears to make right shift extended even if the native is
	// plain 0x36 during capture, both must identify the same to the guest
	if (key == VK_RSHIFT || (key == VK_SHIFT && make == 0x36)) return 0x36;
	// Keep Pause/Break's E1 sequence distinct from Control and NumLock.
	if (key == VK_SNAPSHOT) return win32_print_screen_scan;
	if (key == VK_NUMLOCK) return 0x145;
	if (key == VK_PAUSE || key == VK_CANCEL ||
		(prefix == 0xe100 && make == 0x1d) || (!extended && make == 0x45))
		return win32_pause_scan;
	return make | (extended ? 0x100 : 0);
}

static LPARAM win32_key_flags(WPARAM key, LPARAM flags)
{
	const unsigned scan = win32_key_scan((unsigned)key, HIWORD(flags) & 0xff,
		(HIWORD(flags) & KF_EXTENDED) != 0);
	return (flags & ~(LPARAM(0x1ff) << 16)) | (LPARAM(scan) << 16);
}

static bool win32_grabbed_key(unsigned key)
{
	return key == VK_LWIN || key == VK_RWIN || key == VK_LCONTROL ||
		key == VK_RCONTROL || key == VK_LMENU || key == VK_RMENU ||
		key == VK_TAB || key == VK_ESCAPE || key == VK_SNAPSHOT;
}

struct win32_captured_key
{
	HWND window;
	unsigned key, scan;
	bool released, repeat;
};

struct win32_native_key
{
	DWORD time;
	unsigned key;
	bool released, pending;
};

struct win32_raw_mouse_position
{
	long long x = 0, y = 0;
	int screen_width = 0, screen_height = 0, screen_left = 0, screen_top = 0;
	USHORT mode = 0;
	bool valid = false;
};

struct win32_call
{
	std::function<void()> fn;
	std::exception_ptr error;
};

// Take the snapshot on the display thread. It pins the unscaled, top-down
// guest pixels (width u32s per row) across later paints and mode changes.
struct win32_frame_snapshot
{
	unsigned width, height;
	u64 revision;
	std::shared_ptr<const std::vector<u32>> pixels;

	// A live frame of all black pixels is distinct from a blank display.
	bool blank() const { return !pixels; }
};

enum class win32_fit { aspect, fill, actual };

struct win32_viewport
{
	int left, top, width, height;
	double guest_per_pixel_x, guest_per_pixel_y;

	bool contains(int x, int y) const
	{
		return x >= left && x - left < width && y >= top && y - top < height;
	}
};

static win32_viewport win32_fit_viewport(int client_width, int client_height,
	unsigned guest_width, unsigned guest_height, win32_fit fit, POINT scroll = {})
{
	if (client_width <= 0 || client_height <= 0 || !guest_width || !guest_height)
		return {};

	if (fit == win32_fit::actual)
	{
		const auto origin = [](int client, int guest, int offset)
		{
			return client >= guest ? (client - guest) / 2 : -std::clamp(offset, 0, guest - client);
		};
		return { origin(client_width, guest_width, scroll.x), origin(client_height, guest_height, scroll.y),
			(int)guest_width, (int)guest_height, 1.0, 1.0 };
	}

	int w = client_width, h = client_height;
	if (fit == win32_fit::aspect)
	{
		// Preserve GDI's truncation when mapping input to the painted rectangle.
		const double scale = (std::min)((double)client_width / guest_width,
			(double)client_height / guest_height);
		w = (int)(guest_width * scale);
		h = (int)(guest_height * scale);
		if (!w || !h) return {};
	}
	return { (client_width - w) / 2, (client_height - h) / 2, w, h,
		(double)guest_width / w, (double)guest_height / h };
}

static win32_viewport win32_window_viewport(HWND window, const RECT& client,
	unsigned width, unsigned height, win32_fit fit)
{
	POINT scroll = {};
	if (fit == win32_fit::actual)
		scroll = { GetScrollPos(window, SB_HORZ), GetScrollPos(window, SB_VERT) };
	return win32_fit_viewport(client.right, client.bottom, width, height, fit, scroll);
}

struct win32_linear_sample
{
	unsigned first, second, fraction;
};

static win32_linear_sample win32_linear_axis(unsigned position,
	unsigned source_size, unsigned target_size)
{
	// Sample pixel centers and clamp at the image edge, as SDL textures do.
	const double source = (std::max)(0.0, (std::min)((double)source_size - 1,
		(position + 0.5) * source_size / target_size - 0.5));
	const unsigned first = (unsigned)source;
	return { first, (std::min)(first + 1, source_size - 1),
		(unsigned)((source - first) * 256 + 0.5) };
}

static u32 win32_linear_mix(u32 first, u32 second, unsigned fraction)
{
	// Interpolate red/blue together and green separately, with 8-bit weights.
	const unsigned inverse = 256 - fraction;
	const u32 rb = (((first & 0x00ff00ff) * inverse +
		(second & 0x00ff00ff) * fraction + 0x00800080) >> 8) & 0x00ff00ff;
	const u32 g = (((first & 0x0000ff00) * inverse +
		(second & 0x0000ff00) * fraction + 0x00008000) >> 8) & 0x0000ff00;
	return rb | g;
}

// Keep character, named and keypad keys distinct, without an SDL dependency.
static constexpr unsigned win32_named_key = 0x10000;
static constexpr unsigned win32_keypad_key = 0x20000;
static const struct { unsigned key; const char* name; } win32_hotkey_names[] = {
	{ win32_named_key | VK_RETURN, "Return" },
	{ win32_named_key | VK_ESCAPE, "Escape" },
	{ win32_named_key | VK_BACK, "Backspace" },
	{ win32_named_key | VK_TAB, "Tab" }, { ' ', "Space" },
	{ win32_named_key | VK_CAPITAL, "CapsLock" },
	{ win32_named_key | VK_SNAPSHOT, "PrintScreen" },
	{ win32_named_key | VK_SCROLL, "ScrollLock" },
	{ win32_named_key | VK_PAUSE, "Pause" },
	{ win32_named_key | VK_INSERT, "Insert" },
	{ win32_named_key | VK_HOME, "Home" },
	{ win32_named_key | VK_PRIOR, "PageUp" },
	{ win32_named_key | VK_DELETE, "Delete" },
	{ win32_named_key | VK_END, "End" },
	{ win32_named_key | VK_NEXT, "PageDown" },
	{ win32_named_key | VK_RIGHT, "Right" },
	{ win32_named_key | VK_LEFT, "Left" },
	{ win32_named_key | VK_DOWN, "Down" },
	{ win32_named_key | VK_UP, "Up" },
	{ win32_named_key | VK_NUMLOCK, "Numlock" },
	{ win32_keypad_key | VK_DIVIDE, "Keypad /" },
	{ win32_keypad_key | VK_MULTIPLY, "Keypad *" },
	{ win32_keypad_key | VK_SUBTRACT, "Keypad -" },
	{ win32_keypad_key | VK_ADD, "Keypad +" },
	{ win32_keypad_key | VK_RETURN, "Keypad Enter" },
	{ win32_keypad_key | VK_DECIMAL, "Keypad ." },
	{ win32_keypad_key | VK_NUMPAD0, "Keypad 0" },
	{ win32_keypad_key | VK_NUMPAD1, "Keypad 1" },
	{ win32_keypad_key | VK_NUMPAD2, "Keypad 2" },
	{ win32_keypad_key | VK_NUMPAD3, "Keypad 3" },
	{ win32_keypad_key | VK_NUMPAD4, "Keypad 4" },
	{ win32_keypad_key | VK_NUMPAD5, "Keypad 5" },
	{ win32_keypad_key | VK_NUMPAD6, "Keypad 6" },
	{ win32_keypad_key | VK_NUMPAD7, "Keypad 7" },
	{ win32_keypad_key | VK_NUMPAD8, "Keypad 8" },
	{ win32_keypad_key | VK_NUMPAD9, "Keypad 9" }
};

struct win32_hotkey_binding
{
	const char* config_name = nullptr;
	unsigned key = 0, modifiers = 0;
	bool enabled = false;
	std::string display;
	bool matches(unsigned host_key, unsigned host_modifiers) const
		{ return enabled && key == host_key && modifiers == host_modifiers; }
};

static win32_hotkey_binding parse_win32_hotkey(CConfigurator* cfg,
	const char* config_name, const char* default_value)
{
	win32_hotkey_binding binding;
	binding.config_name = config_name;
	const char* configured = cfg->get_text_value(config_name, default_value);
	const std::string value = trim_win32_hotkey(configured ? configured : "");
	if (win32_hotkey_text_equals(value, "none")) return binding;
	std::string key_name = value;
	bool invalid = value.empty();
	for (;;)
	{
		const size_t separator = key_name.find('+');
		if (separator == std::string::npos) break;
		const unsigned modifier = parse_win32_hotkey_modifier(
			trim_win32_hotkey(key_name.substr(0, separator)));
		if (!modifier) break;
		if (binding.modifiers & modifier) { invalid = true; break; }
		binding.modifiers |= modifier;
		key_name = trim_win32_hotkey(key_name.substr(separator + 1));
	}
	const struct { const char* alias; const char* name; } aliases[] = {
		{ "PgUp", "PageUp" }, { "PgDn", "PageDown" }, { "PageDn", "PageDown" },
		{ "Esc", "Escape" }, { "Del", "Delete" }, { "Ins", "Insert" },
		{ "KeypadPlus", "Keypad +" }, { "KpPlus", "Keypad +" },
		{ "KeypadMinus", "Keypad -" }, { "KpMinus", "Keypad -" }
	};
	for (const auto& alias : aliases)
		if (win32_hotkey_text_equals(key_name, alias.alias)) key_name = alias.name;
	for (const auto& named : win32_hotkey_names)
		if (win32_hotkey_text_equals(key_name, named.name))
			{ binding.key = named.key; key_name = named.name; break; }
	for (unsigned i = 0; i < 24; ++i)
	{
		const std::string name = "F" + std::to_string(i + 1);
		if (win32_hotkey_text_equals(key_name, name.c_str()))
			{ binding.key = win32_named_key | (VK_F1 + i); key_name = name; break; }
	}
	if (!binding.key && key_name.size() == 1 &&
		(unsigned char)key_name[0] >= 33 && (unsigned char)key_name[0] <= 126)
	{
		// SDL resolves shifted key names (e.g. ! on a US keyboard) to the
		// underlying unshifted key, without adding an implicit Shift modifier.
		const SHORT mapped = VkKeyScanW((wchar_t)(unsigned char)key_name[0]);
		if (mapped != -1 && (HIBYTE(mapped) & 1))
		{
			const unsigned unshifted = MapVirtualKeyW(LOBYTE(mapped), MAPVK_VK_TO_CHAR) & 0xffff;
			if (unshifted >= 33 && unshifted <= 126) key_name[0] = (char)unshifted;
		}
		key_name[0] = (char)std::toupper((unsigned char)key_name[0]);
		binding.key = (unsigned char)key_name[0];
	}
	if (invalid || !binding.key)
	{
		printf("%%WIN32-W-HOTKEY: %s has invalid binding \"%s\"; "
			"action disabled.\n", config_name, value.c_str());
		return binding;
	}
	binding.enabled = true;
	if (binding.modifiers & WIN32_HOTKEY_CTRL) binding.display += "Ctrl+";
	if (binding.modifiers & WIN32_HOTKEY_ALT) binding.display += "Alt+";
	if (binding.modifiers & WIN32_HOTKEY_SHIFT) binding.display += "Shift+";
	if (binding.modifiers & WIN32_HOTKEY_GUI) binding.display += "GUI+";
	binding.display += key_name;
	return binding;
}

static unsigned win32_host_hotkey_key(WPARAM key, unsigned scan)
{
	// Ctrl+Break reports VK_CANCEL, but SDL exposes it as the Pause key.
	if (scan == win32_pause_scan) return win32_named_key | VK_PAUSE;
	// NumLock changes virtual-key codes; SDL keeps keypad keys distinct.
	if (scan >= 0x47 && scan <= 0x53)
	{
		static const unsigned keypad[] = { VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9,
			VK_SUBTRACT, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_ADD,
			VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3, VK_NUMPAD0, VK_DECIMAL };
		return win32_keypad_key | keypad[scan - 0x47];
	}
	if (key == VK_MULTIPLY || key == VK_DIVIDE ||
		(key == VK_RETURN && (scan & 0x100))) return win32_keypad_key | (unsigned)key;
	if (key >= VK_F1 && key <= VK_F24) return win32_named_key | (unsigned)key;
	for (const auto& named : win32_hotkey_names)
		if (named.key == (win32_named_key | (unsigned)key)) return named.key;
	// This does not consume text or change the host's dead-key composition state.
	return MapVirtualKeyW((UINT)key, MAPVK_VK_TO_CHAR) & 0xffff;
}

// Use SDL-style host names in the existing three-column keymap format,
// translated to native identities without requiring SDL in this backend.
static const struct { const char* name; unsigned key; } win32_keymap_names[] = {
	{ "CLEAR", win32_named_key | VK_CLEAR },
	{ "NUMLOCKCLEAR", win32_named_key | VK_NUMLOCK },
	{ "LSHIFT", win32_named_key | VK_LSHIFT }, { "RSHIFT", win32_named_key | VK_RSHIFT },
	{ "LCTRL", win32_named_key | VK_LCONTROL }, { "RCTRL", win32_named_key | VK_RCONTROL },
	{ "LALT", win32_named_key | VK_LMENU }, { "RALT", win32_named_key | VK_RMENU },
	{ "LGUI", win32_named_key | VK_LWIN }, { "RGUI", win32_named_key | VK_RWIN },
	{ "MENU", win32_named_key | VK_APPS }, { "HELP", win32_named_key | VK_HELP },
	{ "KP_ENTER", win32_keypad_key | VK_RETURN },
	{ "KP_PERIOD", win32_keypad_key | VK_DECIMAL },
	{ "KP_DIVIDE", win32_keypad_key | VK_DIVIDE },
	{ "KP_MULTIPLY", win32_keypad_key | VK_MULTIPLY },
	{ "KP_MINUS", win32_keypad_key | VK_SUBTRACT },
	{ "KP_PLUS", win32_keypad_key | VK_ADD },
	{ "KP_EQUALS", win32_keypad_key | VK_OEM_NEC_EQUAL },
	{ "EXCLAIM", '!' }, { "DBLAPOSTROPHE", '"' }, { "HASH", '#' },
	{ "DOLLAR", '$' }, { "AMPERSAND", '&' }, { "APOSTROPHE", '\'' },
	{ "LEFTPAREN", '(' }, { "RIGHTPAREN", ')' }, { "ASTERISK", '*' },
	{ "PLUS", '+' }, { "COMMA", ',' }, { "MINUS", '-' }, { "PERIOD", '.' },
	{ "SLASH", '/' }, { "COLON", ':' }, { "SEMICOLON", ';' },
	{ "LESS", '<' }, { "EQUALS", '=' }, { "GREATER", '>' },
	{ "QUESTION", '?' }, { "AT", '@' }, { "LEFTBRACKET", '[' },
	{ "BACKSLASH", '\\' }, { "RIGHTBRACKET", ']' }, { "CARET", '^' },
	{ "UNDERSCORE", '_' }, { "GRAVE", '`' }
};

static u32 win32_keymap_symbol(const char* name)
{
	if (strncmp(name, "SDLK_", 5)) return BX_KEYMAP_UNKNOWN;
	const std::string key = name + 5;
	if (key.size() == 1 && std::isalnum((unsigned char)key[0]) &&
		(unsigned char)key[0] < 128)
		return (unsigned)std::toupper((unsigned char)key[0]);
	if (key.size() == 4 && key.compare(0, 3, "KP_") == 0 &&
		key[3] >= '0' && key[3] <= '9')
		return win32_keypad_key | (VK_NUMPAD0 + key[3] - '0');
	for (unsigned i = 0; i < 24; ++i)
		if (key == "F" + std::to_string(i + 1)) return win32_named_key | (VK_F1 + i);
	for (const auto& named : win32_hotkey_names)
		if (win32_hotkey_text_equals(key, named.name)) return named.key;
	for (const auto& named : win32_keymap_names)
		if (key == named.name) return named.key;
	return BX_KEYMAP_UNKNOWN;
}

static unsigned win32_host_mapping_key(WPARAM key, unsigned scan)
{
	// WM_KEY* uses generic modifier VKs; the scan identifies each side.
	switch (scan)
	{
	case win32_pause_scan: return win32_named_key | VK_PAUSE;
	case 0x2a: return win32_named_key | VK_LSHIFT;
	case 0x36: return win32_named_key | VK_RSHIFT;
	case 0x1d: return win32_named_key | VK_LCONTROL;
	case 0x11d: return win32_named_key | VK_RCONTROL;
	case 0x38: return win32_named_key | VK_LMENU;
	case 0x138: return win32_named_key | VK_RMENU;
	}
	if (scan >= 0x47 && scan <= 0x53) return win32_host_hotkey_key(key, scan);
	// SDL's default key events normalize symbol-based number rows to digits.
	if (key >= '0' && key <= '9') return (unsigned)key;
	if (key == VK_OEM_NEC_EQUAL) return win32_keypad_key | VK_OEM_NEC_EQUAL;
	for (const auto& named : win32_keymap_names)
		if (named.key == (win32_named_key | (unsigned)key)) return named.key;
	return win32_host_hotkey_key(key, scan);
}

static unsigned win32_host_mouse_buttons()
{
	return ((GetKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0) |
		((GetKeyState(VK_RBUTTON) & 0x8000) ? 2 : 0) |
		((GetKeyState(VK_MBUTTON) & 0x8000) ? 4 : 0);
}

static unsigned win32_key_state_key(unsigned key, unsigned scan)
{
	// WM_KEY* reports generic modifier VKs, but each side can be held alone.
	if (key == VK_SHIFT) return scan == 0x36 ? VK_RSHIFT : VK_LSHIFT;
	if (key == VK_CONTROL) return scan & 0x100 ? VK_RCONTROL : VK_LCONTROL;
	if (key == VK_MENU) return scan & 0x100 ? VK_RMENU : VK_LMENU;
	return key < 256 ? key : 0;
}

static unsigned win32_mouse_button_flags(unsigned buttons)
{
	return ((buttons & 1) ? MK_LBUTTON : 0) |
		((buttons & 2) ? MK_RBUTTON : 0) | ((buttons & 4) ? MK_MBUTTON : 0);
}

// One application owns the output bindings, window thread and guest input.
class win32_application
{
public:
	explicit win32_application(CConfigurator* cfg);
	~win32_application();
	bx_win32_gui_c& create_display();
	bx_win32_gui_c& display_for_output(const std::string&, unsigned);
	const bx_win32_gui_c* find_display_for_output(const std::string&, unsigned) const;
	void connect_manager();
	bool manager_stopped() const;
	void startup_wait(int port);
	void serial_listening(const std::string& host, int port, bool raw);
	int startup_choice(const std::string& question, const std::vector<std::string>& choices);
	void initialize();
	void pump();
	void stop();
	void invoke(std::function<void()> fn);
	void exit_displays();
	void poll_input(unsigned current_key_scan = 512);
	void pause_input();
	void resume_input() { input_paused = false; release_grabbed_keys(); set_keyboard_capture(capture_owner != nullptr); }
	void detach_input() { keyboard = nullptr; mouse = nullptr; system = nullptr; publish_controls(); set_keyboard_capture(false); }
	void request_shutdown();
	void request_reset();
	LONG guest_controls() const;
	void publish_controls(win32_manager_action view = {});
	bool has_keyboard() const { return keyboard != nullptr; }
	bool accepts_key_press(const bx_win32_gui_c* display, unsigned scan, bool repeat) const
	{
		// Only repeat a press that reached this guest during capture.
		return capture_owner == display && !keyboard_capture_starting && (!repeat || guest_keys[scan]);
	}
	void toggle_media(HWND parent);
	void enable_suspend(const char* configuration)
		{ if (manager_panel && outputs.size() <= 1) suspend_config = configuration; }
	void request_suspend();
	void update_halt(ULONGLONG now);
	void suspend_result(const char* reason) noexcept
		{ if (manager_panel) manager_panel->suspend.finish(reason); }
	void record_callback_error() noexcept;
	void observe_key(unsigned scan, unsigned virtual_key, bool released, bool repeat, bool release_previous_press = true);
	void send_key(unsigned scan, bool released, unsigned host_key = 0, unsigned virtual_key = 0);
	bool consume_hotkey_key(unsigned scan, bool released, bool repeat, bool allow_repeat = false);
	bool release_chord_event(unsigned scan, unsigned held, bool released, bool repeat);
	void cancel_release_chord() { release_keys = 0; }
	void suppress_hotkey_keys(unsigned scan, unsigned modifiers, bool release_modifiers = true);
	void suppress_fullscreen_key(unsigned scan);
	void send_ctrl_alt_delete();
	void send_mouse(int dx, int dy, int dz, unsigned buttons);
	void send_host_mouse(double dx, double dy, int dz, unsigned buttons);
	void set_mouse_capture(bx_win32_gui_c* target);
	void claim_fullscreen_monitor(bx_win32_gui_c* target);
	void show_secondary_displays();
	void copy_screen(const bx_win32_gui_c& display, DWORD id);
	void release_input_session();
	void release_media_input();
	bool media_key_event(UINT, WPARAM, LPARAM, bool synthetic_key = false);
	bool needs_print_screen_press() const
		{ return keyboard && !input_paused && !shutting_down && !print_screen_down_seen; }
	bool capture_keyboard_event(WPARAM, const KBDLLHOOKSTRUCT&) noexcept;
	void dispatch_captured_keys();
	bool filter_native_altgr(UINT, WPARAM, LPARAM);
	bool consume_native_key(unsigned, unsigned, bool, DWORD);
	unsigned keyboard_modifiers() const;
	bool dispatching_captured_key = false;
	bx_win32_gui_c* window_owner(HWND window) const;
	bx_keymap_c* keymap() const { return shared_keymap.get(); }
	HWND manager_host() const { return managed_host; }
	size_t output_count() const { return outputs.size(); }

	// Accessed only on the application thread, including callbacks.
	std::map<HWND, bx_win32_gui_c*> windows;
	bx_win32_gui_c* capture_owner = nullptr;
	unsigned mouse_buttons = 0;
	win32_media_selector media;
	win32_hotkey_binding hotkey_mouse_capture, hotkey_media, hotkey_ctrl_alt_delete, hotkey_reset_window;
	win32_hotkey_binding hotkey_scale_up, hotkey_scale_down, hotkey_release_input;
	int configured_scale = 1;
	bool scale_change_enable = false;
	win32_fit configured_fit = win32_fit::aspect;
	win32_fit video_fit = win32_fit::aspect;
	bool video_linear = true;
	std::string video_renderer;
	bool mouse_absolute = false;
	bool configured_capture_on_click = true;
	bool capture_on_click = true;
	bool input_paused = false;
	bool shutting_down = false;
private:
	bool apply_view(LONG controls, win32_manager_action action);
	void release_guest_keys();
	void reconcile_keyboard_releases(unsigned current_key_scan);
	void reconcile_mouse_releases();
	bool set_raw_mouse_target(HWND);
	void discard_raw_mouse_input(HWND);
	void sync_input();
	void set_keyboard_capture(bool);
	void release_grabbed_keys();
	SHORT keyboard_key_state(unsigned) const;
	CConfigurator* cfg;
	std::unique_ptr<bx_keymap_c> shared_keymap;
	std::vector<std::unique_ptr<bx_win32_gui_c>> displays;
	std::map<std::pair<std::string, unsigned>, bx_win32_gui_c*> outputs;
	const DWORD owner_thread = GetCurrentThreadId();
	HWND dispatcher = nullptr;
	HWND managed_host = nullptr;
	HANDLE manager_process = nullptr;
	HANDLE manager_stop = nullptr;
	win32_manager_panel::view manager_panel;
	LONG reported_size = 0;
	const char* suspend_config = nullptr;
	ULONGLONG halt_deadline = 0;
	std::atomic<bool> activity[win32_manager_activity::count]{};
	bool has_storage = false;
	int reported_port = -1;
	DWORD manager_pid = 0;
	HWND raw_mouse_target = nullptr;
	unsigned mouse_capture_transition = 0;
	bool fullscreen_handoff = false;
	EXECUTION_STATE previous_execution_state = 0;
	std::atomic<bool> running{ false };
	KeyboardInput* keyboard = nullptr;
	MouseInput* mouse = nullptr;
	CSystem* system = nullptr;
	bool guest_mouse_captured = false;
	double mouse_speed = 1.0;
	bool mouse_invert_x = false, mouse_invert_y = false;
	// One guest pointer retains fractional motion across output handoffs.
	double mouse_remainder_x = 0.0, mouse_remainder_y = 0.0;
	bool input_reset_pending = false;
	bool keyboard_use_mapping = false;
	bool guest_keys[512] = {};
	u32 guest_key_by_scan[512] = {};
	unsigned host_virtual_key_by_scan[512] = {};
	unsigned guest_virtual_key_by_scan[512] = {};
	bool guest_key_state_ambiguous[512] = {};
	bool reconciled_key_releases[512] = {};
	bool pending_keyboard_releases[512] = {};
	bool swallowed_hotkey_keys[512] = {};
	bool fullscreen_hotkey_pressed[512] = {};
	unsigned release_keys = 0;
	// Physical press history survives guest releases at focus/dialog barriers.
	bool print_screen_down_seen = false;
	// Keep physical Control provenance separate from guest/session releases.
	bool native_altgr_control = false, native_left_control_down = false;
	bool native_altgr_press_pending = false;
	bool native_altgr_release_pending = false;
	DWORD native_altgr_release_time = 0;
	HHOOK keyboard_hook = nullptr;
	bool keyboard_hook_failed = false;
	bool keyboard_capture_starting = false;
	bool hook_scan_down[512] = {};
	bool captured_key_down[256] = {}, pre_hook_key_down[256] = {};
	// Bounded storage keeps allocation and guest work out of the hook callback.
	static constexpr unsigned keyboard_queue_capacity = 1024;
	win32_captured_key captured_keys[keyboard_queue_capacity] = {};
	unsigned captured_key_first = 0, captured_key_count = 0;
	win32_native_key native_keys[keyboard_queue_capacity] = {};
	unsigned next_native_key = 0;
	std::exception_ptr callback_error;
};

class win32_linear_filter
{
public:
	const u32* scale(const win32_frame_snapshot&, unsigned, unsigned);
private:
	std::vector<u32> filtered_pixels;
	std::vector<win32_linear_sample> linear_columns;
};

static constexpr UINT_PTR win32_present_timer = 1;
static constexpr UINT_PTR win32_frame_timer = 2;

// The window thread owns the presenter. A submission borrows the paint DC
// and frame only until it returns, so detach has no queued work to drain.
class win32_presenter
{
public:
	win32_presenter() = default;
	win32_presenter(const win32_presenter&) = delete;
	win32_presenter& operator=(const win32_presenter&) = delete;
	~win32_presenter() { detach(); }

	void attach(HWND hwnd, const char* choice);
	void request_frame();
	void timer(UINT_PTR id);
	void submit(HWND, HDC, const win32_frame_snapshot&, win32_fit fit, bool linear);
	void detach();
private:
	bool visible() const
		{ return target && IsWindowVisible(target) && !IsIconic(GetAncestor(target, GA_ROOT)); }
	void prepare_paint_buffer(HDC, int, int);
	void release_paint_buffer();
	HWND target = nullptr;
	std::chrono::steady_clock::time_point next_frame = {};
	bool frame_pending = false;
#ifdef ES40_WIN32_D3D_PROBE
	void allocate_device();
	std::unique_ptr<struct win32_d3d> accelerated;
	bool drawing = false, hardware = false, automatic = false;
#endif
	win32_linear_filter filter;
	HDC paint_dc = nullptr;
	HBITMAP paint_bitmap = nullptr;
	HGDIOBJ paint_original_bitmap = nullptr;
	int paint_width = 0, paint_height = 0;
};

// The display receives pointer events even while it owns mouse capture.
struct win32_fullscreen_strip
{
	HWND popup = nullptr;
	RECT bounds = {}, release = {}, exit = {};
	const RECT* hot = nullptr;
	const RECT* pressed = nullptr;
	int dpi = 96;
	bool captured = false;

	int px(int value) const { return MulDiv(value, dpi, 96); }

	void hide()
	{
		if (!popup) return;
		if (captured && GetFocus() == GetWindow(popup, GW_OWNER)) SetCursor(nullptr);
		DestroyWindow(popup);
	}

	void show(HWND display, const wchar_t* title, LONG width, bool grabbed)
	{
		static const wchar_t name[] = L"ES40 Fullscreen Strip";
		WNDCLASSW wc = {};
		wc.lpfnWndProc = procedure;
		wc.hInstance = GetModuleHandle(nullptr);
		wc.lpszClassName = name;
		if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;

		dpi = (std::min)(win32_window_dpi(display), MulDiv(width, 96, 320));
		const int w = (std::min)(px(510), (int)width), h = px(42);
		bounds = { (width - w) / 2, 0, (width - w) / 2 + w, h };
		exit = { w - px(139), px(5), w - px(5), h - px(5) };
		release = { w - px(269), px(5), exit.left - px(5), exit.bottom };
		POINT origin = { bounds.left, 0 };
		if (!ClientToScreen(display, &origin)) return;
		hot = pressed = nullptr;
		captured = grabbed;
		popup = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, name, title, WS_POPUP,
			origin.x, origin.y, w, h, display, nullptr, wc.hInstance, this);
		if (popup) ShowWindow(popup, SW_SHOWNOACTIVATE);
	}

	void paint(HWND hwnd, HDC dc)
	{
		RECT area;
		GetClientRect(hwnd, &area);
		FillRect(dc, &area, GetSysColorBrush(COLOR_BTNFACE));
		FrameRect(dc, &area, GetSysColorBrush(COLOR_WINDOWFRAME));
		HFONT font = win32_create_font(px(14), FW_NORMAL, L"Segoe UI");
		HGDIOBJ old = SelectObject(dc, font);
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
		const UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
		wchar_t title[256] = {};
		GetWindowTextW(hwnd, title, _countof(title));
		area.left = px(12);
		area.right = release.left - px(8);
		DrawTextW(dc, title, -1, &area, flags);
		const auto button = [&](RECT& rect, const wchar_t* label)
		{
			if (hot == &rect)
				FillRect(dc, &rect, GetSysColorBrush(COLOR_HIGHLIGHT));
			else
				DrawFrameControl(dc, &rect, DFC_BUTTON, DFCS_BUTTONPUSH);
			SetTextColor(dc, GetSysColor(hot == &rect ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT));
			DrawTextW(dc, label, -1, &rect, flags | DT_CENTER);
		};
		if (captured) button(release, L"Release input");
		else DrawTextW(dc, L"Input released", -1, &release, flags | DT_CENTER);
		button(exit, L"Exit full screen");
		SelectObject(dc, old);
		DeleteObject(font);
	}

	static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
	{
		if (msg == WM_NCCREATE)
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lparam)->lpCreateParams);
		auto* self = reinterpret_cast<win32_fullscreen_strip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if (msg == WM_NCHITTEST) return HTTRANSPARENT;
		if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
		if (msg == WM_SYSCOLORCHANGE) InvalidateRect(hwnd, nullptr, FALSE);
		if (self && msg == WM_NCDESTROY) self->popup = nullptr;
		if (self && msg == WM_PAINT)
		{
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(hwnd, &ps);
			self->paint(hwnd, dc);
			EndPaint(hwnd, &ps);
			return 0;
		}
		return DefWindowProcW(hwnd, msg, wparam, lparam);
	}
};

class bx_win32_gui_c : public bx_gui_c
{
public:
	bx_win32_gui_c(win32_application& app, std::size_t ordinal)
		: application(app), window_title(L"ES40 - Output " + std::to_wstring(ordinal)), primary(ordinal == 0) {}
	void specific_init(unsigned, unsigned) override;
	// GPU renderers submit complete ARGB frames, including VGA text, as with SDL.
	void text_update(u8*, u8*, unsigned long, unsigned long,
		bx_vga_tminfo_t, unsigned) override {}
	void graphics_tile_update(u8*, unsigned, unsigned) override {}
	bx_svga_tileinfo_t* graphics_tile_info(bx_svga_tileinfo_t*) override { return nullptr; }
	u8* graphics_tile_get(unsigned, unsigned, unsigned*, unsigned*) override { return nullptr; }
	void graphics_tile_update_in_place(unsigned, unsigned, unsigned, unsigned) override {}
	void graphics_frame_update(const u32*, unsigned, unsigned) override;
	void handle_events() override;
	void flush() override {}
	void clear_screen() override;
	bool palette_change(unsigned, unsigned, unsigned, unsigned) override { return true; }
	void dimension_update(unsigned, unsigned, unsigned = 0,
		unsigned = 0, unsigned = 8) override;
	void mouse_enabled_changed_specific(bool) override;
	void get_capabilities(u16*, u16*, u16*) override;
	void exit() override;
	void exit_application() override;
	bx_gui_c& display_for_output(const std::string& path, unsigned id) override
		{ return application.display_for_output(path, id); }
	const bx_gui_c* find_display_for_output(const std::string& path, unsigned id) const override
		{ return application.find_display_for_output(path, id); }
	bool requires_main_thread() override { return true; }
	void main_thread_init() override { application.initialize(); }
	void main_thread_pump() override { application.pump(); }
	void main_thread_stop() override { application.stop(); }
	void startup_wait(int port) override { application.startup_wait(port); }
	bool managed() const override { return application.manager_host() != nullptr; }
	void serial_listening(const std::string& host, int port, bool raw) override
		{ application.serial_listening(host, port, raw); }
	int startup_choice(const std::string& question, const std::vector<std::string>& choices) override
		{ return application.startup_choice(question, choices); }
	void enable_suspend(const char* configuration) override { application.enable_suspend(configuration); }
	void suspend_result(const char* reason) noexcept override { application.suspend_result(reason); }
	void pause_guest_input() override
		{ application.invoke([this] { application.pause_input(); }); }
	void resume_guest_input() override
		{ application.invoke([this] { application.resume_input(); }); }
	void detach_guest_input() override
		{ application.invoke([this] { application.detach_input(); }); }
private:
	friend class win32_application;
	friend LRESULT CALLBACK win32_window_proc(HWND, UINT, WPARAM, LPARAM);
	void initialize_window();
	void dimension_update_impl(unsigned, unsigned);
	int window_scale() const;
	void update_driven_size();
	RECT window_rect_for_client(int, int) const;
	void resize_window_to_guest();
	void reset_window_size();
	void adjust_window_scale(int);
	void update_window_geometry(bool resized = true);
	void update_scrollbars();
	void scroll_view(int bar, int request, int lines = 1);
	void exit_impl();
	void update_title();
	win32_frame_snapshot snapshot() const
		{ return { width, height, frame_revision, pixels }; }
	void publish_thumbnail(win32_manager_thumbnail& slot);
	void mouse_event(int, int, int, unsigned, bool motion = false);
	void raw_mouse_event(HRAWINPUT);
	void reset_absolute_mouse_position()
		{ mouse_position_valid = false; raw_mouse_positions.clear(); }
	bool confine_mouse();
	struct window_state
	{
		HWND parent = nullptr, focus = nullptr;
		LONG_PTR style = 0, extended = 0;
		WINDOWPLACEMENT placement = { sizeof(WINDOWPLACEMENT) };
	};
	bool apply_window(const window_state& state, const RECT* bounds);
	void fit_fullscreen();
	bool strip_event(UINT, WPARAM, LPARAM);
	bool embedded() const { return embedded_host && !detached && !fullscreen; }
	void change_window(bool full, bool separate, const POINT* drop = nullptr);
	void toggle_fullscreen() { change_window(!fullscreen, detached); }
	void set_detached(bool separate, const POINT* drop = nullptr);
	LRESULT window_event(HWND, UINT, WPARAM, LPARAM, bool synthetic_key = false);
	win32_application& application;
	HWND window = nullptr;
	const std::wstring window_title;
	const bool primary;
	HWND embedded_host = nullptr;
	std::shared_ptr<std::vector<u32>> pixels;
	u64 frame_revision = 0;
	LONG thumbnail_id = 0;
	u64 thumbnail_revision = 0;
	win32_linear_filter thumbnail_filter;
	win32_presenter presenter;
	win32_fullscreen_strip strip;
	unsigned width = 0, height = 0;
	int driven_width = 0, driven_height = 0;
	bool pending_guest_resize = false;
	bool updating_scrollbars = false;
	int scroll_remainder = 0;
	int runtime_scale_override = 0;
	int mouse_last_x = 0, mouse_last_y = 0;
	bool mouse_position_valid = false, mouse_tracking = false;
	std::map<HANDLE, win32_raw_mouse_position> raw_mouse_positions;
	int wheel_remainder = 0;
	unsigned ignored_mouse_buttons = 0;
	bool retired = false;
	bool detached = false;
	bool fullscreen = false;
	bool window_transition = false;
	window_state docked, windowed;
	HMONITOR detached_monitor = nullptr;
	RECT detached_bounds = {}; // Relative to the monitor work area.
};

static std::unique_ptr<win32_application> win32_app;

static const u32 win32_to_bx_key[2][0x100] =
{
  {     /* normal-keys */
	/* 0x00 - 0x0f */
	0,
	BX_KEY_ESC,
	BX_KEY_1,
	BX_KEY_2,
	BX_KEY_3,
	BX_KEY_4,
	BX_KEY_5,
	BX_KEY_6,
	  BX_KEY_7,
	  BX_KEY_8,
	  BX_KEY_9,
	  BX_KEY_0,
	  BX_KEY_MINUS,
	  BX_KEY_EQUALS,
		BX_KEY_BACKSPACE,
		BX_KEY_TAB,

		/* 0x10 - 0x1f */
		BX_KEY_Q,
		BX_KEY_W,
		BX_KEY_E,
		BX_KEY_R,
		BX_KEY_T,
		BX_KEY_Y,
		BX_KEY_U,
		  BX_KEY_I,
		  BX_KEY_O,
		  BX_KEY_P,
		  BX_KEY_LEFT_BRACKET,
		  BX_KEY_RIGHT_BRACKET,
			BX_KEY_ENTER,
			BX_KEY_CTRL_L,
			BX_KEY_A,
			BX_KEY_S,

			/* 0x20 - 0x2f */
			BX_KEY_D,
			BX_KEY_F,
			BX_KEY_G,
			BX_KEY_H,
			BX_KEY_J,
			BX_KEY_K,
			BX_KEY_L,
			  BX_KEY_SEMICOLON,
			  BX_KEY_SINGLE_QUOTE,
			  BX_KEY_GRAVE,
			  BX_KEY_SHIFT_L,
				BX_KEY_BACKSLASH,
				BX_KEY_Z,
				BX_KEY_X,
				BX_KEY_C,
				BX_KEY_V,

				/* 0x30 - 0x3f */
				BX_KEY_B,
				BX_KEY_N,
				BX_KEY_M,
				BX_KEY_COMMA,
				BX_KEY_PERIOD,
				BX_KEY_SLASH,
				  BX_KEY_SHIFT_R,
				  BX_KEY_KP_MULTIPLY,
				  BX_KEY_ALT_L,
				  BX_KEY_SPACE,
					BX_KEY_CAPS_LOCK,
					BX_KEY_F1,
					BX_KEY_F2,
					BX_KEY_F3,
					BX_KEY_F4,
					BX_KEY_F5,

					/* 0x40 - 0x4f */
					BX_KEY_F6,
					BX_KEY_F7,
					BX_KEY_F8,
					BX_KEY_F9,
					BX_KEY_F10,
					BX_KEY_PAUSE,
					  BX_KEY_SCRL_LOCK,
					  BX_KEY_KP_HOME,
					  BX_KEY_KP_UP,
					  BX_KEY_KP_PAGE_UP,
						BX_KEY_KP_SUBTRACT,
						BX_KEY_KP_LEFT,
						BX_KEY_KP_5,
						BX_KEY_KP_RIGHT,
						  BX_KEY_KP_ADD,
						  BX_KEY_KP_END,

						  /* 0x50 - 0x5f */
						  BX_KEY_KP_DOWN,
						  BX_KEY_KP_PAGE_DOWN,
						  BX_KEY_KP_INSERT,
							BX_KEY_KP_DELETE,
							0,
							0,
							BX_KEY_LEFT_BACKSLASH,
							BX_KEY_F11,
							  BX_KEY_F12,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,

							  /* 0x60 - 0x6f */
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,

							  /* 0x70 - 0x7f */
							  0,  /* Todo: "Katakana" key ( ibm 133 ) for Japanese 106 keyboard */
							  0,
							  0,
							  0,  /* Todo: "Ro" key ( ibm 56 ) for Japanese 106 keyboard */
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,  /* Todo: "convert" key ( ibm 132 ) for Japanese 106 keyboard */
							  0,
							  0,  /* Todo: "non-convert" key ( ibm 131 ) for Japanese 106 keyboard */
							  0,
							  0,  /* Todo: "Yen" key ( ibm 14 ) for Japanese 106 keyboard */
							  0,
							  0,
							},
							{     /* extended-keys */
							  /* 0x00 - 0x0f */
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,

							  /* 0x10 - 0x1f */
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  BX_KEY_KP_ENTER,
							  BX_KEY_CTRL_R,
							  0,
							  0,

							  /* 0x20 - 0x2f */
							  0,
							  BX_KEY_POWER_CALC,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,
							  0,

							  /* 0x30 - 0x3f */
							  0,
							  0,
							  BX_KEY_INT_HOME,
							  0,
							  0,
							  BX_KEY_KP_DIVIDE,
							  0,
							  BX_KEY_PRINT,
								BX_KEY_ALT_R,
								0,
								0,
								0,
								0,
								0,
								0,
								0,

								/* 0x40 - 0x4f */
								0,
								0,
								0,
								0,
								0,
								BX_KEY_NUM_LOCK,
								BX_KEY_PAUSE,
								BX_KEY_HOME,
								BX_KEY_UP,
								  BX_KEY_PAGE_UP,
								  0,
								  BX_KEY_LEFT,
								  0,
								  BX_KEY_RIGHT,
								  0,
								  BX_KEY_END,

								  /* 0x50 - 0x5f */
								  BX_KEY_DOWN,
								  BX_KEY_PAGE_DOWN,
								  BX_KEY_INSERT,
									BX_KEY_DELETE,
									0,
									0,
									0,
									0,
									0,
									0,
									0,
									BX_KEY_WIN_L,
									BX_KEY_WIN_R,
									  BX_KEY_MENU,
									  BX_KEY_POWER_POWER,
									  BX_KEY_POWER_SLEEP,

									  /* 0x60 - 0x6f */
									  0,
									  0,
									  0,
									  BX_KEY_POWER_WAKE,
									  0,
									  BX_KEY_INT_SEARCH,
									  BX_KEY_INT_FAV,
									  0,
										BX_KEY_INT_STOP,
										BX_KEY_INT_FORWARD,
										BX_KEY_INT_BACK,
										BX_KEY_POWER_MYCOMP,
										  BX_KEY_INT_MAIL,
										  0,
										  0,
										  0,
										}
};


win32_application::win32_application(CConfigurator* cfg)
	: media([this](UINT msg, WPARAM key, LPARAM flags) { return media_key_event(msg, key, flags); },
		[this] { release_media_input(); }),
	  cfg(cfg), shared_keymap(new bx_keymap_c(cfg)) {}

win32_application::~win32_application()
{
	// Normal teardown is explicit after the workers join. Cover startup errors
	// too; before main_thread_init(), no display can have native resources.
	try { exit_displays(); } catch (...) {}
	for (const auto& display : displays)
		if (bx_gui == display.get()) bx_gui = nullptr;
	if (bx_keymap == shared_keymap.get()) bx_keymap = nullptr;
}

bx_win32_gui_c& win32_application::create_display()
{
	if (shutting_down)
		FAILURE(Win32, "Cannot create a display after application shutdown");
	auto display = std::make_unique<bx_win32_gui_c>(*this, displays.size());
	displays.push_back(std::move(display));
	return *displays.back();
}

bx_win32_gui_c& win32_application::display_for_output(
	const std::string& device_path, unsigned output_id)
{
	if (shutting_down)
		FAILURE(Win32, "Cannot bind a display after application shutdown");
	if (device_path.empty())
		FAILURE(Configuration, "Display output requires a device identity");
	const auto key = std::make_pair(device_path, output_id);
	const auto existing = outputs.find(key);
	if (existing != outputs.end()) return *existing->second;
	const auto entry = outputs.emplace(key, nullptr).first;
	try
	{
		entry->second = outputs.size() == 1 && !displays.empty()
			? displays.front().get() : &create_display();
	}
	catch (...) { outputs.erase(entry); throw; }
	return *entry->second;
}

const bx_win32_gui_c* win32_application::find_display_for_output(
	const std::string& device_path, unsigned output_id) const
{
	if (shutting_down || device_path.empty()) return nullptr;
	const auto entry = outputs.find(std::make_pair(device_path, output_id));
	return entry == outputs.end() ? nullptr : entry->second;
}

int libwin32_LTX_plugin_init(CConfigurator* cfg)
{
	if (bx_gui || win32_app)
		FAILURE(Configuration, "A GUI application is already installed");
	win32_enable_dpi_awareness();
	auto app = std::make_unique<win32_application>(cfg);
	// Devices may wait for input before main_thread_init().
	app->connect_manager();
	auto& initial_display = app->create_display();
	win32_app = std::move(app);
	bx_gui = &initial_display;
	bx_keymap = win32_app->keymap();
	printf("%%GUI-I-INS: Installing win32 module as the ES40 GUI\n");
	return 0;
}

void libwin32_LTX_plugin_fini() {}

#ifdef ES40_WIN32_D3D_PROBE
// One device per display. The swap chain borrows it and only owns the probe HWND.
struct win32_swap_chain
{
	ID3D11Device* device;
	ID3D11DeviceContext* immediate;
	ID2D1DeviceContext* context;
	ID2D1Bitmap1* image = nullptr;
	bool owns_window = false;
	HWND window = nullptr;
	IDXGIFactory* factory = nullptr;
	IDXGISwapChain* chain = nullptr;
	UINT width = 0, height = 0;
	bool occluded = false;
	const char* stage = "DXGI factory";

	void unbind()
	{
		context->SetTarget(nullptr);
		immediate->ClearState();
		immediate->Flush();
	}

	~win32_swap_chain()
	{
		if (chain)
		{
			unbind();
			chain->Release();
		}
		if (image) image->Release();
		if (factory) factory->Release();
		if (owns_window && window) DestroyWindow(window);
	}

	HRESULT bind(UINT w, UINT h)
	{
		HRESULT hr;
		if (!chain)
		{
			stage = "CreateSwapChain";
			DXGI_SWAP_CHAIN_DESC desc = {};
			desc.BufferDesc.Width = w;
			desc.BufferDesc.Height = h;
			desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			desc.BufferCount = 2;
			desc.OutputWindow = window;
			desc.Windowed = TRUE;
			// Flip chains do not report DXGI_STATUS_OCCLUDED.
			desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
			hr = factory->CreateSwapChain(device, &desc, &chain);
			if (SUCCEEDED(hr) && !owns_window)
			{
				// Alt+Enter and managed reparenting belong to the display window.
				stage = "MakeWindowAssociation";
				hr = factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
			}
		}
		else
		{
			stage = "ResizeBuffers";
			unbind();
			hr = chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
		}
		if (FAILED(hr)) return hr;
		stage = "GetBuffer";
		IDXGISurface* surface = nullptr;
		hr = chain->GetBuffer(0, IID_PPV_ARGS(&surface));
		if (FAILED(hr)) return hr;
		stage = "CreateBitmapFromDxgiSurface";
		const D2D1_BITMAP_PROPERTIES1 properties = {
			{ DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE }, 96.f, 96.f,
			D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, nullptr
		};
		ID2D1Bitmap1* target = nullptr;
		hr = context->CreateBitmapFromDxgiSurface(surface, &properties, &target);
		surface->Release();
		if (FAILED(hr)) return hr;
		context->SetTarget(target);
		target->Release(); // Only the context holds the back buffer between draws.
		width = w;
		height = h;
		return S_OK;
	}

	// Compare with the last upload. Several guest frames may have arrived
	// between paints, and the CPU frame buffer can be reused in place.
	std::vector<u32> uploaded, nearest, columns;
	D2D1_SIZE_U guest = {};
	u64 revision = 0;

	HRESULT upload_rows(D2D1_SIZE_U size, const u32* pixels, UINT pitch)
	{
		const auto changed = [&](UINT row)
		{
			const size_t i = (size_t)row * size.width;
			return !std::equal(pixels + i, pixels + i + size.width, uploaded.data() + i);
		};
		UINT runs = 0;
		for (UINT y = 0, end = size.height; y < end; )
		{
			if (!changed(y)) { ++y; continue; }
			const UINT first = y++;
			// Bound driver calls even for alternating dirty scanlines.
			if (++runs == 16)
			{
				while (end > y && !changed(end - 1)) --end;
				y = end;
			}
			else while (y < end && changed(y)) ++y;
			const D2D1_RECT_U rows = { 0, first, size.width, y };
			const size_t i = (size_t)first * size.width;
			const HRESULT hr = image->CopyFromMemory(&rows, pixels + i, pitch);
			if (FAILED(hr)) return hr;
			std::copy_n(pixels + i, (size_t)(y - first) * size.width, uploaded.data() + i);
		}
		return S_OK;
	}

	HRESULT upload(const win32_frame_snapshot& source, const win32_viewport& view, bool linear)
	{
		D2D1_SIZE_U size = { source.width, source.height };
		const bool expand = !linear && (view.width % size.width || view.height % size.height);
		if (expand) size = { (UINT)view.width, (UINT)view.height };
		if (image)
		{
			const auto old = image->GetPixelSize();
			if (old.width != size.width || old.height != size.height)
			{
				image->Release();
				image = nullptr;
			}
		}
		const bool full = !image || guest.width != source.width || guest.height != source.height;
		if (!full && source.revision == revision) return S_OK;
		const u32* pixels = source.pixels->data();
		// GPU point samplers disagree at fractional pixel boundaries. Match
		// COLORONCOLOR there, and keep integer magnification on the device.
		if (expand)
		{
			const UINT w = view.width, h = view.height;
			if (w > nearest.max_size() / h) return E_OUTOFMEMORY;
			try { nearest.resize((size_t)w * h); columns.resize(w); }
			catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
			for (UINT x = 0; x < w; ++x) columns[x] = (UINT)((2ULL * x + 1) * source.width / (2 * w));
			for (UINT y = 0; y < h; ++y)
			{
				const u32* row = pixels + (2ULL * y + 1) * source.height / (2 * h) * source.width;
				for (UINT x = 0; x < w; ++x) nearest[(size_t)y * w + x] = row[columns[x]];
			}
			pixels = nearest.data();
		}
		const UINT pitch = size.width * sizeof(u32);
		revision = source.revision;
		if (!full) return upload_rows(size, pixels, pitch);
		guest = { source.width, source.height };
		try { uploaded.assign(pixels, pixels + (size_t)size.width * size.height); }
		catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
		if (image) return image->CopyFromMemory(nullptr, pixels, pitch);
		const D2D1_BITMAP_PROPERTIES1 properties = {
			{ DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE }, 96.f, 96.f,
			D2D1_BITMAP_OPTIONS_NONE, nullptr
		};
		return context->CreateBitmap(size, pixels, pitch, &properties, &image);
	}

	HRESULT draw(const win32_frame_snapshot* source = nullptr, win32_fit fit = win32_fit::aspect,
		bool linear = false, bool simulate_removal = false)
	{
		stage = "GetClientRect";
		RECT rect;
		if (!GetClientRect(window, &rect)) return HRESULT_FROM_WIN32(GetLastError());
		if (IsIconic(window) || IsRectEmpty(&rect))
		{
			occluded = true;
			return DXGI_STATUS_OCCLUDED;
		}
		// An occluded window can still resize. Rebind before testing visibility.
		const UINT w = rect.right, h = rect.bottom;
		if (occluded || w != width || h != height || !source || source->blank()) guest = {};
		if (w != width || h != height)
		{
			const HRESULT hr = bind(w, h);
			if (FAILED(hr)) return hr;
		}
		if (occluded)
		{
			stage = simulate_removal ? "simulated device removal" : "Present test";
			const HRESULT hr = simulate_removal ? DXGI_ERROR_DEVICE_REMOVED :
				chain->Present(0, DXGI_PRESENT_TEST);
			if (hr != S_OK) return hr;
			occluded = false;
		}
		// Linear sampling can blend adjacent texels even at 1:1.
		if (fit == win32_fit::actual) linear = false;
		const auto view = source && !source->blank() ?
			win32_window_viewport(window, rect, source->width, source->height, fit) : win32_viewport{};
		if (view.width)
		{
			stage = "frame upload";
			const HRESULT hr = upload(*source, view, linear);
			if (FAILED(hr)) return hr;
		}
		const D2D1_COLOR_F color = { 0.08f, 0.24f, 0.38f, 1.f };
		const D2D1_COLOR_F black = { 0, 0, 0, 1 };
		context->BeginDraw();
		context->Clear(source ? &black : &color);
		if (view.width)
		{
			const D2D1_RECT_F dest = { (float)view.left, (float)view.top,
				(float)(view.left + view.width), (float)(view.top + view.height) };
			context->DrawBitmap(image, &dest, 1.f, linear ? D2D1_INTERPOLATION_MODE_LINEAR :
				D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, nullptr, nullptr);
		}
		stage = "EndDraw";
		HRESULT hr = context->EndDraw();
		if (FAILED(hr)) return hr;
		stage = "Present";
		hr = chain->Present(0, 0);
		occluded = hr == DXGI_STATUS_OCCLUDED;
		return hr;
	}

	HRESULT run(bool simulate_removal)
	{
		owns_window = true;
		stage = "probe window";
		window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
			L"ES40 swap-chain probe", WS_POPUP, 0, 0, 160, 100, nullptr, nullptr,
			GetModuleHandleW(nullptr), nullptr);
		if (!window) return HRESULT_FROM_WIN32(GetLastError());
		ShowWindow(window, SW_SHOWNOACTIVATE);
		HRESULT hr = draw();
		if (FAILED(hr)) return hr;
		if (!chain) return hr;
		const UINT initial_width = width, initial_height = height;
		stage = "probe resize";
		if (!SetWindowPos(window, nullptr, 0, 0, 240, 160, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE))
			return HRESULT_FROM_WIN32(GetLastError());
		hr = draw();
		if (FAILED(hr)) return hr;
		if (width == initial_width && height == initial_height)
		{
			stage = "probe resize";
			return E_FAIL;
		}
		ShowWindow(window, SW_SHOWMINNOACTIVE);
		stage = "probe minimize";
		if (!IsIconic(window)) return E_FAIL;
		hr = draw();
		if (FAILED(hr)) return hr;
		if (hr != DXGI_STATUS_OCCLUDED) return E_FAIL;
		ShowWindow(window, SW_SHOWNOACTIVATE);
		stage = "probe restore";
		if (IsIconic(window)) return E_FAIL;
		return draw(nullptr, win32_fit::aspect, false, simulate_removal);
	}
};

static void win32_probe_device(bool hardware, bool swap, bool fail, bool removed);
#endif

// The optional diagnostic is independent of the guest renderer.
static void win32_probe_renderer(const char* request)
{
	if (!request || !*request || !_stricmp(request, "none")) return;
	const bool swap_hardware = !_stricmp(request, "swap-hardware");
	const bool removed = !_stricmp(request, "swap-removed");
	const bool swap = swap_hardware || removed || !_stricmp(request, "swap-warp");
	const bool hardware = swap_hardware || !_stricmp(request, "hardware");
	const bool fail = !_stricmp(request, "fail");
	if (!hardware && !fail && !swap && _stricmp(request, "warp"))
	{
		printf("%%WIN32-W-PROBE: video.probe expects none, hardware, warp, fail, "
			"swap-hardware, swap-warp or swap-removed.\n");
		return;
	}
#ifdef ES40_WIN32_D3D_PROBE
	win32_probe_device(hardware, swap, fail, removed);
#else
	printf("%%WIN32-W-PROBE: D3D11 and Direct2D probe unavailable in this build.\n");
#endif
}

#ifdef ES40_WIN32_D3D_PROBE
struct win32_d3d
{
	struct device_guard
	{
		HMODULE d3d = nullptr, d2d = nullptr;
		ID3D11Device* device = nullptr;
		ID3D11DeviceContext* immediate = nullptr;
		IDXGIDevice* dxgi = nullptr;
		ID2D1Device* drawing = nullptr;
		ID2D1DeviceContext* context = nullptr;
		IDXGIAdapter* adapter = nullptr;
		IDXGIAdapter1* adapter1 = nullptr;
		~device_guard()
		{
			// Release every interface before unloading either implementation.
			if (adapter1) adapter1->Release();
			if (adapter) adapter->Release();
			if (context) context->Release();
			if (drawing) drawing->Release();
			if (dxgi) dxgi->Release();
			if (immediate) immediate->Release();
			if (device) device->Release();
			if (d2d) FreeLibrary(d2d);
			if (d3d) FreeLibrary(d3d);
		}
	} devices;

	// Destroy the chain before releasing its devices and unloading their DLLs.
	win32_swap_chain output{};
	D3D_FEATURE_LEVEL level = {};
	const char* adapter_type = "unknown";
	HRESULT create(bool hardware, bool swap, bool fail);
};

HRESULT win32_d3d::create(bool hardware, bool swap, bool fail)
{
	auto& probe = devices;
	const auto failed = [this](const char* stage, HRESULT hr)
	{
		output.stage = stage;
		return hr;
	};

	// Older Windows installations may lack the DLLs, exports or safe search flag.
	probe.d3d = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!probe.d3d) return failed("loading d3d11.dll", HRESULT_FROM_WIN32(GetLastError()));
	const auto create_d3d = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
		GetProcAddress(probe.d3d, "D3D11CreateDevice"));
	if (!create_d3d) return failed("finding D3D11CreateDevice", HRESULT_FROM_WIN32(GetLastError()));
	probe.d2d = LoadLibraryExW(L"d2d1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!probe.d2d) return failed("loading d2d1.dll", HRESULT_FROM_WIN32(GetLastError()));
	using create_device = HRESULT (WINAPI*)(IDXGIDevice*, const D2D1_CREATION_PROPERTIES*, ID2D1Device**);
	const auto create_d2d = reinterpret_cast<create_device>(
		GetProcAddress(probe.d2d, "D2D1CreateDevice"));
	if (!create_d2d) return failed("finding D2D1CreateDevice", HRESULT_FROM_WIN32(GetLastError()));

	HRESULT hr = create_d3d(nullptr, hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP,
		nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
		&probe.device, &level, &probe.immediate);
	if (FAILED(hr)) return failed("D3D11CreateDevice", hr);
	hr = probe.device->QueryInterface(IID_PPV_ARGS(&probe.dxgi));
	if (FAILED(hr)) return failed("IDXGIDevice", hr);
	hr = create_d2d(probe.dxgi, nullptr, &probe.drawing);
	if (FAILED(hr)) return failed("D2D1CreateDevice", hr);
	// Exercise the same cleanup path with both devices live.
	if (fail) return failed("forced failure after D2D1CreateDevice", E_FAIL);
	hr = probe.drawing->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &probe.context);
	if (FAILED(hr)) return failed("CreateDeviceContext", hr);

	probe.context->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
	// A hardware request can still return a software adapter.
	const char* adapter = hardware ? "unknown" : "software";
	DXGI_ADAPTER_DESC1 desc = {};
	if (hardware || swap) hr = probe.dxgi->GetAdapter(&probe.adapter);
	if (swap && FAILED(hr)) return failed("GetAdapter", hr);
	if (hardware && SUCCEEDED(hr) &&
		SUCCEEDED(probe.adapter->QueryInterface(IID_PPV_ARGS(&probe.adapter1))) &&
		SUCCEEDED(probe.adapter1->GetDesc1(&desc)))
		adapter = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? "software" : "hardware";
	adapter_type = adapter;
	if (!swap) return S_OK;
	output.device = probe.device;
	output.immediate = probe.immediate;
	output.context = probe.context;
	hr = probe.adapter->GetParent(IID_PPV_ARGS(&output.factory));
	return FAILED(hr) ? failed("DXGI factory", hr) : hr;
}

static void win32_probe_device(bool hardware, bool swap, bool fail, bool removed)
{
	const char* driver = hardware ? "hardware" : "WARP";
	const auto failed = [driver](const char* stage, HRESULT hr)
	{
		printf("%%WIN32-W-PROBE: %s request failed at %s (0x%08lX).\n",
			driver, stage, (unsigned long)hr);
	};
	win32_d3d renderer;
	HRESULT hr = renderer.create(hardware, swap, fail);
	auto& test = renderer.output;
	if (FAILED(hr)) return failed(test.stage, hr);
	const char* adapter = renderer.adapter_type;
	const auto level = renderer.level;
	if (swap)
	{
		hr = test.run(removed);
		if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
		{
			const HRESULT reason = test.device->GetDeviceRemovedReason();
			return failed(test.stage, FAILED(reason) ? reason : hr);
		}
		if (FAILED(hr)) return failed(test.stage, hr);
		if (hr == DXGI_STATUS_OCCLUDED)
		{
			printf("%%WIN32-W-PROBE: %s swap chain still occluded.\n", driver);
			return;
		}
		printf("%%WIN32-I-PROBE: %s request, %s adapter, swap chain resized and restored.\n",
			driver, adapter);
		return;
	}
	printf("%%WIN32-I-PROBE: %s request succeeded, %s adapter, D3D11 feature level %u.%u, "
		"Direct2D context created.\n", driver, adapter,
		(unsigned)level >> 12, ((unsigned)level >> 8) & 15);
}
#endif

static void register_win32_class(const wchar_t* name, WNDPROC proc)
{
	WNDCLASSW wc = {};
	wc.lpfnWndProc = proc;
	wc.hInstance = GetModuleHandle(nullptr);
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpszClassName = name;
	if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
		FAILURE(Win32, "Unable to register display window class");
}

void win32_application::initialize()
{
	if (GetCurrentThreadId() != owner_thread || shutting_down)
		FAILURE(Win32, "Invalid display application initialization");
	if (dispatcher) return;
	win32_probe_renderer(cfg->get_text_value("video.probe"));
	keyboard_use_mapping = cfg->get_bool_value("keyboard.use_mapping", false);
	if (keyboard_use_mapping)
	{
		// Publish only a complete map. No dispatcher or input can observe a
		// partial load, and a failed initialization can retry from scratch.
		auto loaded = std::make_unique<bx_keymap_c>(cfg);
		loaded->loadKeymap(win32_keymap_symbol);
		const bool published = bx_keymap == shared_keymap.get();
		shared_keymap.swap(loaded);
		if (published) bx_keymap = shared_keymap.get();
	}
	const char* speed = cfg->get_text_value("mouse.speed", "1.0");
	mouse_speed = std::atof(speed);
	if (!std::isfinite(mouse_speed) || mouse_speed <= 0.0 ||
		mouse_speed > 10.0)
	{
		printf("%%WIN32-W-MOUSESPEED: invalid mouse.speed \"%s\" "
			"(valid: 0.0 < speed <= 10.0); using 1.0.\n", speed);
		mouse_speed = 1.0;
	}
	mouse_invert_x = cfg->get_bool_value("mouse.invert_x", false);
	mouse_invert_y = cfg->get_bool_value("mouse.invert_y", false);
	mouse_absolute = cfg->get_bool_value("mouse.absolute", false);
	capture_on_click = cfg->get_bool_value("mouse.capture_on_click", true);
	configured_capture_on_click = capture_on_click;
	const u64 scale = cfg->get_num_value("video.scale_ratio", true, 0);
	if (scale > 10)
		printf("%%WIN32-W-SCALE: invalid video.scale_ratio %llu (valid: 0 - 10); "
			"using 1x.\n", (unsigned long long)scale);
	configured_scale = scale >= 1 && scale <= 10 ? (int)scale : 1;
	scale_change_enable = cfg->get_bool_value("video.scale_change_enable", false);
	const char* fit = cfg->get_text_value("video.fit", "aspect");
	video_fit = win32_fit::aspect;
	if (!_stricmp(fit, "actual")) video_fit = win32_fit::actual;
	else if (!_stricmp(fit, "fill")) video_fit = win32_fit::fill;
	else if (_stricmp(fit, "aspect"))
		printf("%%WIN32-W-FIT: invalid video.fit \"%s\" (valid: aspect, fill, actual); using aspect.\n", fit);
	configured_fit = video_fit;
	video_linear = cfg->get_bool_value("video.linear", true);
	video_renderer = cfg->get_text_value("video.renderer", "auto");
	hotkey_mouse_capture = parse_win32_hotkey(cfg, "hotkey.mouse_capture", "Ctrl+F10");
	const char* release_input = cfg->get_text_value("hotkey.release_input", "Ctrl+Alt");
	hotkey_release_input.display = trim_win32_hotkey(release_input ? release_input : "");
	if (!parse_win32_release_chord(hotkey_release_input.display, hotkey_release_input.modifiers))
		printf("%%WIN32-W-HOTKEY: hotkey.release_input has invalid binding \"%s\"; "
			"use two or more different modifiers. Action disabled.\n", hotkey_release_input.display.c_str());
	hotkey_release_input.enabled = hotkey_release_input.modifiers != 0;
	hotkey_media = parse_win32_hotkey(cfg, "hotkey.media", "Ctrl+F11");
	hotkey_ctrl_alt_delete = parse_win32_hotkey(cfg, "hotkey.ctrl_alt_delete", "Ctrl+Alt+End");
	hotkey_reset_window = parse_win32_hotkey(cfg, "hotkey.reset_window", "Ctrl+Alt+Home");
	hotkey_scale_up = parse_win32_hotkey(cfg, "hotkey.scale_up", "Ctrl+PageUp");
	hotkey_scale_down = parse_win32_hotkey(cfg, "hotkey.scale_down", "Ctrl+PageDown");
	win32_hotkey_binding* bindings[] = {
		&hotkey_mouse_capture, &hotkey_media, &hotkey_ctrl_alt_delete, &hotkey_reset_window,
		&hotkey_scale_up, &hotkey_scale_down
	};
	const bool active[] = {
		hotkey_mouse_capture.enabled, hotkey_media.enabled, hotkey_ctrl_alt_delete.enabled, hotkey_reset_window.enabled,
		hotkey_scale_up.enabled && scale_change_enable, hotkey_scale_down.enabled && scale_change_enable
	};
	constexpr size_t binding_count = sizeof(bindings) / sizeof(bindings[0]);
	bool duplicate[binding_count] = {};
	for (size_t i = 0; i < binding_count; ++i)
	{
		for (size_t j = i + 1; j < binding_count; ++j)
		{
			if (active[i] && active[j] &&
				bindings[i]->key == bindings[j]->key &&
				bindings[i]->modifiers == bindings[j]->modifiers)
			{
				printf("%%WIN32-W-HOTKEY: %s and %s both use \"%s\"; both actions disabled.\n",
					bindings[i]->config_name, bindings[j]->config_name, bindings[i]->display.c_str());
				duplicate[i] = duplicate[j] = true;
			}
		}
	}
	for (size_t i = 0; i < binding_count; ++i)
		if (duplicate[i]) bindings[i]->enabled = false;
	if (!managed_host && !capture_on_click && !hotkey_mouse_capture.enabled)
		printf("%%WIN32-W-INPUT: Both click capture and the capture hotkey are disabled.\n");
	register_win32_class(win32_window_class, win32_window_proc);
	register_win32_class(win32_dispatch_class, win32_dispatch_proc);
	dispatcher = CreateWindowExW(0, win32_dispatch_class, L"", 0, 0, 0,
		0, 0, HWND_MESSAGE, nullptr, GetModuleHandle(nullptr), this);
	if (!dispatcher)
		FAILURE(Win32, "Unable to create display dispatcher");
	system = theSystem;
	if (manager_panel && system)
	{
		using Kind = CDiskFaultControl::Kind;
		using Device = win32_manager_activity;
		has_storage = !disk_file_removable_media().empty();
		for (const auto& drive : disk_fault_controls())
		{
			has_storage = true;
			const auto index = drive->kind == Kind::floppy ? Device::floppy :
				(drive->kind == Kind::cdrom ? Device::cdrom : Device::disk);
			drive->observe_activity(activity[index]);
			InterlockedExchange64(&manager_panel->activity.until[index], 1);
		}
		if (system->observe_network_activity(activity[Device::network]))
			InterlockedExchange64(&manager_panel->activity.until[Device::network], 1);
	}
	keyboard = system ? system->keyboard_input() : nullptr;
	mouse = system ? system->mouse_input() : nullptr;
	if (mouse) mouse->set_mouse_capture(false);
	// Match SDL's default: guest video keeps the host display on even when
	// there is no host input. Restore the caller's thread state at shutdown.
	previous_execution_state = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
	if (!previous_execution_state)
		printf("%%WIN32-W-DISPLAYPOWER: Unable to prevent host display blanking.\n");
	running.store(true, std::memory_order_release);
	// Allow stop and media commands without a GPU.
	if (managed_host && !displays.empty())
	{
		auto& primary = *displays.front();
		primary.initialize_window();
		if (manager_panel)
		{
			manager_panel->output_count = (int)outputs.size();
			publish_controls();
			InterlockedExchangePointer(&manager_panel->command_window, primary.window);
		}
		PostMessage(managed_host, win32_manager_display_ready, (WPARAM)primary.window, GetCurrentProcessId());
	}
}

void win32_application::connect_manager()
{
	const char* host_value = getenv("ES40_MANAGER_HOST");
	if (host_value && *host_value)
	{
		char* end = nullptr;
		const unsigned long long host_number = _strtoui64(host_value, &end, 10);
		if (!end || *end || !host_number || host_number > UINTPTR_MAX)
			FAILURE(Win32, "Invalid machine manager host window");
		managed_host = reinterpret_cast<HWND>(static_cast<UINT_PTR>(host_number));
		const char* pid_value = getenv("ES40_MANAGER_PID");
		const unsigned long long pid_number = pid_value ? _strtoui64(pid_value, &end, 10) : 0;
		if (!pid_number || !end || *end || pid_number > MAXDWORD)
			FAILURE(Win32, "Invalid machine manager process");
		manager_pid = static_cast<DWORD>(pid_number);
		wchar_t host_class[64] = {};
		DWORD host_pid = 0;
		GetWindowThreadProcessId(managed_host, &host_pid);
		if (host_pid != manager_pid || manager_pid == GetCurrentProcessId() ||
			!GetClassNameW(managed_host, host_class, 64) || wcscmp(host_class, win32_manager_host_class))
			FAILURE(Win32, "Machine manager host is no longer available");
		manager_process = OpenProcess(SYNCHRONIZE, FALSE, manager_pid);
		if (!manager_process || WaitForSingleObject(manager_process, 0) != WAIT_TIMEOUT)
			FAILURE(Win32, "Machine manager process is no longer available");
		// A terminal launched by a serial action must not inherit manager handles.
		const auto inherited = [](const char* name) -> HANDLE
		{
			const char* value = getenv(name);
			if (!value) return nullptr;
			char* end = nullptr;
			const unsigned long long number = _strtoui64(value, &end, 10);
			if (!number || *end || number >= UINTPTR_MAX || *value < '0' || *value > '9')
				FAILURE_1(Win32, "Invalid machine manager handle: %s", name);
			HANDLE handle = reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(number));
			DWORD flags = 0;
			if (!GetHandleInformation(handle, &flags) || !(flags & HANDLE_FLAG_INHERIT) ||
				!SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0))
				FAILURE_1(Win32, "Unable to use machine manager handle: %s", name);
			return handle;
		};
		manager_stop = inherited("ES40_MANAGER_STOP");
		if (HANDLE file = inherited("ES40_MANAGER_PANEL"))
		{
			manager_panel = win32_manager_panel::map(file);
			CloseHandle(file);
			if (!manager_panel) FAILURE(Win32, "Unable to map the operator panel");
		}
	}
}

bool win32_application::manager_stopped() const
{
	DWORD pid = 0;
	GetWindowThreadProcessId(managed_host, &pid);
	return pid != manager_pid || WaitForSingleObject(manager_process, 0) != WAIT_TIMEOUT ||
		(manager_stop && WaitForSingleObject(manager_stop, 0) != WAIT_TIMEOUT);
}

void win32_application::serial_listening(const std::string& host, int port, bool raw)
{
	if (!manager_panel || port <= 0 || port > 65535) return;
	for (auto& endpoint : manager_panel->serial)
	{
		if (endpoint.port) continue;
		std::string address = host == "0.0.0.0" ? "127.0.0.1" : host == "::" ? "::1" : host;
		if (address.find(':') != std::string::npos) address = "[" + address + "]";
		swprintf_s(endpoint.hint, L"%ls %hs:%d", raw ? L"Raw TCP" : L"Telnet", address.c_str(), port);
		InterlockedExchange(&endpoint.port, port);
		break;
	}
}

void win32_application::startup_wait(int port)
{
	if (!managed_host) return;
	if (manager_stopped()) FAILURE(Graceful, "Startup cancelled");
	if (port != reported_port && PostMessage(managed_host, win32_manager_waiting, port, GetCurrentProcessId()))
		reported_port = port;
}

struct win32_startup_question
{
	win32_application& app;
	const std::string& question;
	const std::vector<std::string>& choices;
	ULONGLONG deadline = GetTickCount64() + 5 * 60 * 1000;

	static INT_PTR CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
	{
		auto* self = reinterpret_cast<win32_startup_question*>(GetWindowLongPtrW(window, DWLP_USER));
		if (message == WM_INITDIALOG)
		{
			self = reinterpret_cast<win32_startup_question*>(lparam);
			SetWindowLongPtrW(window, DWLP_USER, lparam);
			if (!self->initialize(window)) EndDialog(window, -1);
			return TRUE;
		}
		if (!self) return FALSE;
		if (message == WM_TIMER)
		{
			if (self->app.manager_stopped() || GetTickCount64() >= self->deadline)
				EndDialog(window, IDCANCEL);
			return TRUE;
		}
		if (message != WM_COMMAND) return FALSE;
		const int id = LOWORD(wparam);
		const auto index = SendDlgItemMessageW(window, 100, LB_GETCURSEL, 0, 0);
		const bool selected = (size_t)index < self->choices.size();
		if (id == IDCANCEL) EndDialog(window, IDCANCEL);
		else if (id == 100 && HIWORD(wparam) == LBN_SELCHANGE) EnableWindow(GetDlgItem(window, IDOK), selected);
		else if (selected && (id == IDOK || (id == 100 && HIWORD(wparam) == LBN_DBLCLK)))
			EndDialog(window, 100 + index);
		return TRUE;
	}

	bool initialize(HWND window)
	{
		wchar_t title[512] = {};
		if (GetWindowTextW(app.manager_host(), title, _countof(title))) SetWindowTextW(window, title);
		else SetWindowTextW(window, L"ES40");
		const auto add = [&](int id, const char* type, const char* text, DWORD style, RECT rect) {
			MapDialogRect(window, &rect);
			HWND control = CreateWindowExA(0, type, text, WS_CHILD | WS_VISIBLE | style,
				rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, window,
				(HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
			if (control) SendMessageW(control, WM_SETFONT, SendMessageW(window, WM_GETFONT, 0, 0), FALSE);
			return control;
		};
		if (!add(-1, "STATIC", question.c_str(), SS_NOPREFIX, {10, 8, 390, 38})) return false;
		HWND list = add(100, "LISTBOX", "", WS_BORDER | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL |
			LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, {10, 40, 390, 148});
		if (!list || !add(IDOK, "BUTTON", "OK", BS_DEFPUSHBUTTON | WS_TABSTOP | WS_DISABLED, {274, 156, 330, 172}) ||
			!add(IDCANCEL, "BUTTON", "Cancel", WS_TABSTOP, {334, 156, 390, 172})) return false;
		for (const auto& choice : choices)
			if (SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)choice.c_str()) < 0) return false;

		HDC dc = GetDC(list);
		if (!dc) return false;
		HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(list, WM_GETFONT, 0, 0));
		LONG width = 0;
		for (const auto& choice : choices)
		{
			SIZE size{};
			if (GetTextExtentPoint32A(dc, choice.c_str(), (int)choice.size(), &size))
				width = (std::max)(width, size.cx);
		}
		SelectObject(dc, old);
		ReleaseDC(list, dc);
		SendMessageW(list, LB_SETHORIZONTALEXTENT, width + 8, 0);
		return SetTimer(window, 1, 150, nullptr) != 0;
	}
};

int win32_application::startup_choice(const std::string& question, const std::vector<std::string>& choices)
{
	if (!managed_host || choices.empty()) return -1;
	startup_wait(win32_manager_choice);
	win32_startup_question prompt{ *this, question, choices };
	const struct alignas(DWORD) {
		DLGTEMPLATE dialog;
		WORD menu, window_class, title, points;
		wchar_t font[LF_FACESIZE];
	} page = { { WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT,
		0, 0, 0, 0, 400, 180 }, 0, 0, 0, 9, L"Segoe UI" };
	// Leave the manager enabled so Stop can interrupt startup.
	const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &page.dialog, nullptr,
		win32_startup_question::procedure, (LPARAM)&prompt);
	startup_wait(-1);
	if (result == -1) FAILURE(Win32, "Unable to show the startup question");
	if (result == IDCANCEL) FAILURE(Graceful, "Startup cancelled");
	return (int)result - 100;
}

void win32_application::invoke(std::function<void()> fn)
{
	if (GetCurrentThreadId() == owner_thread) { fn(); return; }
	if (!running.load(std::memory_order_acquire) || !dispatcher)
		FAILURE(Win32, "Display application thread is not running");
	win32_call call = { std::move(fn), nullptr };
	if (SendMessage(dispatcher, win32_invoke_message, 0, (LPARAM)&call) != 1)
		FAILURE(Win32, "Unable to reach the display application thread");
	if (call.error) std::rethrow_exception(call.error);
}

static LRESULT CALLBACK win32_dispatch_proc(HWND hwnd, UINT msg,
	WPARAM wparam, LPARAM lparam)
{
	if (msg == WM_NCCREATE)
		SetWindowLongPtr(hwnd, GWLP_USERDATA,
			(LONG_PTR)reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
	if (msg == win32_invoke_message)
	{
		auto& call = *reinterpret_cast<win32_call*>(lparam);
		try { call.fn(); } catch (...) { call.error = std::current_exception(); }
		return 1;
	}
	if (msg == win32_wake_message)
	{
		auto* app = reinterpret_cast<win32_application*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		if (app)
		{
			try { app->dispatch_captured_keys(); app->media.close(); }
			catch (...) { app->record_callback_error(); }
		}
		return 0;
	}
	if (msg == win32_keyboard_message)
	{
		auto* app = reinterpret_cast<win32_application*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		if (app)
		{
			try { app->dispatch_captured_keys(); }
			catch (...) { app->record_callback_error(); }
		}
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK win32_keyboard_proc(int code, WPARAM msg, LPARAM data)
{
	if (code == HC_ACTION && win32_keyboard_application &&
		win32_keyboard_application->capture_keyboard_event(msg, *reinterpret_cast<KBDLLHOOKSTRUCT*>(data)))
		return 1;
	return CallNextHookEx(nullptr, code, msg, data);
}

void win32_application::set_keyboard_capture(bool enabled)
{
	if (enabled)
	{
		if (keyboard_hook || keyboard_capture_starting || !keyboard || input_paused || shutting_down || callback_error || media.active() ||
			!running.load(std::memory_order_acquire)) return;
		struct starting_guard
		{
			bool& starting;
			starting_guard(bool& value) : starting(value) { starting = true; }
			~starting_guard() { starting = false; }
		} guard(keyboard_capture_starting);
		// Finish keys already queued before installing the hook.
		const unsigned transition = mouse_capture_transition;
		MSG pending;
		while (PeekMessage(&pending, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE | PM_QS_INPUT))
		{
			if (pending.message == WM_QUIT) { request_shutdown(); return; }
			TranslateMessage(&pending); DispatchMessage(&pending);
			if (transition != mouse_capture_transition || keyboard_hook || input_paused || shutting_down || media.active()) return;
		}
		if (transition != mouse_capture_transition || keyboard_hook || !keyboard || input_paused ||
			shutting_down || media.active() || !running.load(std::memory_order_acquire) ||
			!capture_owner || !win32_display_active(capture_owner->window)) return;
		BYTE state[256];
		HMODULE module = nullptr;
		if (!GetKeyboardState(state) ||
			!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCSTR>(win32_keyboard_proc), &module))
		{
			printf("%%WIN32-W-KEYBOARD: Unable to prepare keyboard capture.\n");
			return;
		}
		std::fill_n(hook_scan_down, 512, false);
		for (unsigned key = 0; key < 256; ++key)
		{
			captured_key_down[key] = pre_hook_key_down[key] = (state[key] & 0x80) != 0;
			if (key == VK_LCONTROL && native_altgr_control)
				captured_key_down[key] = native_left_control_down;
			// Shared VKs cannot identify which physical key was already held.
			if (!captured_key_down[key] || key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU ||
				key == VK_RETURN || key == VK_CLEAR || (key >= VK_PRIOR && key <= VK_DOWN) ||
				key == VK_INSERT || key == VK_DELETE) continue;
			const unsigned scan = win32_key_scan(key, 0, false);
			if (scan) hook_scan_down[scan] = true;
		}
		for (unsigned scan = 0; scan < 512; ++scan)
			if (host_virtual_key_by_scan[scan] && pre_hook_key_down[host_virtual_key_by_scan[scan]]) hook_scan_down[scan] = true;
		keyboard_hook_failed = false;
		keyboard_hook = SetWindowsHookExA(WH_KEYBOARD_LL, win32_keyboard_proc, module, 0);
		if (keyboard_hook) win32_keyboard_application = this;
		else printf("%%WIN32-W-KEYBOARD: Unable to capture system shortcuts (error %lu).\n", GetLastError());
		// Close the gap between the first drain and installation.
		while (keyboard_hook && PeekMessage(&pending, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE | PM_QS_INPUT))
		{
			if (pending.message == WM_QUIT) { request_shutdown(); set_keyboard_capture(false); return; }
			TranslateMessage(&pending); DispatchMessage(&pending);
			if (transition != mouse_capture_transition || input_paused || shutting_down || media.active()) break;
		}
		if (transition != mouse_capture_transition || !keyboard || input_paused || shutting_down || media.active() ||
			!running.load(std::memory_order_acquire) || !capture_owner ||
			!win32_display_active(capture_owner->window))
			set_keyboard_capture(false);
		return;
	}
	if (win32_keyboard_application == this) win32_keyboard_application = nullptr;
	if (!keyboard_hook) return;
	UnhookWindowsHookEx(keyboard_hook);
	keyboard_hook = nullptr;
	// Retired input must not reach the guest.
	for (unsigned i = 0; i < captured_key_count; ++i)
	{
		const auto& event = captured_keys[(captured_key_first + i) % keyboard_queue_capacity];
		observe_key(event.scan, event.key, event.released, event.repeat, false);
	}
	captured_key_first = captured_key_count = 0;
	// Windows did not see intercepted presses.
	if (keyboard)
		for (unsigned scan = 0; scan < 512; ++scan)
			if (guest_keys[scan] && win32_grabbed_key(guest_virtual_key_by_scan[scan]))
				pending_keyboard_releases[scan] = true;
	release_grabbed_keys();
}

void win32_application::release_grabbed_keys()
{
	if (!keyboard || input_paused) return;
	for (unsigned scan = 0; scan < 512; ++scan)
		if (pending_keyboard_releases[scan])
		{
			send_key(scan, true);
			host_virtual_key_by_scan[scan] = 0;
			reconciled_key_releases[scan] = true;
			pending_keyboard_releases[scan] = false;
		}
}

bool win32_application::capture_keyboard_event(WPARAM msg, const KBDLLHOOKSTRUCT& event) noexcept
{
	if (!keyboard_hook || keyboard_hook_failed || input_paused || !keyboard || shutting_down || callback_error || media.active() ||
		!running.load(std::memory_order_acquire)) return false;
	HWND focus = GetFocus();
	if (!capture_owner || !window_owner(focus) || !win32_display_active(focus))
	{
		PostMessage(dispatcher, win32_keyboard_message, 0, 0);
		return false;
	}
	if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN && msg != WM_KEYUP && msg != WM_SYSKEYUP) return false;
	const bool released = msg == WM_KEYUP || msg == WM_SYSKEYUP;
	// Windows adds a synthetic left Control to AltGr; SDL excludes it too.
	if ((event.scanCode & ~0x80u) == 0x21d)
	{
		// Balance a synthetic press Windows saw before capture began.
		if (released && native_altgr_control)
		{
			native_altgr_release_pending = true;
			native_altgr_release_time = event.time;
			return false;
		}
		return true;
	}
	const unsigned scan = win32_key_scan(event.vkCode, event.scanCode,
		(event.flags & LLKHF_EXTENDED) != 0);
	const unsigned key = win32_key_state_key(event.vkCode, scan);
	if (!key) return false;
	const bool pass_native = !win32_grabbed_key(key) ||
		(released && (keyboard_capture_starting || pre_hook_key_down[key] || !hook_scan_down[scan]));
	unsigned native_slot = next_native_key;
	if (pass_native)
		for (unsigned count = 0; count < keyboard_queue_capacity && native_keys[native_slot].pending; ++count)
			native_slot = (native_slot + 1) % keyboard_queue_capacity;
	if (captured_key_count == keyboard_queue_capacity || (pass_native && native_keys[native_slot].pending))
	{
		keyboard_hook_failed = true;
		PostMessage(dispatcher, win32_keyboard_message, 0, 0);
		return false;
	}
	const unsigned slot = (captured_key_first + captured_key_count) % keyboard_queue_capacity;
	captured_keys[slot] = { focus, key, scan, released, !released && hook_scan_down[scan] };
	++captured_key_count;
	if (!PostMessage(dispatcher, win32_keyboard_message, 0, 0))
	{
		--captured_key_count;
		keyboard_hook_failed = true;
		return false;
	}
	if (pass_native)
	{
		native_keys[native_slot] = { event.time, key, released, true };
		next_native_key = (native_slot + 1) % keyboard_queue_capacity;
	}
	hook_scan_down[scan] = !released;
	if (released) pre_hook_key_down[key] = false;
	return !pass_native;
}

bool win32_application::filter_native_altgr(UINT msg, WPARAM key, LPARAM flags)
{
	const bool released = msg == WM_KEYUP || msg == WM_SYSKEYUP;
	const DWORD time = (DWORD)GetMessageTime();
	if (native_altgr_release_pending && (LONG)(time - native_altgr_release_time) > 0)
		native_altgr_release_pending = false;
	const unsigned scan = HIWORD(flags) & 0x1ff;
	if ((key == VK_MENU || key == VK_RMENU) && scan == 0x138)
	{
		native_altgr_press_pending = false;
		if (released && native_altgr_control)
		{
			// The synthetic Control release can follow the RightAlt release.
			native_altgr_release_pending = true;
			native_altgr_release_time = time;
		}
	}
	if ((key != VK_CONTROL && key != VK_LCONTROL) || (scan & 0x100)) return false;
	if (released && !native_altgr_control && !native_altgr_release_pending) return false;
	bool synthetic = released && native_altgr_release_pending && native_altgr_release_time == time;
	MSG next;
	if (!synthetic && PeekMessage(&next, nullptr, 0, 0, PM_NOREMOVE))
	{
		// Like SDL, recognize AltGr's fake Control by its adjacent RightAlt.
		const bool matching_message = released ? next.message == WM_KEYUP || next.message == WM_SYSKEYUP :
			next.message == WM_KEYDOWN || next.message == WM_SYSKEYDOWN;
		synthetic = matching_message && next.time == time &&
			(next.wParam == VK_MENU || next.wParam == VK_RMENU) &&
			(HIWORD(win32_key_flags(next.wParam, next.lParam)) & 0x1ff) == 0x138;
	}
	if (!synthetic) return false;
	if (!released && !native_altgr_control && (flags & (LPARAM(1) << 30)))
		native_left_control_down = true; // Genuine Control was already held before this fake press.
	// A paired fake release must not release a separately held genuine Control.
	native_altgr_control = !released;
	native_altgr_press_pending = !released;
	if (released) native_altgr_release_pending = false;
	return true;
}

bool win32_application::consume_native_key(unsigned key, unsigned scan, bool released, DWORD time)
{
	key = win32_key_state_key(key, scan);
	for (auto& event : native_keys)
	{
		// Some host keys (ex Print Screen) omit a native message.
		if (event.pending && (LONG)(time - event.time) > 0) event.pending = false;
		if (event.pending && event.key == key && event.released == released && event.time == time)
		{
			event.pending = false;
			return true;
		}
	}
	// Input already queued when capture began has no hook duplicate. 
	if (keyboard_hook && key)
	{
		captured_key_down[key] = !released;
		if (keyboard_capture_starting)
		{
			bool newer_event = false;
			bool queued_release = false;
			for (unsigned i = 0; i < captured_key_count; ++i)
			{
				auto& queued = captured_keys[(captured_key_first + i) % keyboard_queue_capacity];
				if (queued.scan != scan) continue;
				if (!newer_event) queued.repeat = !queued.released && !released;
				newer_event = true;
				queued_release = queued_release || queued.released;
			}
			pre_hook_key_down[key] = !released && !queued_release;
			if (!newer_event)
			{
				hook_scan_down[scan] = !released;
			}
		}
	}
	return false;
}

SHORT win32_application::keyboard_key_state(unsigned key) const
{
	if (!keyboard_hook || key >= 256)
	{
		if (native_altgr_control && (key == VK_LCONTROL || key == VK_CONTROL))
			return native_left_control_down || (key == VK_CONTROL && (GetKeyState(VK_RCONTROL) & 0x8000))
				? (SHORT)0x8000 : 0;
		return GetKeyState(key);
	}
	bool down = captured_key_down[key];
	if (key == VK_CONTROL) down = captured_key_down[VK_LCONTROL] || captured_key_down[VK_RCONTROL];
	if (key == VK_MENU) down = captured_key_down[VK_LMENU] || captured_key_down[VK_RMENU];
	if (key == VK_SHIFT) down = captured_key_down[VK_LSHIFT] || captured_key_down[VK_RSHIFT];
	return down ? (SHORT)0x8000 : 0;
}

unsigned win32_application::keyboard_modifiers() const
{
	return ((keyboard_key_state(VK_CONTROL) & 0x8000) ? WIN32_HOTKEY_CTRL : 0) |
		((keyboard_key_state(VK_MENU) & 0x8000) ? WIN32_HOTKEY_ALT : 0) |
		((keyboard_key_state(VK_SHIFT) & 0x8000) ? WIN32_HOTKEY_SHIFT : 0) |
		(((keyboard_key_state(VK_LWIN) | keyboard_key_state(VK_RWIN)) & 0x8000) ? WIN32_HOTKEY_GUI : 0);
}

void win32_application::dispatch_captured_keys()
{
	if (dispatching_captured_key || keyboard_capture_starting) return;
	if (!running.load(std::memory_order_acquire)) { set_keyboard_capture(false); return; }
	if (keyboard_hook_failed)
	{
		cancel_release_chord();
		set_keyboard_capture(false);
		keyboard_hook_failed = false;
		printf("%%WIN32-W-KEYBOARD: Keyboard capture queue failed; system shortcuts released.\n");
		return;
	}
	if (keyboard_hook && (!window_owner(GetFocus()) || !win32_display_active(GetFocus())))
		{ release_input_session(); return; }
	while (keyboard_hook && captured_key_count)
	{
		const auto event = captured_keys[captured_key_first];
		captured_key_first = (captured_key_first + 1) % keyboard_queue_capacity;
		--captured_key_count;
		auto* target = window_owner(event.window);
		if (!target) continue;
		captured_key_down[event.key] = !event.released;
		LPARAM flags = 1 | (LPARAM(event.scan) << 16);
		if (keyboard_modifiers() & WIN32_HOTKEY_ALT) flags |= LPARAM(1) << 29;
		if (event.repeat || event.released) flags |= LPARAM(1) << 30;
		if (event.released) flags |= LPARAM(1) << 31;
		dispatching_captured_key = true;
		try { target->window_event(event.window, event.released ? WM_KEYUP : WM_KEYDOWN, event.key, flags); }
		catch (...) { dispatching_captured_key = false; set_keyboard_capture(false); throw; }
		dispatching_captured_key = false;
		// SDL lets Alt+Tab escape a captured fullscreen window by minimizing it.
		if (!event.released && event.key == VK_TAB && target->fullscreen &&
			(keyboard_modifiers() & WIN32_HOTKEY_ALT))
		{
			ShowWindow(event.window, SW_MINIMIZE);
			release_input_session();
		}
	}
}

static win32_manager_panel::reading win32_diagnostics(CSystem& system)
{
	using kind = win32_manager_panel::kind;
	if (auto* board = dynamic_cast<Jensen*>(&system))
		return {kind::jensen, static_cast<u8>(board->read_sysctl() & 0x0f), {}};

	// A device may be waiting on this thread. Keep the last reading if the bus is busy.
	std::unique_lock<std::recursive_mutex> lock(system.get_device_bus_mutex(), std::try_to_lock);
	if (!lock) return {};
	if (auto* board = dynamic_cast<Pelican*>(&system))
		return {kind::pelican, board->diagnostic_leds(), {}};
	u8 code;
	if (auto* board = dynamic_cast<Sandpiper*>(&system); board && board->read_diagnostics(code))
		return {kind::sandpiper, code, {}};
	if (auto* board = dynamic_cast<Flamingo*>(&system); board && board->read_diagnostics(code))
		return {kind::flamingo, code, {}};
	if (auto* board = dynamic_cast<Ruby*>(&system))
	{
		win32_manager_panel::reading value{};
		value.ruby_present = board->read_module_leds(value.ruby_leds);
		if (value.ruby_present) value.type = kind::ruby;
		return value;
	}
	return {};
}

void win32_application::pump()
{
	using kind = win32_manager_panel::kind;
	win32_manager_panel::reading previous{};
	ULONGLONG next_sample = 0, next_thumbnail = 0;
	u64 panel_cursor = 0;
	std::vector<CDPR::OcpChange> changes;
	while (running.load(std::memory_order_acquire))
	{
		if (managed_host && manager_stopped()) request_shutdown();
		MSG msg;
		while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT) request_shutdown();
			else { TranslateMessage(&msg); DispatchMessage(&msg); }
		}
		try
		{
			dispatch_captured_keys();
			// detach_input() clears system on this thread before the DPR is destroyed.
			if (manager_panel && system && theDPR && theDPR->ocp_sequence() != panel_cursor)
			{
				u64 latest = panel_cursor;
				const auto text = theDPR->read_ocp(latest, changes);
				if (manager_panel->publish({kind::es40, 0, text})) panel_cursor = latest;
			}
			if (manager_panel && system && GetTickCount64() >= next_sample)
			{
				const auto now = GetTickCount64();
				next_sample = now + 50;
				if (system->get_run_state() == CSystem::RunState::Running)
					InterlockedCompareExchange(&manager_panel->suspend.status,
						suspend_config ? win32_suspend::ready : win32_suspend::unsupported, win32_suspend::checking);
				// The per-launch panel also serves machines without a display.
				request_suspend();
				publish_controls();
				update_halt(now);
				if (now >= next_thumbnail && !outputs.empty())
				{
					next_thumbnail = now + 250;
					displays.front()->publish_thumbnail(manager_panel->thumbnail);
				}
				for (int i = 0; i < win32_manager_activity::count; ++i)
					if (activity[i].exchange(false, std::memory_order_relaxed))
						InterlockedExchange64(&manager_panel->activity.until[i], now + 500);
				if (!theDPR)
				{
					const auto reading = win32_diagnostics(*system);
					if (reading.type != kind::none && !(reading == previous) && manager_panel->publish(reading))
						previous = reading;
				}
			}
		}
		catch (...) { record_callback_error(); }
		MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
	}
	set_keyboard_capture(false);
}

void win32_application::stop()
{
	running.store(false, std::memory_order_release);
	if (dispatcher) PostMessage(dispatcher, win32_wake_message, 0, 0);
}

bx_win32_gui_c* win32_application::window_owner(HWND window) const
{
	const auto entry = windows.find(window);
	return entry == windows.end() ? nullptr : entry->second;
}

void win32_application::request_suspend()
{
#if !defined(IDB)
	if (!manager_panel || InterlockedCompareExchange(&manager_panel->suspend.status,
		win32_suspend::saving, win32_suspend::requested) != win32_suspend::requested) return;
	try
	{
		if (media.active())
			suspend_result("Close the media selector before suspending.");
		else if (!system || !suspend_config || input_paused || shutting_down ||
			!system->RequestSuspend(suspend_config))
			suspend_result("Machine busy. Retry when the guest is running.");
	}
	catch (const std::exception& error) { suspend_result(error.what()); }
#endif
}

static win32_halt::state win32_ruby_halt(Ruby& board, win32_halt::state state)
{
	// Only the guest or a reset clears Ruby's Ctrl/P latch.
	if (state == win32_halt::requested && board.request_halt()) return win32_halt::asserted;
	switch (board.halt_state())
	{
	case Ruby::HaltState::Masked: return win32_halt::masked;
	case Ruby::HaltState::Asserted: return win32_halt::asserted;
	case Ruby::HaltState::Ready: return state == win32_halt::busy ? state : win32_halt::ready;
	default: return win32_halt::unsupported;
	}
}

void win32_application::update_halt(ULONGLONG now)
{
	auto* board = dynamic_cast<Tsunami*>(system);
	auto* ruby = dynamic_cast<Ruby*>(system);
	if ((!board && !ruby) || !system->get_cpu_num()) return;
	auto& halt = manager_panel->halt;
	const auto state = halt.read();
	if (board && state == win32_halt::unsupported && board->get_run_state() == CSystem::RunState::Running)
		InterlockedExchange(&halt.status, win32_halt::ready);
	if (board && state != win32_halt::requested && state != win32_halt::pending) return;

	// A device holding the bus can be waiting for the UI thread.
	std::unique_lock<std::recursive_mutex> lock(system->get_device_bus_mutex(), std::try_to_lock);
	const bool running = system->get_run_state() == CSystem::RunState::Running;
	const bool available = lock && running && !input_paused && !shutting_down && !media.active() &&
		!system->IsShutdownRequested() && !system->IsSystemResetRequested() && !system->IsResetInProgress();
	if (ruby)
	{
		if (!lock && state != win32_halt::requested) return;
		const auto next = !lock ? win32_halt::busy :
			available ? win32_ruby_halt(*ruby, state) : win32_halt::unsupported;
		// A sample must not overwrite a concurrent manager request.
		if (next != state) InterlockedCompareExchange(&halt.status, next, state);
		return;
	}
	if (state == win32_halt::requested)
	{
		const bool pressed = available && board->press_halt();
		halt_deadline = now + 1000;
		InterlockedExchange(&halt.status, pressed ? win32_halt::pending : win32_halt::busy);
	}
	else if (!running) InterlockedExchange(&halt.status, win32_halt::busy);
	else if (lock)
	{
		if (!board->halt_pending()) InterlockedExchange(&halt.status, win32_halt::ready);
		else if (now >= halt_deadline)
		{
			board->release_halt();
			InterlockedExchange(&halt.status, win32_halt::expired);
		}
	}
}

void win32_application::request_shutdown()
{
	if (system && !system->IsShutdownRequested()) system->RequestShutdown();
}

void win32_application::request_reset()
{
	if (guest_controls() & win32_manager_panel::reset_ready) system->RequestSystemReset();
}

LONG win32_application::guest_controls() const
{
	if (!system || input_paused || shutting_down || !media.can_toggle() ||
		system->get_run_state() != CSystem::RunState::Running ||
		system->IsShutdownRequested() || system->IsSystemResetRequested() || system->IsResetInProgress())
		return 0;
	if (manager_panel)
	{
		const auto state = manager_panel->suspend.read();
		if (state == win32_suspend::requested || state == win32_suspend::saving || state == win32_suspend::published)
			return 0;
	}

	using Panel = win32_manager_panel;
	// Media also provides disk fault controls and reset.
	LONG controls = system->get_cpu_num() ? Panel::reset_ready : 0;
	if (!manager_panel || has_storage || controls) controls |= Panel::media_ready;
	if (media.active()) return controls & Panel::media_ready;
	if (keyboard) controls |= Panel::keyboard_ready;
	if (outputs.empty() || !displays.front()->window || displays.front()->retired) return controls;
	controls |= Panel::video_ready;
	if (video_fit == win32_fit::fill) controls |= Panel::view_fill;
	if (video_fit == win32_fit::actual) controls |= Panel::view_actual;
	if (capture_on_click) controls |= Panel::capture_on_click;
	if (video_fit != configured_fit || capture_on_click != configured_capture_on_click)
		controls |= Panel::view_changed;
	if (keyboard || mouse) controls |= Panel::capture_ready;
	if (manager_panel && manager_panel->screen_key[0]) controls |= Panel::screen_ready;
	if (outputs.size() > 1)
		for (const auto& display : displays)
			if (!display->primary && display->window && !display->retired) controls |= Panel::displays_ready;
	return controls;
}

void win32_application::publish_controls(win32_manager_action view)
{
	if (!manager_panel || displays.empty()) return;
	const auto& primary = *displays.front();
	LONG controls = guest_controls();
	if ((controls & win32_manager_panel::video_ready) && apply_view(controls, view))
		controls = guest_controls();
	if (capture_owner) controls |= win32_manager_panel::captured;
	if (window_owner(GetFocus())) controls |= win32_manager_panel::focused;
	if (primary.fullscreen) controls |= win32_manager_panel::fullscreen;
	if (primary.detached) controls |= win32_manager_panel::detached;
	const LONG size = outputs.empty() ? 0 : MAKELONG(primary.width, primary.height);
	InterlockedExchange(&manager_panel->dimensions, size);
	InterlockedExchange(&manager_panel->controls, controls);

	// The first size must follow the display-ready message.
	if (size == reported_size || !manager_panel->command_window) return;
	if (primary.embedded())
	{
		if (!(controls & win32_manager_panel::video_ready)) return;
		PostMessage(managed_host, win32_manager_auto_size, (WPARAM)primary.window, primary.window_scale());
	}
	reported_size = size;
}

void win32_application::toggle_media(HWND parent)
{
	const LONG controls = guest_controls();
	if (!(controls & win32_manager_panel::media_ready)) return;
	release_media_input();
	std::function<void()> reset;
	if (controls & win32_manager_panel::reset_ready)
		reset = [this] { request_reset(); };
	media.toggle(parent, std::move(reset));
	publish_controls();
}

void win32_application::record_callback_error() noexcept
{
	if (!callback_error)
	{
		callback_error = std::current_exception();
		request_shutdown();
	}
}

void win32_application::poll_input(unsigned current_key_scan)
{
	if (callback_error) std::rethrow_exception(callback_error);
	if (!dispatching_captured_key && current_key_scan == 512) dispatch_captured_keys();
	if (input_paused) return;
	if (!keyboard_hook && !native_altgr_release_pending)
	{
		if (!(GetKeyState(VK_LCONTROL) & 0x8000))
			native_altgr_control = native_left_control_down = native_altgr_press_pending = false;
		// AltGr may end outside our windows before a genuine Control is pressed.
		// Wait for the paired RightAlt down before using its state to retire the mask.
		else if (!native_altgr_press_pending && !(GetKeyState(VK_RMENU) & 0x8000))
			native_altgr_control = false;
	}
	release_grabbed_keys();
	media.reconcile_input();
	sync_input();
	if (media.active()) { release_input_session(); return; }
	auto* focus = window_owner(GetFocus());
	if (!focus || !win32_display_active(focus->window)) release_input_session();
	else if (capture_owner && capture_owner != focus) set_mouse_capture(focus);
	else if (capture_owner && !mouse_absolute && GetCapture() != capture_owner->window)
		set_mouse_capture(nullptr);
	reconcile_keyboard_releases(current_key_scan);
	reconcile_mouse_releases();
}

void win32_application::reconcile_keyboard_releases(unsigned current_key_scan)
{
	if (!keyboard || input_paused) return;
	for (unsigned scan = 0; scan < 512; ++scan)
	{
		const unsigned key = guest_virtual_key_by_scan[scan];
		// GetKeyState follows the message queue. Let the current key event finish normally
		// and then only repair releases missing from the guest stream.
		if (scan == current_key_scan || !guest_keys[scan] || !key ||
			guest_key_state_ambiguous[scan] || (keyboard_key_state(key) & 0x8000)) continue;
		cancel_release_chord();
		send_key(scan, true);
		host_virtual_key_by_scan[scan] = 0;
		reconciled_key_releases[scan] = true;
	}
}

void win32_application::reconcile_mouse_releases()
{
	if (!capture_owner || input_paused) return;
	// Repair only releases; never manufacture a guest press.
	const unsigned host_buttons = win32_host_mouse_buttons();
	capture_owner->ignored_mouse_buttons &= win32_mouse_button_flags(host_buttons);
	const unsigned held = mouse_buttons & host_buttons;
	if (held == mouse_buttons) return;
	send_mouse(0, 0, 0, held);
	mouse_buttons = held;
}

void win32_application::pause_input()
{
	cancel_release_chord();
	input_paused = true;
	if (auto* display = window_owner(GetFocus())) display->strip.hide();
	set_keyboard_capture(false);
	media.close();
	for (const auto& display : displays) display->reset_absolute_mouse_position();
}

void win32_application::release_media_input()
{
	if (auto* display = window_owner(GetFocus())) display->strip.hide();
	// The file dialog runs its own message loop before the next panel update.
	publish_controls();
	release_input_session();
	std::fill_n(swallowed_hotkey_keys, 512, true);
}

bool win32_application::media_key_event(UINT msg, WPARAM wparam, LPARAM lparam, bool synthetic_key)
{
	lparam = win32_key_flags(wparam, lparam);
	const bool released = msg == WM_KEYUP || msg == WM_SYSKEYUP;
	if (!synthetic_key && filter_native_altgr(msg, wparam, lparam)) return true;
	const unsigned scan = HIWORD(lparam) & 0x1ff;
	// A captured Print Screen or Pause/Break can open the popup before its native copy arrives.
	if (!synthetic_key && (wparam == VK_SNAPSHOT || scan == win32_pause_scan) &&
		consume_native_key((unsigned)wparam, scan, released, (DWORD)GetMessageTime())) return true;
	if (!synthetic_key && wparam == VK_SNAPSHOT && released && needs_print_screen_press())
	{
		media_key_event(msg == WM_SYSKEYUP ? WM_SYSKEYDOWN : WM_KEYDOWN,
			wparam, lparam & ~(LPARAM(3) << 30), true);
		return media_key_event(msg, wparam, lparam, true);
	}
	if (wparam == VK_SNAPSHOT || wparam == VK_CONTROL || wparam == VK_LCONTROL)
		observe_key(HIWORD(lparam) & 0x1ff, (unsigned)wparam, released, (lparam & (1L << 30)) != 0, false);
	if (input_paused || shutting_down) return true;
	if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
	{
		consume_hotkey_key(scan, true, false);
		return true;
	}
	const unsigned key = win32_host_hotkey_key(wparam, scan);
	const unsigned modifiers = keyboard_modifiers();
	if (hotkey_media.matches(key, modifiers))
	{
		if (!(lparam & (1L << 30)))
		{
			toggle_media(media.parent());
		}
		return true;
	}
	suppress_hotkey_keys(scan, 0, false);
	return false;
}

void win32_application::sync_input()
{
	if (input_paused || (!keyboard && !mouse) || !input_reset_pending) return;
	input_reset_pending = false;
	release_guest_keys();
	if (mouse && guest_mouse_captured) mouse->mouse_motion(0, 0, 0, 0);
	guest_mouse_captured = capture_owner != nullptr;
	if (mouse) mouse->set_mouse_capture(guest_mouse_captured);
	mouse_buttons = 0;
}

static u32 translate_win32_key(unsigned scan)
{
	if (scan >= 512) return BX_KEY_UNHANDLED;
	const u32 key = win32_to_bx_key[(scan >> 8) & 1][scan & 0xff];
	// Zero denotes an unmapped scan code except for the left Control key.
	return key || scan == 0x1d ? key : BX_KEY_UNHANDLED;
}

void win32_application::observe_key(unsigned scan, unsigned virtual_key, bool released, bool repeat, bool release_previous_press)
{
	if (scan >= 512) return;
	if (scan == 0x1d && (virtual_key == VK_CONTROL || virtual_key == VK_LCONTROL))
		native_left_control_down = !released;
	if (virtual_key == VK_SNAPSHOT && (released || !repeat || !reconciled_key_releases[scan]))
		print_screen_down_seen = !released;
	if (released) { host_virtual_key_by_scan[scan] = 0; return; }
	if (repeat && reconciled_key_releases[scan]) return;
	// A fresh press proves that an earlier press ended, even if no poll ran between actions
	if (release_previous_press && !repeat && guest_keys[scan]) send_key(scan, true);
	if (!repeat || !host_virtual_key_by_scan[scan])
		host_virtual_key_by_scan[scan] = win32_key_state_key(virtual_key, scan);
	const unsigned key = host_virtual_key_by_scan[scan];
	// Observe unmapped keys and host shortcuts too: their shared VK state could 
	// make a still valid for the guest held key look released
	for (unsigned other = 0; key && other < 512; ++other)
		if (other != scan && guest_keys[other] && guest_virtual_key_by_scan[other] == key)
			guest_key_state_ambiguous[other] = true;
}

void win32_application::send_key(unsigned scan, bool released, unsigned host_key, unsigned virtual_key)
{
	if (!keyboard || input_paused || scan >= 512) return;
	sync_input();
	if (released && !guest_keys[scan]) return;
	u32 key;
	if (guest_keys[scan]) key = guest_key_by_scan[scan];
	else if (keyboard_use_mapping)
	{
		const BXKeyEntry* entry = shared_keymap->findHostKey(host_key);
		if (!entry)
		{
			BX_ERROR(("host key 0x%x not mapped!", host_key));
			return;
		}
		key = entry->baseKey;
	}
	else key = translate_win32_key(scan);
	if (key == BX_KEY_UNHANDLED) return;
	if (!released && guest_keys[scan] && (key == BX_KEY_CTRL_L ||
		key == BX_KEY_CTRL_R || key == BX_KEY_ALT_L || key == BX_KEY_ALT_R ||
		key == BX_KEY_SHIFT_L || key == BX_KEY_SHIFT_R)) return;
	keyboard->gen_scancode(key | (released ? BX_KEY_RELEASED : 0));
	if (!released && !guest_keys[scan])
	{
		const unsigned state_key = win32_key_state_key(virtual_key, scan);
		guest_virtual_key_by_scan[scan] = state_key;
		guest_key_state_ambiguous[scan] = false;
		// Main/keypad Enter and NumLock-off navigation can share a VK. 
		for (unsigned other = 0; state_key && other < 512; ++other)
			if (other != scan && host_virtual_key_by_scan[other] == state_key)
				guest_key_state_ambiguous[scan] = true;
	}
	if (released) guest_virtual_key_by_scan[scan] = 0;
	// Repeats, focus-loss cleanup and releases from any output retain the
	// original guest key even if the host keyboard layout changes meanwhile.
	guest_key_by_scan[scan] = key;
	guest_keys[scan] = !released;
}

void win32_application::release_guest_keys()
{
	if (input_paused) { input_reset_pending = true; return; }
	for (unsigned i = 0; i < 512; ++i)
		if (guest_keys[i]) send_key(i, true);
}

bool win32_application::consume_hotkey_key(unsigned scan, bool released, bool repeat,
	bool allow_repeat)
{
	if (scan >= 512) return false;
	// A fresh press also recovers when the previous release went to another app.
	if (!released && !repeat)
	{
		swallowed_hotkey_keys[scan] = false;
		fullscreen_hotkey_pressed[scan] = false;
		reconciled_key_releases[scan] = false;
	}
	// Fullscreen owns the whole press, even if releasing Alt makes a scale
	// shortcut match. Keep this state across focus changes and output windows.
	if (fullscreen_hotkey_pressed[scan])
	{
		if (released) fullscreen_hotkey_pressed[scan] = false;
		return true;
	}
	// A delayed key-up or repeat must not revive a repaired press.
	if (reconciled_key_releases[scan]) return true;
	if (!swallowed_hotkey_keys[scan]) return false;
	if (!released && repeat && allow_repeat) return false;
	if (released) swallowed_hotkey_keys[scan] = false;
	return true;
}

void win32_application::suppress_fullscreen_key(unsigned scan)
{
	if (input_paused || scan >= 512) return;
	send_key(scan, true);
	fullscreen_hotkey_pressed[scan] = true;
}

static const struct { unsigned scan; int key; unsigned modifier; } win32_modifier_keys[] = {
	{ 0x1d, VK_LCONTROL, WIN32_HOTKEY_CTRL }, { 0x11d, VK_RCONTROL, WIN32_HOTKEY_CTRL },
	{ 0x38, VK_LMENU, WIN32_HOTKEY_ALT }, { 0x138, VK_RMENU, WIN32_HOTKEY_ALT },
	{ 0x2a, VK_LSHIFT, WIN32_HOTKEY_SHIFT }, { 0x36, VK_RSHIFT, WIN32_HOTKEY_SHIFT },
	{ 0x15b, VK_LWIN, WIN32_HOTKEY_GUI }, { 0x15c, VK_RWIN, WIN32_HOTKEY_GUI }
};

// Let the guest see each press until the full chord is released.
bool win32_application::release_chord_event(unsigned scan, unsigned held, bool released, bool repeat)
{
	if (!capture_owner || keyboard_capture_starting || !hotkey_release_input.enabled) return false;
	const unsigned chord = hotkey_release_input.modifiers;
	unsigned modifier = 0;
	for (const auto& key : win32_modifier_keys)
		if (key.scan == scan) modifier = key.modifier;
	if (!(modifier & chord) || (held & ~chord) || mouse_buttons || win32_host_mouse_buttons() ||
		((GetKeyState(VK_XBUTTON1) | GetKeyState(VK_XBUTTON2)) & 0x8000))
	{
		cancel_release_chord();
		return false;
	}
	if (released)
	{
		const bool complete = release_keys == chord;
		if (!complete || !held) cancel_release_chord();
		return complete && !held;
	}
	if (repeat) return false;
	// Each modifier must join the same press exactly once.
	if ((release_keys & modifier) || held != (release_keys | modifier))
	{
		cancel_release_chord();
		return false;
	}
	if (!release_keys)
	{
		// Include keys already down when the user entered the console.
		for (unsigned key = VK_BACK; key < 256; ++key)
		{
			if (key == VK_CONTROL || key == VK_MENU || key == VK_SHIFT ||
				key == host_virtual_key_by_scan[scan]) continue;
			if (keyboard_key_state(key) & 0x8000) return false;
		}
	}
	release_keys |= modifier;
	return false;
}

void win32_application::suppress_hotkey_keys(unsigned scan, unsigned modifiers,
	bool release_modifiers)
{
	if (input_paused || scan >= 512) return;
	sync_input();
	swallowed_hotkey_keys[scan] = true;
	if (!release_modifiers) return;
	// release the guest modifiers before injecting the complete sequence. 
	// Suppression belongs to the shared keyboard so repeats and releases can arrive 
	// at a different output window.
	for (const auto& key : win32_modifier_keys)
	{
		if ((modifiers & key.modifier) &&
			(guest_keys[key.scan] || (keyboard_key_state(key.key) & 0x8000)))
		{
			swallowed_hotkey_keys[key.scan] = true;
			send_key(key.scan, true);
		}
	}
}

void win32_application::send_ctrl_alt_delete()
{
	if (!(guest_controls() & win32_manager_panel::keyboard_ready)) return;
	const u32 sequence[] = {
		BX_KEY_CTRL_L, BX_KEY_ALT_L, BX_KEY_DELETE,
		BX_KEY_DELETE | BX_KEY_RELEASED, BX_KEY_ALT_L | BX_KEY_RELEASED,
		BX_KEY_CTRL_L | BX_KEY_RELEASED
	};
	for (u32 key : sequence) keyboard->gen_scancode(key);
}

void win32_application::send_mouse(int dx, int dy, int dz, unsigned buttons)
{
	if (mouse && !input_paused)
		mouse->mouse_motion(dx, dy, dz, buttons);
}

void win32_application::send_host_mouse(double dx, double dy, int dz,
	unsigned buttons)
{
	if (!mouse || input_paused) return;
	// The window has already converted host Y to the positive-up axis used by PS/2 and DEC mice.
	mouse_remainder_x += dx * (mouse_invert_x ? -mouse_speed : mouse_speed);
	mouse_remainder_y += dy * (mouse_invert_y ? -mouse_speed : mouse_speed);
	// Raw motion has signed 32-bit counts rather than client-pixel deltas.
	// Bound the scaled result before converting to the guest's integer API.
	const double minimum = (std::numeric_limits<int>::min)();
	const double maximum = (std::numeric_limits<int>::max)();
	mouse_remainder_x = (std::max)(minimum, (std::min)(maximum, mouse_remainder_x));
	mouse_remainder_y = (std::max)(minimum, (std::min)(maximum, mouse_remainder_y));
	const int scaled_x = (int)mouse_remainder_x;
	const int scaled_y = (int)mouse_remainder_y;
	mouse_remainder_x -= scaled_x;
	mouse_remainder_y -= scaled_y;
	if (scaled_x || scaled_y || dz || buttons != mouse_buttons)
		send_mouse(scaled_x, scaled_y, dz, buttons);
	mouse_buttons = buttons;
}

void win32_application::release_input_session()
{
	mouse_remainder_x = mouse_remainder_y = 0.0;
	set_mouse_capture(nullptr);
	std::fill_n(host_virtual_key_by_scan, 512, 0);
}

bool win32_application::set_raw_mouse_target(HWND target)
{
	if (raw_mouse_target == target) return true;
	// Keep legacy buttons and wheel events, and receive motion only while
	// this application is in the foreground. These APIs predate Windows 7.
	RAWINPUTDEVICE mouse = { 0x01, 0x02, target ? DWORD(RIDEV_DEVNOTIFY) : DWORD(RIDEV_REMOVE), target };
	if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
	{
		printf("%%WIN32-W-RAWMOUSE: Unable to %s raw mouse input (error %lu).\n",
			target ? "capture" : "release", GetLastError());
		return false;
	}
	raw_mouse_target = target;
	return true;
}

void win32_application::discard_raw_mouse_input(HWND window)
{
	if (!window) return;
	MSG msg;
	while (PeekMessage(&msg, window, WM_INPUT, WM_INPUT, PM_REMOVE | PM_QS_INPUT))
	{
		if (msg.message == WM_QUIT) request_shutdown();
		else DefWindowProcW(msg.hwnd, msg.message, msg.wParam, msg.lParam);
	}
}

void win32_application::set_mouse_capture(bx_win32_gui_c* target)
{
	if (target && (input_paused || media.active() || (!keyboard && !mouse))) return;
	if (target && (!target->window || target->retired ||
		!win32_display_active(target->window))) return;
	if (capture_owner == target) return;
	cancel_release_chord();
	const unsigned transition = ++mouse_capture_transition;
	if (!mouse_absolute)
	{
		HWND previous_target = raw_mouse_target;
		set_raw_mouse_target(nullptr);
		discard_raw_mouse_input(previous_target);
		if (target && target->window != previous_target) discard_raw_mouse_input(target->window);
		// PeekMessage can run a nested main-thread callback. A newer capture
		// request or display retirement takes precedence over this request.
		if (transition != mouse_capture_transition ||
			(target && (shutting_down || !target->window || target->retired ||
			 !win32_display_active(target->window))))
		{
			if (capture_owner && !raw_mouse_target &&
				!set_raw_mouse_target(capture_owner->window)) set_mouse_capture(nullptr);
			return;
		}
	}
	auto* previous = capture_owner;
	const bool transferring = previous && target;
	// Absolute coordinates belong to one window, while fractional motion
	// belongs to the shared guest stream. Only handoffs retain that carry.
	if (mouse_absolute && (!previous || !target))
		mouse_remainder_x = mouse_remainder_y = 0.0;
	capture_owner = nullptr;
	if (previous)
	{
		previous->strip.hide();
		previous->reset_absolute_mouse_position();
		if (!mouse_absolute)
		{
			ClipCursor(nullptr);
			if (GetCapture() == previous->window) ReleaseCapture();
		}
		previous->update_title();
	}
	if (target)
	{
		target->reset_absolute_mouse_position();
		target->strip.hide();
		target->wheel_remainder = 0;
		// Continue guest-held buttons during a handoff. 
		const unsigned ignored = win32_host_mouse_buttons() &
			~(transferring ? mouse_buttons : 0);
		target->ignored_mouse_buttons = win32_mouse_button_flags(ignored);
		// Publish the new owner before SetCapture notifies the previous window.
		capture_owner = target;
		// Like SDL with relative mode disabled, absolute input leaves the
		// host pointer free to leave and reenter the client area.
		if (!mouse_absolute)
		{
			SetCapture(target->window);
			if (GetCapture() != target->window || !target->confine_mouse() ||
				!set_raw_mouse_target(target->window))
			{
				capture_owner = nullptr;
				mouse_remainder_x = mouse_remainder_y = 0.0;
				ClipCursor(nullptr);
				if (GetCapture() == target->window) ReleaseCapture();
			}
		}
		target->update_title();
	}
	if (transferring && capture_owner)
		reconcile_mouse_releases();
	else
	{
		// A release or failed handoff ends the mouse session. 
		// Send the/ release before clearing capture.
		if (guest_mouse_captured) send_mouse(0, 0, 0, 0);
		if (input_paused) input_reset_pending = true;
		mouse_buttons = 0;
	}
	if (!capture_owner)
	{
		release_guest_keys();
		set_raw_mouse_target(nullptr);
	}
	set_keyboard_capture(capture_owner != nullptr);
	SetCursor(capture_owner ? nullptr : LoadCursor(nullptr, IDC_ARROW));
	if (mouse && !input_paused)
	{
		guest_mouse_captured = capture_owner != nullptr;
		mouse->set_mouse_capture(guest_mouse_captured);
	}
}

void bx_win32_gui_c::specific_init(unsigned, unsigned)
{
	application.invoke([this] { initialize_window(); });
	new_gfx_api = true;
}

void bx_win32_gui_c::initialize_window()
{
	if (retired || application.shutting_down)
		FAILURE(Win32, "Cannot initialize a retired display");
	if (window) return;
	if (width == 0 || height == 0) dimension_update_impl(640, 480);
	embedded_host = primary ? application.manager_host() : nullptr;
	const DWORD style = embedded_host ? WS_CHILD | WS_CLIPSIBLINGS : win32_window_style;
	RECT rect = {};
	if (!embedded_host)
		rect = window_rect_for_client(driven_width, driven_height);
	else if (!GetClientRect(embedded_host, &rect))
		FAILURE(Win32, "Unable to size managed display");
	HWND created = CreateWindowExW(0, win32_window_class, window_title.c_str(),
		style, embedded_host ? 0 : CW_USEDEFAULT, embedded_host ? 0 : CW_USEDEFAULT,
		rect.right - rect.left, rect.bottom - rect.top, embedded_host, nullptr, GetModuleHandle(nullptr), this);
	if (!created)
		FAILURE(Win32, "Unable to create display window");
	resize_window_to_guest();
	update_scrollbars();
	update_title();
	// Managed guests without graphics still need the command window for Stop and Media.
	const size_t outputs = application.output_count();
	if (!embedded_host || outputs) ShowWindow(window, embedded_host ? SW_SHOWNA : SW_SHOW);
}

void bx_win32_gui_c::update_title()
{
	if (!window) return;
	// Same supported hints and ordering as SDL's build_window_titles().
	std::wstring title;
	if (detached)
	{
		title.resize(GetWindowTextLengthW(embedded_host) + 1);
		title.resize(GetWindowTextW(embedded_host, title.data(), (int)title.size()));
		if (!title.empty()) title += L" - ";
	}
	title += window_title;
	const auto append_hint = [&](const win32_hotkey_binding& binding, const wchar_t* hint)
	{
		if (!binding.enabled) return;
		title += L" - ";
		title.append(binding.display.begin(), binding.display.end());
		title += L" ";
		title += hint;
	};
	if (application.capture_owner == this)
	{
		append_hint(application.hotkey_release_input, L"releases input");
		append_hint(application.hotkey_mouse_capture, L"releases input");
	}
	else if (!application.capture_on_click)
		append_hint(application.hotkey_mouse_capture, L"captures input");
	append_hint(application.hotkey_media, L"media");
	if (application.has_keyboard()) append_hint(application.hotkey_ctrl_alt_delete, L"sends C+A+Del");
	append_hint(application.hotkey_reset_window, L"resets window");
	SetWindowTextW(window, title.c_str());
}

void bx_win32_gui_c::dimension_update(unsigned x, unsigned y,
	unsigned, unsigned, unsigned)
{
	application.invoke([=] { dimension_update_impl(x, y); });
}

void bx_win32_gui_c::dimension_update_impl(unsigned x, unsigned y)
{
	if (retired) return;
	// Bound a frame to the IFB1 pixel budget, allowing wide guest modes.
	constexpr unsigned max_pixels = win32_manager_screen::max_pixels;
	constexpr unsigned max_axis = (std::numeric_limits<u16>::max)();
	if (!x || !y || x > max_axis || y > max_axis || x > max_pixels / y)
		FAILURE(Win32, "Invalid display dimensions");
	if (x == width && y == height) return;
	reset_absolute_mouse_position();
	pixels.reset();
	width = x;
	height = y;
	++frame_revision;
	// An embedded or maximized display can change modes without WM_SIZE.
	if (window) InvalidateRect(window, nullptr, FALSE);
	host_xres = (u16)x;
	host_yres = (u16)y;
	host_bpp = 32;
	update_driven_size();
	resize_window_to_guest();
	update_window_geometry();
	if (embedded_host) application.publish_controls();
}

int bx_win32_gui_c::window_scale() const
{
	if (runtime_scale_override) return runtime_scale_override;
	return application.configured_scale;
}

void bx_win32_gui_c::update_driven_size()
{
	const unsigned scale = (unsigned)window_scale();
	const unsigned limit = (unsigned)(std::numeric_limits<int>::max)() / scale;
	if (!width || !height || width > limit || height > limit)
		FAILURE(Win32, "Scaled display dimensions are out of range");
	driven_width = (int)(width * scale);
	driven_height = (int)(height * scale);
}

RECT bx_win32_gui_c::window_rect_for_client(int client_width, int client_height) const
{
	RECT rect = { 0, 0, client_width, client_height };
	const DWORD style = window ? (DWORD)GetWindowLongPtr(window, GWL_STYLE) : win32_window_style;
	const DWORD ex_style = window ? (DWORD)GetWindowLongPtr(window, GWL_EXSTYLE) : 0;
	if (!win32_adjust_window_rect(rect, style, FALSE, ex_style, win32_window_dpi(window)) ||
		(long long)rect.right - rect.left <= 0 || (long long)rect.bottom - rect.top <= 0 ||
		(long long)rect.right - rect.left > (std::numeric_limits<int>::max)() ||
		(long long)rect.bottom - rect.top > (std::numeric_limits<int>::max)())
		FAILURE(Win32, "Unable to calculate display window size");
	return rect;
}

void bx_win32_gui_c::resize_window_to_guest()
{
	if (!window || retired) return;
	if (embedded())
	{
		RECT rect = {};
		pending_guest_resize = false;
		if (GetClientRect(embedded_host, &rect))
			SetWindowPos(window, nullptr, 0, 0, rect.right, rect.bottom,
				SWP_NOZORDER | SWP_NOACTIVATE);
		return;
	}
	if (fullscreen)
	{
		// A mode change while fullscreen must survive the return to a saved
		// maximized/minimized window. A normal saved rectangle stays manual.
		if (windowed.placement.showCmd == SW_SHOWMAXIMIZED ||
			windowed.placement.showCmd == SW_SHOWMINIMIZED)
			pending_guest_resize = true;
		return;
	}
	if (IsZoomed(window) || IsIconic(window))
	{
		pending_guest_resize = true;
		return;
	}
	RECT rect = window_rect_for_client(driven_width, driven_height);
	// SetWindowPos can synchronously send WM_SIZE. Consume the request first
	// so that notification cannot recursively apply the same guest resize.
	pending_guest_resize = false;
	if (application.video_fit == win32_fit::actual)
	{
		// Keep the scroll bars reachable even for a guest larger than the monitor.
		RECT bounds;
		const SIZE size = { rect.right - rect.left, rect.bottom - rect.top };
		pending_guest_resize = !GetWindowRect(window, &bounds) ||
			!win32_set_dpi_bounds(window, bounds, size, true);
		return;
	}
	// Allow exact guest-driven sizes beyond Windows' interactive tracking limits.
	if (!SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left,
		rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING))
		pending_guest_resize = true;
}

void bx_win32_gui_c::reset_window_size()
{
	if (!window || retired) return;
	reset_absolute_mouse_position();
	if (fullscreen) toggle_fullscreen();
	if (fullscreen || !window) return;
	if (embedded())
	{
		application.publish_controls();
		PostMessage(embedded_host, win32_manager_display_size, (WPARAM)window, window_scale());
		return;
	}
	if (IsZoomed(window) || IsIconic(window)) ShowWindow(window, SW_RESTORE);
	// Manual resizing changes only the host window. 
	// The framebuffer dimensions remain the guest-driven state.
	resize_window_to_guest();
}

void bx_win32_gui_c::adjust_window_scale(int delta)
{
	if (!window || retired) return;
	const int current = window_scale();
	const int next = (std::max)(1, (std::min)(8, current + delta));
	if (next == runtime_scale_override) return;
	runtime_scale_override = next;
	update_driven_size();
	reset_window_size();
}

void bx_win32_gui_c::update_scrollbars()
{
	if (!window || window_transition || updating_scrollbars) return;
	if (application.video_fit != win32_fit::actual)
	{
		scroll_remainder = 0;
		if (!(GetWindowLongPtr(window, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL))) return;
		SCROLLINFO info = { sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
		updating_scrollbars = true;
		SetScrollInfo(window, SB_HORZ, &info, TRUE);
		SetScrollInfo(window, SB_VERT, &info, TRUE);
		updating_scrollbars = false;
		return;
	}
	if (IsIconic(window)) return;
	RECT client;
	if (!GetClientRect(window, &client)) return;

	// Start without either bar. Adding one can force the other.
	const int dpi = win32_window_dpi(window);
	const int cx = win32_system_metric(SM_CXVSCROLL, dpi);
	const int cy = win32_system_metric(SM_CYHSCROLL, dpi);
	const LONG_PTR style = GetWindowLongPtr(window, GWL_STYLE);
	const int w = client.right + (style & WS_VSCROLL ? cx : 0);
	const int h = client.bottom + (style & WS_HSCROLL ? cy : 0);
	const bool horizontal = (int)width > w - ((int)height > h ? cx : 0);
	const bool vertical = (int)height > h - (horizontal ? cy : 0);

	// Windows clamps the position and hides a bar when its page covers the range.
	const auto set_bar = [this](int bar, int extent, int page)
	{
		SCROLLINFO info = { sizeof(info), SIF_RANGE | SIF_PAGE, 0, extent - 1, (UINT)(std::max)(1, page) };
		SetScrollInfo(window, bar, &info, TRUE);
	};
	updating_scrollbars = true;
	set_bar(SB_HORZ, width, w - (vertical ? cx : 0));
	set_bar(SB_VERT, height, h - (horizontal ? cy : 0));
	updating_scrollbars = false;
}

void bx_win32_gui_c::scroll_view(int bar, int request, int lines)
{
	SCROLLINFO info = { sizeof(info), SIF_ALL };
	const LONG_PTR style = bar == SB_HORZ ? WS_HSCROLL : WS_VSCROLL;
	if (!(GetWindowLongPtr(window, GWL_STYLE) & style) || !GetScrollInfo(window, bar, &info)) return;
	const int old = info.nPos;
	switch (request)
	{
	case SB_LINEUP: info.nPos -= 32 * lines; break;
	case SB_LINEDOWN: info.nPos += 32 * lines; break;
	case SB_PAGEUP: info.nPos -= (int)info.nPage; break;
	case SB_PAGEDOWN: info.nPos += (int)info.nPage; break;
	case SB_THUMBTRACK:
	case SB_THUMBPOSITION: info.nPos = info.nTrackPos; break;
	case SB_TOP: info.nPos = info.nMin; break;
	case SB_BOTTOM: info.nPos = info.nMax; break;
	default: return;
	}
	info.fMask = SIF_POS;
	if (SetScrollInfo(window, bar, &info, TRUE) == old) return;
	reset_absolute_mouse_position();
	InvalidateRect(window, nullptr, FALSE);
}

void bx_win32_gui_c::update_window_geometry(bool resized)
{
	if (resized) update_scrollbars();
	if (detached && !fullscreen && !window_transition && !IsIconic(window) && !IsZoomed(window))
	{
		const HMONITOR screen = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
		MONITORINFO monitor = { sizeof(monitor) };
		RECT rect;
		if (screen && GetMonitorInfo(screen, &monitor) && GetWindowRect(window, &rect) && !IsRectEmpty(&rect))
		{
			OffsetRect(&rect, -monitor.rcWork.left, -monitor.rcWork.top);
			detached_monitor = screen;
			detached_bounds = rect;
		}
	}
	if (application.media.active() && !IsIconic(window))
		application.media.reposition(embedded_host && !application.output_count() ? embedded_host : window);
	if (application.capture_owner == this)
	{
		if (IsIconic(window)) application.set_mouse_capture(nullptr);
		else if (!application.mouse_absolute)
		{
			if (!confine_mouse()) application.set_mouse_capture(nullptr);
		}
	}
}

void bx_win32_gui_c::graphics_frame_update(const u32* frame,
	unsigned x, unsigned y)
{
	application.invoke([=]
	{
		if (!window || retired || !frame) return;
		dimension_update_impl(x, y);
		// Resizing can dispatch window messages before control returns.
		if (!window || retired || width != x || height != y) return;
		if (pixels && std::equal(pixels->begin(), pixels->end(), frame)) return;

		// Reuse the buffer unless a reader still owns the previous frame.
		const size_t count = (size_t)x * y;
		if (!pixels || pixels.use_count() != 1)
			pixels = std::make_shared<std::vector<u32>>(frame, frame + count);
		else
			std::copy_n(frame, count, pixels->data());
		++frame_revision;
		presenter.request_frame();
	});
}

void win32_application::copy_screen(const bx_win32_gui_c& display, DWORD id)
{
	if (!manager_panel || !display.primary || display.retired || shutting_down || !id) return;
	// Claim only the request issued through this launch's inherited panel.
	if (InterlockedCompareExchange(&manager_panel->screen_request, 0, (LONG)id) != (LONG)id) return;
	wchar_t name[80];
	manager_panel->screen_name(name, id);
	HANDLE file = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name);
	if (!file) return; // The manager may already have cancelled this request.
	auto screen = win32_manager_screen::map(file);
	CloseHandle(file);
	using Screen = win32_manager_screen;
	if (!screen) return;

	const auto frame = display.snapshot();
	if (!frame.blank())
	{
		screen->width = frame.width;
		screen->height = frame.height;
		screen->stride = frame.width * sizeof(u32);
		screen->bytes = frame.height * screen->stride;
		std::copy(frame.pixels->begin(), frame.pixels->end(), screen->pixels);
	}
	InterlockedExchange(&screen->state, frame.blank() ? Screen::blank : Screen::ready);
	PostMessageW(managed_host, win32_manager_screen_ready, (WPARAM)display.window, id);
}

void bx_win32_gui_c::publish_thumbnail(win32_manager_thumbnail& slot)
{
	const LONG id = InterlockedCompareExchange(&slot.state, 0, 0);
	if (id <= 0 || (id == thumbnail_id && frame_revision == thumbnail_revision)) return;

	const auto source = snapshot();
	unsigned w = 0, h = 0;
	const u32* scaled = nullptr;
	if (!source.blank())
	{
		// Each guest axis fits in 16 bits. Keep at least one sample on the short axis.
		w = std::clamp(source.width * slot.max_height / source.height, 1u, slot.max_width);
		h = std::clamp(source.height * slot.max_width / source.width, 1u, slot.max_height);
		try { scaled = thumbnail_filter.scale(source, w, h); }
		catch (const std::bad_alloc&) { return; } // A missed preview can wait for the next poll.
	}
	auto& frame = slot.frame;
	// A guest change may disappear when scaled. Always seed a new subscription.
	thumbnail_revision = source.revision;
	if (id == thumbnail_id && frame.width == w && frame.height == h &&
		(!scaled || std::equal(scaled, scaled + w * h, frame.pixels))) return;
	frame.width = w;
	frame.height = h;
	if (scaled) std::copy_n(scaled, w * h, frame.pixels);
	// A tab switch can cancel or replace the subscription while we scale.
	if (InterlockedCompareExchange(&slot.state, -id, id) == id) thumbnail_id = id;
}

const u32* win32_linear_filter::scale(const win32_frame_snapshot& source,
	unsigned x, unsigned y)
{
	if ((size_t)x > filtered_pixels.max_size() / y)
		FAILURE(Win32, "Filtered display dimensions are out of range");
	filtered_pixels.resize((size_t)x * y);
	linear_columns.resize(x);
	for (unsigned column = 0; column < x; ++column)
		linear_columns[column] = win32_linear_axis(column, source.width, x);
	for (unsigned row = 0; row < y; ++row)
	{
		const auto sample = win32_linear_axis(row, source.height, y);
		const u32* top = source.pixels->data() + (size_t)sample.first * source.width;
		const u32* bottom = source.pixels->data() + (size_t)sample.second * source.width;
		u32* target = filtered_pixels.data() + (size_t)row * x;
		for (unsigned column = 0; column < x; ++column)
		{
			const auto& horizontal = linear_columns[column];
			const u32 a = win32_linear_mix(top[horizontal.first], top[horizontal.second], horizontal.fraction);
			const u32 b = win32_linear_mix(bottom[horizontal.first], bottom[horizontal.second], horizontal.fraction);
			target[column] = 0xff000000 | win32_linear_mix(a, b, sample.fraction);
		}
	}
	return filtered_pixels.data();
}

#ifdef ES40_WIN32_D3D_PROBE
void win32_presenter::allocate_device()
{
	accelerated.reset(new (std::nothrow) win32_d3d);
	if (accelerated) accelerated->output.window = target;
	else printf("%%WIN32-W-RENDER: Device allocation failed. Renderer=GDI.\n");
}
#endif

void win32_presenter::attach(HWND hwnd, const char* choice)
{
	target = hwnd;
	if (choice && !_stricmp(choice, "gdi"))
	{
		printf("%%WIN32-I-RENDER: %p Renderer=GDI.\n", hwnd);
		return;
	}
#ifdef ES40_WIN32_D3D_PROBE
	automatic = !choice || !*choice || !_stricmp(choice, "auto");
	hardware = automatic || !_stricmp(choice, "hardware");
	if (!hardware && _stricmp(choice, "warp"))
		printf("%%WIN32-W-RENDER: video.renderer expects auto, hardware, warp or gdi. Renderer=GDI.\n");
	else allocate_device();
#else
	printf("%%WIN32-W-RENDER: D3D11 unavailable in this build. Renderer=GDI.\n");
#endif
}

// Pace guest updates only. Expose and resize paints always use the newest
// snapshot, even when the guest has stopped producing frames.
void win32_presenter::request_frame()
{
	if (!visible()) return;
#ifdef ES40_WIN32_D3D_PROBE
	// The occlusion timer will test visibility and paint the latest frame.
	if (accelerated && accelerated->output.occluded) return;
#endif
	const auto now = std::chrono::steady_clock::now();
	if (now < next_frame)
	{
		// Do not push the deadline back on every incoming frame.
		if (frame_pending) return;
		const auto delay = std::chrono::ceil<std::chrono::milliseconds>(next_frame - now);
		frame_pending = SetTimer(target, win32_frame_timer, (UINT)delay.count(), nullptr) != 0;
		if (frame_pending) return;
	}
	InvalidateRect(target, nullptr, FALSE);
}

void win32_presenter::timer(UINT_PTR id)
{
	if (!target) return;
	KillTimer(target, id);
	if (id == win32_frame_timer)
	{
		if (!frame_pending) return;
		frame_pending = false;
		request_frame();
	}
	else if (visible()) InvalidateRect(target, nullptr, FALSE);
}

void win32_presenter::submit(HWND hwnd, HDC dc,
	const win32_frame_snapshot& source, win32_fit fit, bool linear)
{
	// BeginPaint can dispatch messages, including teardown of this window.
	if (!dc || hwnd != target || !visible()) return;
	RECT rect;
	if (!GetClientRect(hwnd, &rect) || IsRectEmpty(&rect)) return;
	if (frame_pending) KillTimer(hwnd, win32_frame_timer);
	frame_pending = false;
	next_frame = std::chrono::steady_clock::now() + std::chrono::milliseconds(16);
#ifdef ES40_WIN32_D3D_PROBE
	// DXGI can dispatch messages. A nested detach must not free the active device.
	if (drawing) { InvalidateRect(hwnd, nullptr, FALSE); return; }
	while (accelerated)
	{
		drawing = true;
		struct draw_guard { bool& busy; ~draw_guard() { busy = false; } } guard{drawing};
		auto gpu = std::move(accelerated);
		auto& output = gpu->output;
		const bool starting = !output.factory;
		HRESULT hr = starting ? gpu->create(hardware, true, false) : S_OK;
		if (SUCCEEDED(hr) && target == hwnd) hr = output.draw(&source, fit, linear);
		if (target != hwnd) return;
		// A static desktop may send no more frames after occlusion.
		if (hr == DXGI_STATUS_OCCLUDED && !SetTimer(hwnd, win32_present_timer, 250, nullptr))
		{
			output.stage = "occlusion timer";
			hr = E_FAIL;
		}
		if (hr != DXGI_STATUS_OCCLUDED) KillTimer(hwnd, win32_present_timer);
		if (SUCCEEDED(hr))
		{
			if (starting) printf("%%WIN32-I-RENDER: %p Renderer=D3D11 (%s).\n", hwnd,
				hardware ? gpu->adapter_type : "WARP");
			accelerated = std::move(gpu);
			return;
		}
		const bool retry = automatic && hardware;
		printf("%%WIN32-W-RENDER: %p %s failed (0x%08lX). %s\n",
			hwnd, output.stage, (unsigned long)hr, retry ? "Trying WARP." : "Renderer=GDI.");
		// Release the failed chain before binding another to this window.
		// A fresh device uploads the whole snapshot in this same paint.
		gpu.reset();
		if (target != hwnd) return;
		if (retry)
		{
			hardware = false;
			allocate_device();
		}
	}
#endif
	prepare_paint_buffer(dc, rect.right, rect.bottom);
	// Compose the background and image offscreen.
	FillRect(paint_dc, &rect, (HBRUSH)GetStockObject(BLACK_BRUSH));
	const auto view = win32_window_viewport(hwnd, rect, source.width, source.height, fit);
	if (!source.blank() && view.width && view.height)
	{
		const unsigned w = view.width, h = view.height;
		const bool scale = linear && (w != source.width || h != source.height);
		const u32* frame = scale ? filter.scale(source, w, h) : source.pixels->data();
		const unsigned source_width = scale ? w : source.width;
		const unsigned source_height = scale ? h : source.height;
		BITMAPINFO info = {};
		info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth = (LONG)source_width;
		info.bmiHeader.biHeight = -(LONG)source_height;
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;
		SetStretchBltMode(paint_dc, COLORONCOLOR);
		StretchDIBits(paint_dc, view.left, view.top,
			w, h, 0, 0, source_width, source_height, frame, &info,
			DIB_RGB_COLORS, SRCCOPY);
	}
	BitBlt(dc, 0, 0, rect.right, rect.bottom, paint_dc, 0, 0, SRCCOPY);
}

void win32_presenter::detach()
{
	if (target && frame_pending) KillTimer(target, win32_frame_timer);
	frame_pending = false;
	next_frame = {};
	if (target) KillTimer(target, win32_present_timer);
	target = nullptr;
#ifdef ES40_WIN32_D3D_PROBE
	accelerated.reset();
#endif
	release_paint_buffer();
	filter = {};
}

void win32_presenter::prepare_paint_buffer(HDC reference, int x, int y)
{
	if (paint_dc && paint_width == x && paint_height == y) return;
	HDC buffer_dc = CreateCompatibleDC(reference);
	HBITMAP bitmap = buffer_dc ? CreateCompatibleBitmap(reference, x, y)
		: nullptr;
	HGDIOBJ original = bitmap ? SelectObject(buffer_dc, bitmap) : nullptr;
	if (!original || original == HGDI_ERROR)
	{
		if (bitmap) DeleteObject(bitmap);
		if (buffer_dc) DeleteDC(buffer_dc);
		FAILURE(Win32, "Unable to create display paint buffer");
	}
	// Keep the previous buffer intact until its replacement is complete.
	release_paint_buffer();
	paint_dc = buffer_dc;
	paint_bitmap = bitmap;
	paint_original_bitmap = original;
	paint_width = x;
	paint_height = y;
}

void win32_presenter::release_paint_buffer()
{
	if (paint_dc && paint_original_bitmap)
		SelectObject(paint_dc, paint_original_bitmap);
	if (paint_bitmap) DeleteObject(paint_bitmap);
	if (paint_dc) DeleteDC(paint_dc);
	paint_dc = nullptr;
	paint_bitmap = nullptr;
	paint_original_bitmap = nullptr;
	paint_width = paint_height = 0;
}

void bx_win32_gui_c::clear_screen()
{
	application.invoke([this]
	{
		if (!window || retired || !pixels) return;
		pixels.reset();
		++frame_revision;
		presenter.request_frame();
	});
}

void bx_win32_gui_c::handle_events()
{
	application.invoke([this] { application.poll_input(); });
}

void bx_win32_gui_c::mouse_enabled_changed_specific(bool val)
{
	application.invoke([=] { application.set_mouse_capture(val ? this : nullptr); });
}

void bx_win32_gui_c::get_capabilities(u16* xres, u16* yres, u16* bpp)
{
	*xres = (u16)GetSystemMetrics(SM_CXSCREEN);
	*yres = (u16)GetSystemMetrics(SM_CYSCREEN);
	*bpp = 32;
}

bool bx_win32_gui_c::confine_mouse()
{
	RECT rect;
	if (!GetClientRect(window, &rect) || IsRectEmpty(&rect)) return false;
	MapWindowPoints(window, nullptr, (POINT*)&rect, 2);
	return ClipCursor(&rect) != 0;
}

void bx_win32_gui_c::raw_mouse_event(HRAWINPUT handle)
{
	if (application.mouse_absolute || application.input_paused || application.capture_owner != this) return;
	RAWINPUT input = {};
	UINT size = sizeof(input);
	if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != sizeof(input) ||
		input.header.dwSize != sizeof(input) || input.header.dwType != RIM_TYPEMOUSE) return;
	const RAWMOUSE& mouse = input.data.mouse;
	if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
	{
		// A source can switch modes; relative counts cannot extend its last
		// absolute position. Other devices keep their independent baselines.
		raw_mouse_positions.erase(input.header.hDevice);
		if (mouse.lLastX || mouse.lLastY)
			application.send_host_mouse((double)mouse.lLastX, -(double)mouse.lLastY,
				0, application.mouse_buttons);
		return;
	}

	// Like SDL, accept local absolute-reporting mice/tablets in relative mode.
	// Some sources use pixel coordinates (0x40), otherwise Windows normalizes
	// them to 0..65535 over the primary display or the whole virtual desktop.
	static constexpr USHORT raw_coordinates = 0x40;
	const USHORT mode = mouse.usFlags & (MOUSE_VIRTUAL_DESKTOP | raw_coordinates);
	const bool virtual_desktop = (mode & MOUSE_VIRTUAL_DESKTOP) != 0;
	const int screen_width = GetSystemMetrics(virtual_desktop ? SM_CXVIRTUALSCREEN : SM_CXSCREEN);
	const int screen_height = GetSystemMetrics(virtual_desktop ? SM_CYVIRTUALSCREEN : SM_CYSCREEN);
	const int screen_left = virtual_desktop ? GetSystemMetrics(SM_XVIRTUALSCREEN) : 0;
	const int screen_top = virtual_desktop ? GetSystemMetrics(SM_YVIRTUALSCREEN) : 0;
	if (screen_width <= 0 || screen_height <= 0 ||
		(!(mode & raw_coordinates) && (mouse.lLastX < 0 || mouse.lLastX > 65535 ||
		 mouse.lLastY < 0 || mouse.lLastY > 65535)))
	{
		raw_mouse_positions.erase(input.header.hDevice);
		return;
	}
	const long long x = (mode & raw_coordinates) ? mouse.lLastX :
		(long long)mouse.lLastX * screen_width / 65535;
	const long long y = (mode & raw_coordinates) ? mouse.lLastY :
		(long long)mouse.lLastY * screen_height / 65535;
	auto& position = raw_mouse_positions[input.header.hDevice];
	const bool continue_motion = position.valid && !(mouse.usFlags & MOUSE_ATTRIBUTES_CHANGED) &&
		position.mode == mode && position.screen_width == screen_width &&
		position.screen_height == screen_height && position.screen_left == screen_left &&
		position.screen_top == screen_top;
	// Keep tablet motion and the jump threshold in 96-DPI units.
	const double scale = 96.0 / win32_window_dpi(window);
	const double dx = (x - position.x) * scale, dy = (y - position.y) * scale;
	position = { x, y, screen_width, screen_height, screen_left, screen_top, mode, true };
	// Seed a new source/coordinate space, and ignore tablet lift/drop jumps.
	// Retain the new position after a rejected jump so normal motion resumes.
	if (!continue_motion || dx < -32 || dx > 32 || dy < -32 || dy > 32) return;
	if (dx || dy)
		application.send_host_mouse(dx, -dy, 0, application.mouse_buttons);
}

void bx_win32_gui_c::mouse_event(int x, int y, int z, unsigned flags, bool motion)
{
	if (application.capture_owner != this || application.input_paused) return;
	ignored_mouse_buttons &= flags;
	flags &= ~ignored_mouse_buttons;
	unsigned buttons = ((flags & MK_LBUTTON) ? 1 : 0) |
		((flags & MK_RBUTTON) ? 2 : 0) | ((flags & MK_MBUTTON) ? 4 : 0);
	double dx = 0, dy = 0;
	if (application.mouse_absolute && motion)
	{
		RECT rect = {};
		GetClientRect(window, &rect);
		const auto view = win32_window_viewport(window, rect, width, height, application.video_fit);
		// Crossing a black bar breaks the motion baseline. Button and wheel
		// events still reach the guest without changing that baseline.
		const bool inside = PtInRect(&rect, { x, y }) && view.contains(x, y);
		if (inside && mouse_position_valid)
		{
			dx = (x - mouse_last_x) * view.guest_per_pixel_x;
			dy = (mouse_last_y - y) * view.guest_per_pixel_y;
		}
		mouse_last_x = x;
		mouse_last_y = y;
		mouse_position_valid = inside;
	}
	application.send_host_mouse(dx, dy, z, buttons);
}

void win32_application::claim_fullscreen_monitor(bx_win32_gui_c* target)
{
	if (fullscreen_handoff || !target || !target->window || target->retired ||
		!target->fullscreen || target->window_transition || IsIconic(target->window)) return;
	const HMONITOR monitor = MonitorFromWindow(target->window, MONITOR_DEFAULTTONEAREST);
	struct handoff_guard
	{
		bool& active;
		explicit handoff_guard(bool& value) : active(value) { active = true; }
		~handoff_guard() { active = false; }
	} guard(fullscreen_handoff);
	// Like SDL, one visible fullscreen output owns each host monitor. Keep
	// the other output's fullscreen state so restoring it can claim it back.
	for (const auto& display : displays)
		if (display.get() != target && display->window && !display->retired &&
			display->fullscreen && !display->window_transition && !IsIconic(display->window) &&
			MonitorFromWindow(display->window, MONITOR_DEFAULTTONEAREST) == monitor)
			ShowWindow(display->window, SW_MINIMIZE);
}

void win32_application::show_secondary_displays()
{
	for (const auto& display : displays)
		if (!display->primary && display->window && !display->retired)
			ShowWindow(display->window, IsIconic(display->window) ? SW_RESTORE : SW_SHOW);
}

bool win32_application::apply_view(LONG controls, win32_manager_action action)
{
	using View = win32_view_overrides;
	auto& pending = manager_panel->pending_view;
	win32_fit fit = video_fit;
	bool click = capture_on_click;
	switch (InterlockedExchange(&pending.fit, 0))
	{
	case View::machine: fit = configured_fit; break;
	case View::aspect: fit = win32_fit::aspect; break;
	case View::fill: fit = win32_fit::fill; break;
	case View::actual: fit = win32_fit::actual; break;
	}
	const bool can_capture = (controls & win32_manager_panel::capture_ready) != 0;
	if (can_capture)
	{
		switch (InterlockedExchange(&pending.capture, 0))
		{
		case View::machine: click = configured_capture_on_click; break;
		case View::capture_on: click = true; break;
		case View::capture_off: click = false; break;
		}
	}

	// Apply the session command after any pending global change.
	switch (action)
	{
	case win32_manager_fit: fit = win32_fit::aspect; break;
	case win32_manager_fill: fit = win32_fit::fill; break;
	case win32_manager_actual: fit = win32_fit::actual; break;
	case win32_manager_capture_on_click: if (can_capture) click = !click; break;
	case win32_manager_use_settings:
		fit = configured_fit;
		if (can_capture) click = configured_capture_on_click;
		break;
	}
	const bool change_click = click != capture_on_click;
	const bool change_fit = fit != video_fit;
	if (!change_click && !change_fit) return false;
	video_fit = fit;
	capture_on_click = click;
	for (const auto& display : displays)
	{
		if (!display->window || display->retired) continue;
		if (change_fit)
		{
			display->reset_absolute_mouse_position();
			display->update_window_geometry();
			InvalidateRect(display->window, nullptr, FALSE);
		}
		if (change_click) display->update_title();
	}
	return true;
}

void bx_win32_gui_c::fit_fullscreen()
{
	if (window_transition || IsIconic(window)) return;
	MONITORINFO monitor = { sizeof(monitor) };
	RECT bounds;
	if (!GetWindowRect(window, &bounds)) return;
	if (!GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return toggle_fullscreen();
	const RECT& area = monitor.rcMonitor;
	if (!EqualRect(&bounds, &area) && !SetWindowPos(window, nullptr, area.left, area.top,
		area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE)) toggle_fullscreen();
}

bool bx_win32_gui_c::apply_window(const window_state& state, const RECT* bounds)
{
	if (!window || (embedded_host && application.manager_stopped())) return false;
	const auto reparent = [this](HWND parent)
	{
		SetLastError(0);
		return SetParent(window, parent) || !GetLastError();
	};
	const auto set_style = [this](int index, LONG_PTR value)
	{
		if (GetWindowLongPtr(window, index) == value) return true;
		SetLastError(0);
		return SetWindowLongPtr(window, index, value) || !GetLastError();
	};

	// Detach before clearing WS_CHILD and restore it before attaching.
	const HWND parent = GetAncestor(window, GA_PARENT);
	if (!state.parent && parent != GetDesktopWindow() && !reparent(nullptr)) return false;
	// Scroll bars follow the current viewport.
	const LONG_PTR bars = WS_HSCROLL | WS_VSCROLL;
	const LONG_PTR style = (state.style & ~(bars | WS_MAXIMIZE | WS_MINIMIZE)) |
		(GetWindowLongPtr(window, GWL_STYLE) & bars);
	if (!set_style(GWL_STYLE, style) || !set_style(GWL_EXSTYLE, state.extended)) return false;

	RECT client;
	if (state.parent)
	{
		if (parent != state.parent && !reparent(state.parent)) return false;
		if (!GetClientRect(state.parent, &client)) return false;
		bounds = &client;
	}
	const UINT flags = SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE;
	if (bounds)
		return SetWindowPos(window, nullptr, bounds->left, bounds->top,
			bounds->right - bounds->left, bounds->bottom - bounds->top, flags);
	const BOOL placed = SetWindowPlacement(window, &state.placement);
	return SetWindowPos(window, nullptr, 0, 0, 0, 0, flags | SWP_NOMOVE | SWP_NOSIZE) && placed;
}

void bx_win32_gui_c::set_detached(bool separate, const POINT* drop)
{
	if (!embedded_host || separate == detached || (separate && fullscreen)) return;
	if (application.guest_controls() & win32_manager_panel::video_ready) change_window(false, separate, drop);
}

void bx_win32_gui_c::change_window(bool full, bool separate, const POINT* drop)
{
	if (!window || retired || window_transition) return;
	window_state before{ GetParent(window), GetFocus(), GetWindowLongPtr(window, GWL_STYLE) };
	SetLastError(0);
	before.extended = GetWindowLongPtr(window, GWL_EXSTYLE);
	if ((!before.extended && GetLastError()) || !before.style || !GetWindowPlacement(window, &before.placement)) return;

	const bool opening = separate && !detached;
	const int frame_dpi = opening ? win32_window_dpi(window) : 0;
	window_state target = before;
	RECT bounds;
	if (full || opening)
	{
		MONITORINFO monitor = { sizeof(monitor) };
		HMONITOR screen = opening ? detached_monitor : nullptr;
		if (drop) screen = MonitorFromPoint(*drop, MONITOR_DEFAULTTONEAREST);
		if ((!screen || !GetMonitorInfo(screen, &monitor)) &&
			!GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
		target.parent = nullptr;
		target.focus = window;
		target.style &= ~WS_CHILD;
		if (full)
		{
			target.style = (target.style & ~win32_window_style) | WS_POPUP;
			bounds = monitor.rcMonitor;
		}
		else
		{
			target.style |= win32_window_style;
			target.extended |= WS_EX_APPWINDOW;
			bounds = detached_bounds;
			if (!detached_monitor)
			{
				bounds = { 0, 0, driven_width, driven_height };
				if (!win32_adjust_window_rect(bounds, (DWORD)target.style, FALSE,
					(DWORD)target.extended, frame_dpi)) return;
			}
			const RECT& work = monitor.rcWork;
			const LONG w = (std::min)(bounds.right - bounds.left, work.right - work.left);
			const LONG h = (std::min)(bounds.bottom - bounds.top, work.bottom - work.top);
			LONG x = work.left + (detached_monitor ? bounds.left : (work.right - work.left - w) / 2);
			LONG y = work.top + (detached_monitor ? bounds.top : (work.bottom - work.top - h) / 2);
			if (drop)
			{
				x = drop->x - w / 2;
				y = drop->y - win32_system_metric(SM_CYCAPTION, frame_dpi) / 2;
			}
			bounds = { 0, 0, w, h };
			OffsetRect(&bounds, std::clamp(x, work.left, work.right - w), std::clamp(y, work.top, work.bottom - h));
		}
	}
	else target = detached && !separate ? docked : windowed;

	strip.hide();
	window_transition = true;
	if (embedded_host) application.release_input_session();
	bool changed = apply_window(target, full || opening ? &bounds : nullptr);
	// A first drop can cross monitors while DPI messages are suppressed.
	if (changed && opening && !detached_monitor && frame_dpi != win32_window_dpi(window))
	{
		RECT frame = { 0, 0, driven_width, driven_height };
		changed = win32_adjust_window_rect(frame, (DWORD)target.style, FALSE,
			(DWORD)target.extended, win32_window_dpi(window)) &&
			win32_set_dpi_bounds(window, bounds, { frame.right - frame.left, frame.bottom - frame.top }, true);
	}
	const bool valid = changed || apply_window(before, nullptr);
	window_transition = false;
	if (!window || (embedded_host && (!valid || application.manager_stopped())))
	{
		if (window) ShowWindow(window, SW_HIDE);
		application.request_shutdown();
		return;
	}
	if (changed)
	{
		if (full) windowed = before;
		if (opening) docked = before;
		fullscreen = full;
		if (detached != separate)
		{
			detached = separate;
			pending_guest_resize = false;
			update_title();
		}
		if (!fullscreen && pending_guest_resize) resize_window_to_guest();
	}
	reset_absolute_mouse_position();
	update_window_geometry();
	if (fullscreen) application.claim_fullscreen_monitor(this);
	InvalidateRect(window, nullptr, FALSE);
	const HWND focus = changed ? target.focus : before.focus;
	const HWND root = GetAncestor(window, GA_ROOT);
	if (IsWindowVisible(window) && !IsIconic(root))
	{
		if (embedded_host) SetForegroundWindow(root);
		if (focus && GetAncestor(focus, GA_ROOT) == root && IsWindowVisible(focus) && IsWindowEnabled(focus))
			SetFocus(focus);
		else if (embedded_host) SetFocus(window);
	}
	else if (embedded() && GetFocus() == window) SetFocus(nullptr);
	application.publish_controls();
}

bool bx_win32_gui_c::strip_event(UINT msg, WPARAM wparam, LPARAM lparam)
{
	if (!strip.popup)
	{
		if (msg != WM_MOUSEMOVE && msg != WM_MOUSEHOVER) return false;
		const int y = GET_Y_LPARAM(lparam);
		if (y < 0 || y > 2 || application.mouse_buttons || win32_host_mouse_buttons() ||
			(wparam & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON)) || window_transition ||
			application.input_paused || application.media.active() || GetFocus() != window ||
			IsIconic(window) || !IsWindowVisible(window)) return false;
		RECT client;
		if (!GetClientRect(window, &client) || abs(GET_X_LPARAM(lparam) - client.right / 2) >
			MulDiv(100, win32_window_dpi(window), 96)) return false;

		// A captured pointer must pause at the edge before the controls appear.
		const bool captured = application.capture_owner == this;
		if (!captured && msg == WM_MOUSEHOVER) return false;
		if (captured && msg == WM_MOUSEMOVE)
		{
			TRACKMOUSEEVENT hover = { sizeof(hover), TME_HOVER, window, 450 };
			TrackMouseEvent(&hover);
			return false;
		}
		wchar_t name[256] = {};
		if (application.manager_host()) GetWindowTextW(application.manager_host(), name, _countof(name));
		strip.show(window, *name ? name : window_title.c_str(), client.right, captured);
		if (!strip.popup) return false;
		TRACKMOUSEEVENT leave = { sizeof(leave), TME_LEAVE, window, 0 };
		TrackMouseEvent(&leave);
		reset_absolute_mouse_position();
		SetCursor(LoadCursor(nullptr, IDC_ARROW));
	}
	if (msg == WM_INPUT || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) return true;
	POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
	if (!PtInRect(&strip.bounds, pt))
	{
		strip.hide();
		return false;
	}
	pt.x -= strip.bounds.left;
	const RECT* hit = nullptr;
	if (PtInRect(&strip.exit, pt)) hit = &strip.exit;
	if (strip.captured && PtInRect(&strip.release, pt)) hit = &strip.release;
	if (hit != strip.hot)
	{
		strip.hot = hit;
		InvalidateRect(strip.popup, nullptr, FALSE);
	}
	ignored_mouse_buttons = GET_KEYSTATE_WPARAM(wparam) & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON);
	if (msg == WM_LBUTTONDOWN) strip.pressed = hit;
	if (msg == WM_LBUTTONUP && hit && hit == strip.pressed)
	{
		strip.hide();
		application.release_input_session();
		if (hit == &strip.exit && fullscreen) toggle_fullscreen();
	}
	if (!(wparam & MK_LBUTTON)) strip.pressed = nullptr;
	return true;
}

LRESULT bx_win32_gui_c::window_event(HWND hwnd, UINT msg,
	WPARAM wparam, LPARAM lparam, bool synthetic_key)
{
	// Focus the child before filtering input.
	if (embedded_host && msg == WM_LBUTTONDOWN && IsWindowVisible(hwnd)) SetFocus(hwnd);
	const bool key_message = msg == WM_KEYDOWN || msg == WM_KEYUP ||
		msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP;
	if (key_message) lparam = win32_key_flags(wparam, lparam);
	const bool input_message = key_message || msg == WM_INPUT ||
		(msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST);
	if (key_message && !synthetic_key && !application.dispatching_captured_key &&
		application.filter_native_altgr(msg, wparam, lparam)) return 0;
	if (key_message && !synthetic_key && !application.dispatching_captured_key &&
		application.consume_native_key((unsigned)wparam, HIWORD(lparam) & 0x1ff,
			msg == WM_KEYUP || msg == WM_SYSKEYUP, (DWORD)GetMessageTime())) return 0;
	if (!synthetic_key && wparam == VK_SNAPSHOT && (msg == WM_KEYUP || msg == WM_SYSKEYUP) &&
		application.needs_print_screen_press() && !application.media.active() && application.window_owner(GetFocus()))
	{
		// SDL repairs release-only Print Screen before mapping or shortcuts.
		// Run the complete pair so normal barriers and press bookkeeping apply.
		window_event(hwnd, msg == WM_SYSKEYUP ? WM_SYSKEYDOWN : WM_KEYDOWN,
			wparam, lparam & ~(LPARAM(3) << 30), true);
		return window_event(hwnd, msg, wparam, lparam, true);
	}
	if (input_message)
	{
		// poll_input can dispatch pending modifier presses or releases.
		const bool button_or_wheel = msg >= WM_LBUTTONDOWN && msg <= WM_MOUSEHWHEEL;
		if (button_or_wheel) application.cancel_release_chord();
		// Keep native alias bookkeeping through a pause; send_key() still
		// blocks all guest changes until input resumes.
		if (key_message)
			application.observe_key(HIWORD(lparam) & 0x1ff, (unsigned)wparam,
				msg == WM_KEYUP || msg == WM_SYSKEYUP, (lparam & (1L << 30)) != 0);
		if (application.input_paused) return 0;
		application.poll_input(key_message ? HIWORD(lparam) & 0x1ff : 512);
		if (button_or_wheel) application.cancel_release_chord();
		// Releasing input can leave focus on the manager's machine list.
		const bool host_wheel = msg == WM_MOUSEWHEEL && !application.capture_owner &&
			application.video_fit == win32_fit::actual;
		if (!host_wheel && !application.media.active() && !application.window_owner(GetFocus())) return 0;
	}
	if (key_message)
	{
		const unsigned scan = HIWORD(lparam) & 0x1ff;
		const unsigned key = win32_host_hotkey_key(wparam, scan);
		const unsigned modifiers = application.keyboard_modifiers();
		const bool scale_repeat = application.scale_change_enable &&
			(application.hotkey_scale_up.matches(key, modifiers) ||
			 application.hotkey_scale_down.matches(key, modifiers));
		const bool released = msg == WM_KEYUP || msg == WM_SYSKEYUP;
		const bool repeat = (lparam & (1L << 30)) != 0;
		const bool release = application.release_chord_event(scan, modifiers, released, repeat);
		const bool consumed = application.consume_hotkey_key(scan, released, repeat, scale_repeat);
		if (release)
		{
			application.release_input_session();
			if (!application.capture_owner && embedded() && win32_display_active(hwnd))
				PostMessage(embedded_host, win32_manager_request, win32_manager_focus_shell, (LPARAM)hwnd);
			return 0;
		}
		if (consumed) return 0;
		if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && application.hotkey_media.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30)))
			{
				application.toggle_media(hwnd);
			}
			return 0;
		}
	}
	if (input_message && application.media.filter_message(msg, wparam, lparam)) return 0;
	if (fullscreen && ((input_message && !key_message) || msg == WM_MOUSEHOVER) &&
		strip_event(msg, wparam, lparam)) return 0;
	switch (msg)
	{
	case win32_manager_command:
		if (!embedded_host) return 0;
		switch (wparam)
		{
		case win32_manager_shutdown:
			application.request_shutdown();
			application.media.close();
			break;
		case win32_manager_capture:
			if (!(application.guest_controls() & win32_manager_panel::capture_ready)) break;
			SetFocus(hwnd);
			application.set_mouse_capture(this);
			break;
		case win32_manager_reset_guest: application.request_reset(); break;
		case win32_manager_release: application.release_input_session(); break;
		case win32_manager_ctrl_alt_delete:
			if (!(application.guest_controls() & win32_manager_panel::keyboard_ready)) break;
			application.release_input_session();
			application.send_ctrl_alt_delete();
			break;
		case win32_manager_media:
			// The selector restores focus to its owner. Keep it off a hidden command window.
			application.toggle_media(embedded_host && !application.output_count() ? embedded_host : hwnd);
			break;
		case win32_manager_detach: set_detached(true); break;
		case win32_manager_detach_at:
		{
			const POINT drop = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
			set_detached(true, &drop);
			break;
		}
		case win32_manager_return: set_detached(false); break;
		case win32_manager_rename: if (detached) update_title(); break;
		case win32_manager_fullscreen:
			if (application.guest_controls() & win32_manager_panel::video_ready) toggle_fullscreen();
			break;
		case win32_manager_reset_size:
			if (application.guest_controls() & win32_manager_panel::video_ready) reset_window_size();
			break;
		case win32_manager_fit:
		case win32_manager_fill:
		case win32_manager_actual:
		case win32_manager_capture_on_click:
		case win32_manager_use_settings:
			application.publish_controls((win32_manager_action)wparam);
			break;
		case win32_manager_show_displays:
			if (application.guest_controls() & win32_manager_panel::displays_ready) application.show_secondary_displays();
			break;
		case win32_manager_copy_screen:
			if (application.guest_controls() & win32_manager_panel::screen_ready) application.copy_screen(*this, (DWORD)lparam);
			break;
		}
		return 0;
	case WM_SHOWWINDOW:
		if (!wparam) strip.hide();
		if (wparam) InvalidateRect(hwnd, nullptr, FALSE);
		if (!wparam && application.capture_owner == this) application.release_input_session();
		break;
	case WM_INPUT:
		if (GET_RAWINPUT_CODE_WPARAM(wparam) == RIM_INPUT)
			raw_mouse_event((HRAWINPUT)lparam);
		return 0;
	case WM_INPUT_DEVICE_CHANGE:
		raw_mouse_positions.erase((HANDLE)lparam);
		return 0;
	case WM_CLOSE:
		if (!application.manager_host()) application.request_shutdown();
		else if (!primary)
		{
			application.release_input_session();
			ShowWindow(hwnd, SW_HIDE);
		}
		else if (detached) set_detached(false);
		else if (fullscreen) toggle_fullscreen();
		return 0;
	case WM_SYSCOMMAND:
		// SetThreadExecutionState handles display power; screen savers also
		// require suppressing their window command, as in SDL's Windows driver.
		if ((wparam & 0xfff0) == SC_SCREENSAVE || (wparam & 0xfff0) == SC_MONITORPOWER)
			return 0;
		break;
	case WM_SETFOCUS:
		reset_absolute_mouse_position();
		if (application.capture_owner && application.capture_owner != this)
			application.set_mouse_capture(this);
		return 0;
	case WM_KILLFOCUS:
		strip.hide();
		reset_absolute_mouse_position();
		application.cancel_release_chord();
		if (!application.window_owner((HWND)wparam)) application.release_input_session();
		return 0;
	case WM_ACTIVATEAPP:
		if (!wparam)
		{
			strip.hide();
			application.release_input_session();
		}
		return 0;
	case WM_CANCELMODE:
		strip.hide();
		application.release_input_session();
		return 0;
	case WM_CAPTURECHANGED:
		if (!application.mouse_absolute && application.capture_owner == this && (HWND)lparam != hwnd)
		{
			// Focus can still be changing between our windows. Reconcile after
			// that transition; never reacquire capture inside this notification.
			ClipCursor(nullptr);
			SetCursor(LoadCursor(nullptr, IDC_ARROW));
			PostMessage(hwnd, win32_reconcile_message, 0, 0);
		}
		return 0;
	case win32_reconcile_message:
		application.poll_input();
		return 0;
	case WM_DPICHANGED:
	case WM_DISPLAYCHANGE:
		if (window_transition) return 0;
		if (fullscreen)
			fit_fullscreen();
		else if (embedded())
			resize_window_to_guest();
		else if (!IsIconic(hwnd) && (msg == WM_DPICHANGED || !IsZoomed(hwnd)))
		{
			RECT bounds, client;
			if (msg == WM_DPICHANGED && lparam) bounds = *reinterpret_cast<const RECT*>(lparam);
			else if (!GetWindowRect(hwnd, &bounds)) return 0;
			// Keep exact guest pixels unless the user resized the console.
			SIZE fixed = {};
			if (!IsZoomed(hwnd) && GetClientRect(hwnd, &client) &&
				client.right == driven_width && client.bottom == driven_height)
			{
				const RECT frame = window_rect_for_client(driven_width, driven_height);
				fixed = { frame.right - frame.left, frame.bottom - frame.top };
			}
			win32_set_dpi_bounds(hwnd, bounds, fixed, application.video_fit == win32_fit::actual);
		}
		[[fallthrough]];
	case WM_DPICHANGED_AFTERPARENT:
	case win32_manager_host_moved:
	case WM_MOVE:
		if (window_transition) return 0;
		strip.hide();
		reset_absolute_mouse_position();
		application.claim_fullscreen_monitor(this);
		update_window_geometry(msg != WM_MOVE && msg != win32_manager_host_moved);
		return 0;
	case WM_HSCROLL:
	case WM_VSCROLL:
		if (!lparam && application.video_fit == win32_fit::actual)
			scroll_view(msg == WM_HSCROLL ? SB_HORZ : SB_VERT, LOWORD(wparam));
		return 0;
	case WM_SIZE:
		if (window_transition || updating_scrollbars) return 0;
		strip.hide();
		reset_absolute_mouse_position();
		if (fullscreen && wparam == SIZE_RESTORED) fit_fullscreen();
		if (wparam != SIZE_MINIMIZED) application.claim_fullscreen_monitor(this);
		// SIZE_RESTORED is also sent during manual resizing. Only apply a
		// guest size that was deferred while minimized or maximized.
		if (wparam == SIZE_RESTORED && pending_guest_resize)
			resize_window_to_guest();
		update_window_geometry();
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	case WM_SETCURSOR:
		if (!strip.popup && application.capture_owner == this && LOWORD(lparam) == HTCLIENT)
		{
			SetCursor(nullptr);
			return TRUE;
		}
		break;
	case WM_TIMER:
		if (wparam != win32_present_timer && wparam != win32_frame_timer) break;
		presenter.timer(wparam);
		return 0;
	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(hwnd, &ps);
		try { presenter.submit(hwnd, dc, snapshot(), application.video_fit, application.video_linear); }
		catch (...) { EndPaint(hwnd, &ps); throw; }
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_MOUSEMOVE:
		if (application.mouse_absolute && !mouse_tracking)
		{
			TRACKMOUSEEVENT tracking = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
			mouse_tracking = TrackMouseEvent(&tracking) != 0;
		}
		mouse_event(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0,
			GET_KEYSTATE_WPARAM(wparam), true);
		return 0;
	case WM_MOUSELEAVE:
		strip.hide();
		mouse_tracking = false;
		reset_absolute_mouse_position();
		return 0;
	case WM_LBUTTONUP:
	case WM_MBUTTONDOWN:
	case WM_MBUTTONUP:
	case WM_RBUTTONDOWN:
	case WM_RBUTTONUP:
		mouse_event(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0,
			GET_KEYSTATE_WPARAM(wparam));
		return 0;
	case WM_LBUTTONDOWN:
		if (application.capture_owner == this)
			mouse_event(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0, GET_KEYSTATE_WPARAM(wparam));
		else if (application.capture_on_click || application.capture_owner)
			application.set_mouse_capture(this);
		return 0;
	case WM_MOUSEWHEEL:
		if (application.capture_owner == this)
		{
			wheel_remainder += GET_WHEEL_DELTA_WPARAM(wparam);
			int steps = wheel_remainder / WHEEL_DELTA;
			wheel_remainder %= WHEEL_DELTA;
			POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
			ScreenToClient(hwnd, &pt);
			mouse_event(pt.x, pt.y, steps, GET_KEYSTATE_WPARAM(wparam));
		}
		else if (!application.capture_owner && application.video_fit == win32_fit::actual)
		{
			scroll_remainder += GET_WHEEL_DELTA_WPARAM(wparam);
			const int steps = scroll_remainder / WHEEL_DELTA;
			scroll_remainder %= WHEEL_DELTA;
			const int bar = GetWindowLongPtr(hwnd, GWL_STYLE) & WS_VSCROLL ? SB_VERT : SB_HORZ;
			if (steps) scroll_view(bar, steps > 0 ? SB_LINEUP : SB_LINEDOWN, std::abs(steps));
		}
		return 0;
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
	{
		const unsigned scan = HIWORD(lparam) & 0x1ff;
		const unsigned key = win32_host_hotkey_key(wparam, scan);
		const unsigned modifiers = application.keyboard_modifiers();
		if (application.has_keyboard() && application.hotkey_ctrl_alt_delete.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30)))
			{
				application.suppress_hotkey_keys(scan, modifiers);
				application.send_ctrl_alt_delete();
			}
			return 0;
		}
		if (application.hotkey_reset_window.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30)))
			{
				application.suppress_hotkey_keys(scan, modifiers, false);
				reset_window_size();
			}
			return 0;
		}
		if (application.scale_change_enable && application.hotkey_scale_up.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30))) application.suppress_hotkey_keys(scan, modifiers, false);
			adjust_window_scale(+1);
			return 0;
		}
		if (application.scale_change_enable && application.hotkey_scale_down.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30))) application.suppress_hotkey_keys(scan, modifiers, false);
			adjust_window_scale(-1);
			return 0;
		}
		if (application.hotkey_mouse_capture.matches(key, modifiers))
		{
			if (!(lparam & (1L << 30)))
			{
				application.suppress_hotkey_keys(scan, modifiers);
				application.set_mouse_capture(application.capture_owner ? nullptr : this);
			}
			return 0;
		}
		if (detached && !application.capture_owner && msg == WM_SYSKEYDOWN &&
			wparam == VK_F4 && (HIWORD(lparam) & KF_ALTDOWN))
			return DefWindowProcW(hwnd, msg, wparam, lparam);
		if (wparam == VK_RETURN && (HIWORD(lparam) & KF_ALTDOWN))
		{
			if (!(lparam & (1L << 30)))
			{
				application.suppress_fullscreen_key(scan);
				toggle_fullscreen();
			}
			return 0;
		}
		if (application.accepts_key_press(this, scan, (lparam & (1L << 30)) != 0))
			application.send_key(scan, false, win32_host_mapping_key(wparam, scan), (unsigned)wparam);
		return 0;
	}
	case WM_KEYUP:
	case WM_SYSKEYUP:
		application.send_key((HIWORD(lparam) & 0x1ff), true);
		return 0;
	case WM_CHAR:
	case WM_SYSCHAR:
	case WM_DEADCHAR:
	case WM_SYSDEADCHAR:
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK win32_window_proc(HWND hwnd, UINT msg,
	WPARAM wparam, LPARAM lparam)
{
	auto* owner = reinterpret_cast<bx_win32_gui_c*>(
		GetWindowLongPtr(hwnd, GWLP_USERDATA));
	if (msg == WM_NCCREATE)
	{
		owner = static_cast<bx_win32_gui_c*>(
			reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
		SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)owner);
	}
	if (!owner) return DefWindowProcW(hwnd, msg, wparam, lparam);
	try
	{
		if (msg == WM_NCCREATE)
		{
			owner->window = hwnd;
			owner->application.windows.emplace(hwnd, owner);
			owner->presenter.attach(hwnd, owner->application.video_renderer.c_str());
			return DefWindowProcW(hwnd, msg, wparam, lparam);
		}
		// The manager can destroy a child window before the display exits.
		if (msg == WM_DESTROY || msg == WM_NCDESTROY) owner->presenter.detach();
		if (msg == WM_NCDESTROY)
		{
			owner->application.windows.erase(hwnd);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
			owner->window = nullptr;
			return DefWindowProcW(hwnd, msg, wparam, lparam);
		}
		const LRESULT result = owner->window_event(hwnd, msg, wparam, lparam);
		if (msg == WM_INPUT) DefWindowProcW(hwnd, msg, wparam, lparam);
		return result;
	}
	catch (...)
	{
		// Never unwind through a native callback. A display worker rethrows the
		// first error through handle_events(), and main keeps serving shutdown.
		owner->application.record_callback_error();
		if (msg == WM_INPUT) DefWindowProcW(hwnd, msg, wparam, lparam);
		return msg == WM_NCCREATE ? FALSE : 0;
	}
}

void bx_win32_gui_c::exit_impl()
{
	if (retired) return;
	retired = true;
	// Releasing capture, closing dialogs and destroying the window can all repaint.
	presenter.detach();
	if (application.capture_owner == this) application.set_mouse_capture(nullptr);
	if (window)
	{
		if (application.media.parent() == window) application.media.close();
		if (GetFocus() == window) application.release_input_session();
		DestroyWindow(window);
	}
	pixels.reset();
	if (width || height) ++frame_revision;
	width = height = 0;
	thumbnail_filter = {};
}

void bx_win32_gui_c::exit()
{
	application.invoke([this] { exit_impl(); });
}

void win32_application::exit_displays()
{
	shutting_down = true;
	if (previous_execution_state)
	{
		SetThreadExecutionState(previous_execution_state | ES_CONTINUOUS);
		previous_execution_state = 0;
	}
	set_keyboard_capture(false);
	media.shutdown();
	for (const auto& display : displays) display->exit_impl();
	set_raw_mouse_target(nullptr);
	if (dispatcher) { DestroyWindow(dispatcher); dispatcher = nullptr; }
	manager_panel.reset();
	if (manager_stop) { CloseHandle(manager_stop); manager_stop = nullptr; }
	if (manager_process) { CloseHandle(manager_process); manager_process = nullptr; }
	managed_host = nullptr;
}

void bx_win32_gui_c::exit_application()
{
	application.invoke([this] { application.exit_displays(); });
}

#endif // _WIN32
