/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2023, 2026 by gdwnldsKSC
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * Although this is not required, the author would appreciate being notified of,
 * and receiving any modifications you may make to the source code that might serve
 * the general public.
 *
 */

#include "StdAfx.h"
#include "SerialListener.h"
#include "storage/DiskFile.h"
#include "system/System.h"
#include <charconv>
#include <chrono>
#include <filesystem>

int SerialListener::menu_byte(CSystem& system, bool wait_for_choice)
{
	extern int got_sigint;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	while (!got_sigint && !system.IsShutdownRequested())
	{
		// The worker is stopped; the menu must drain its own output.
		if (connectSocket == INVALID_SOCKET || !flush_output())
			break;
		if (menu_pos < menu_size)
			return menu_buffer[menu_pos++];
		if (!wait_for_choice && std::chrono::steady_clock::now() >= deadline)
		{
			write_cstr("%SRL-I-TIMEOUT: no timely answer received. Continuing emulation.\r\n");
			return -1;
		}

		fd_set readset, writeset;
		FD_ZERO(&readset);
		FD_ZERO(&writeset);
		FD_SET(connectSocket, &readset);
		if (tx_size != 0)
			FD_SET(connectSocket, &writeset);
		struct timeval timeout = { 0, 250000 };
#if defined(_WIN32)
		int ready = select(0, &readset, &writeset, NULL, &timeout);
#else
		int ready = select((int)connectSocket + 1, &readset, &writeset, NULL, &timeout);
#endif
		if (ready < 0)
		{
			if (serial_io_retryable())
				continue;
			break;
		}
		if (ready && FD_ISSET(connectSocket, &readset))
		{
			menu_pos = 0;
			menu_size = read_socket(menu_buffer);
		}
	}
	close_connection();
	return -1;
}

void SerialListener::menu_prompt()
{
	write_cstr("\r\n<BREAK> received. What do you want to do?\r\n");
	write_cstr("     0. Continue\r\n");
#if defined(IDB)
	write_cstr("     1. End run\r\n");
#else
	write_cstr("     1. Exit emulator gracefully\r\n");
	write_cstr("     2. Abort emulator (no changes saved)\r\n");
	write_cstr("     3. Save state to autosave.axp and continue\r\n");
	write_cstr("     4. Load state from autosave.axp and continue\r\n");
	write_cstr("     5. Save state to autosave.axp and exit\r\n");
#endif
	write_cstr("     6. Manage removable media\r\n");
}

bool SerialListener::menu_answer(CSystem& system, std::string& text, bool single_key)
{
	text.clear();
	bool invalid = false;
	for (;;)
	{
		const int key = menu_byte(system);
		if (key < 0)
			return false;
		if (key == '\r' || key == '\n' || key == '\0')
		{
			if (invalid || !text.empty())
				break;
			continue;
		}
		if (invalid)
			continue;
		if (key == '\b' || key == 127)
		{
			if (!text.empty())
			{
				text.pop_back();
				write_cstr("\b \b");
			}
			continue;
		}
		if (key < 32 || key == 255 || text.size() >= 4096)
		{
			invalid = true;
			text.clear();
			if (single_key)
				break;
			continue;
		}
		text.push_back((char)key);
		write(&text.back(), 1);
		if (single_key)
			break;
	}
	write_cstr("\r\n");
	return true;
}

bool SerialListener::media_menu(CSystem& system)
{
	const auto devices = disk_file_removable_media();
	if (devices.empty())
	{
		write_cstr("\r\nNo removable drives configured.\r\n");
		return false;
	}
	write_cstr("\r\nRemovable media:\r\n");
	for (size_t index = 0; index < devices.size(); ++index)
	{
		const auto& drive = devices[index];
		std::string line = std::to_string(index + 1) + ". " + drive->label() + "  " + drive->mounted_image_name();
		for (char& ch : line)
			if ((unsigned char)ch < 32 || ch == 127 || (unsigned char)ch == 255)
				ch = '?';
		write_cstr(line.c_str());
		write_cstr(drive->media_locked() ? " [locked]\r\n" : "\r\n");
	}
	write_cstr("0. Return\r\nSelect drive: ");
	std::string answer;
	if (!menu_answer(system, answer, devices.size() < 10))
		return true;
	if (answer == "0")
		return false;
	size_t index = 0;
	const auto number = std::from_chars(answer.data(), answer.data() + answer.size(), index);
	if (number.ec != std::errc() || number.ptr != answer.data() + answer.size() || !index || index > devices.size())
	{
		write_cstr("Invalid drive.\r\n");
		return false;
	}
	const auto& drive = devices[index - 1];
	if (drive->media_locked() || drive->has_pending_actions())
	{
		write_cstr("Drive is locked or a change is pending.\r\n");
		return false;
	}
	write_cstr("1. Insert image\r\n2. Eject image\r\n0. Return\r\nSelect action: ");
	if (!menu_answer(system, answer, true))
		return true;
	if (answer == "0")
		return false;
	bool queued = false;
	if (answer == "1")
	{
		write_cstr("Absolute host image path (0 to cancel): ");
		if (!menu_answer(system, answer, false))
			return true;
		if (answer == "0")
			return false;
		std::filesystem::path image(answer);
		std::error_code error;
		if (!image.is_absolute() || !std::filesystem::is_regular_file(image, error))
		{
			write_cstr("Enter the absolute path of an existing image file.\r\n");
			return false;
		}
		queued = drive->request_image_change(image.make_preferred().string().c_str());
	}
	else if (answer == "2")
		queued = drive->request_eject();
	else
	{
		write_cstr("Invalid action.\r\n");
		return false;
	}
	write_cstr(queued ? "Media change queued. Continuing emulation.\r\n" : "Cannot queue media change.\r\n");
	return queued;
}

void SerialListener::check_break(CSystem& system)
{
	if (!break_pending)
		return;

	system.stop_threads();
	bool waitForChoice = false;
	bool exitLoop = false;
	menu_prompt();
	while (!exitLoop)
	{
		const int choice = menu_byte(system, waitForChoice);
		if (choice < 0)
			break;
		switch (choice)
		{
		case '\r':
		case '\n':
		case '\0':
			continue;
		case '0':
			write_cstr("%SRL-I-CONTINUE: continuing emulation.\r\n");
			exitLoop = true;
			break;

		case '1':
			write_cstr("%SRL-I-EXIT: exiting emulation gracefully.\r\n");
			FAILURE(Graceful, "Graceful exit");
			break;

#if !defined(IDB)
		case '2':
			write_cstr("%SRL-I-ABORT: aborting emulation.\r\n");
			FAILURE(Abort, "Aborting");
			break;

		case '3':
			write_cstr("%SRL-I-SAVESTATE: Saving state to autosave.axp.\r\n");
			try
			{
				system.SaveState("autosave.axp");
			}
			catch (const CException& e)
			{
				// Saving does not replace live guest state, so a failed write can safely resume.
				write_cstr("%SRL-E-SAVESTATE: Could not save state: ");
				write_cstr(e.displayText().c_str());
				write_cstr("\r\n");
			}
			write_cstr("%SRL-I-CONTINUE: continuing emulation.\r\n");
			exitLoop = true;
			break;

		case '4':
			write_cstr("%SRL-I-LOADSTATE: Loading state from autosave.axp.\r\n");
			if (!system.RestoreState("autosave.axp"))
				write_cstr("%SRL-W-LOADSTATE: Restore skipped; current state is unchanged.\r\n");
			write_cstr("%SRL-I-CONTINUE: continuing emulation.\r\n");
			exitLoop = true;
			break;

		case '5':
			write_cstr("%SRL-I-SAVESTATE: Saving state to autosave.axp.\r\n");
			try
			{
				system.SaveState("autosave.axp");
			}
			catch (const CException& e)
			{
				write_cstr("%SRL-E-SAVESTATE: Could not save state: ");
				write_cstr(e.displayText().c_str());
				write_cstr("\r\n%SRL-I-STOPPED: Emulation remains stopped. Choose 5 to retry, 0 to continue, or 1 to exit.\r\n");
				waitForChoice = true;
				break;
			}
			write_cstr("%SRL-I-EXIT: State saved; exiting emulation gracefully.\r\n");
			FAILURE(Graceful, "Graceful exit");
			break;

#endif
		case '6':
			if (waitForChoice)
				write_cstr("Media management unavailable.\r\n");
			else if (media_menu(system))
				exitLoop = true;
			else
				menu_prompt();
			break;

		default:
			write_cstr("%SRL-W-INVALID: Not a valid answer.\r\n");
			break;
		}
	}

	break_pending = false;
	system.start_threads();
}
