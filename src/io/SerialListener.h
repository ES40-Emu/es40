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

#ifndef ES40_SERIAL_LISTENER_H
#define ES40_SERIAL_LISTENER_H

#include "network/telnet.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

class CConfigurator;
class CSystem;

class SerialListener
{
public:
  explicit SerialListener(int number, const char* name = nullptr)
    : port_number(number), port_name(name ? name : "serial port #" + std::to_string(number)) {}
  ~SerialListener();
  void open(CConfigurator* config, const char* label, bool wait_default);
  bool service_connection();
  static constexpr int input_capacity = 1024 + 8;
  int read_input(unsigned char (&data)[input_capacity]);
  void check_break(CSystem& system);
  void write(const char* data, int size);
  void write_cstr(const char* text);
  void WaitForConnection();

protected:
  const int port_number;
  std::atomic<bool> StopThread{false};
  bool raw_mode = false;
  bool skip_telnet_setup = false;
  int listenPort = 0;

private:
  bool flush_output();
  void close_connection();
  int64_t connectSocket = INVALID_SOCKET;
  size_t tx_size = 0;
  static bool serial_io_retryable();
  int read_socket(unsigned char (&data)[input_capacity], int* break_offset = nullptr);
  int menu_byte(CSystem& system, bool wait_for_choice = false);
  void menu_prompt();
  bool menu_answer(CSystem& system, std::string& text, bool single_key);
  bool media_menu(CSystem& system);
  void close_sockets();
  void start_connection_action();
  bool accept_connection(int timeout_us);
  bool initialize_connection(int64_t connection);
  void queue_output(const char* data, size_t size);
  void flush_output_locked(int64_t connection);

  CConfigurator* listener_config = nullptr;
  const std::string port_name;
  const char* label = nullptr;
  std::vector<int64_t> listenSockets;
  std::vector<std::string> listenAddresses;
  std::mutex m_connection_mutex;
  std::array<char, 64 * 1024> tx_buffer;
  size_t tx_head = 0;
  bool tx_failed = false;
  bool connection_action_started = false;
  unsigned char iac_carry[8]{};
  int iac_carry_len = 0;
  bool in_subneg = false;
  bool break_menu_enabled = false;
  std::atomic<bool> break_pending{false};
  unsigned char menu_buffer[input_capacity];
  int menu_pos = 0;
  int menu_size = 0;
#if defined(_WIN32)
  bool winsock_started = false;
#endif
};

#endif
