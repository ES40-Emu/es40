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
#include "SerialListenAddress.h"
#include "config/Configurator.h"
#include "gui/gui.h"
#include "network/lockstep.h"
#include <algorithm>
#if defined(__VMS)
#include <ioctl.h>
#elif !defined(_WIN32)
#include <sys/ioctl.h>
#endif

SerialListener::~SerialListener()
{
	close_sockets();
}

void SerialListener::open(CConfigurator* config, const char* name, bool wait_default)
{
	listener_config = config;
	label = name;
	raw_mode = config->get_bool_value("raw_mode");
	break_menu_enabled = !raw_mode && config->get_bool_value("break_menu", true);
	const bool wait_for_connection = config->get_bool_value("wait_for_connection", wait_default);
	listenPort = (int)config->get_num_value("port", false, 8000 + port_number);

	std::vector<std::string> configured_addresses;
	std::string address_error;
	if (!serial_parse_listen_addresses(config->get_text_value("listen_address", ""),
		configured_addresses, address_error))
		FAILURE(Configuration, std::string(label) + ": listen_address: " + address_error);

	addrinfo* address = NULL;
	try
	{
#if defined(_WIN32)
		WSADATA wsa;
		const int startup_error = WSAStartup(MAKEWORD(2, 2), &wsa);
		if (startup_error != 0)
			FAILURE_3(Configuration, "%s: serial port %d WSAStartup failed (error %d)",
				label, listenPort, startup_error);
		winsock_started = true;
#endif
		const bool all_ipv4 = std::find(configured_addresses.begin(), configured_addresses.end(),
			"0.0.0.0") != configured_addresses.end();
		const bool all_ipv6 = std::find(configured_addresses.begin(), configured_addresses.end(),
			"::") != configured_addresses.end();
		const std::string port = std::to_string(listenPort);
		listenSockets.reserve(configured_addresses.size());
		listenAddresses.reserve(configured_addresses.size());
		for (const std::string& host : configured_addresses)
		{
			const bool ipv6 = host.find(':') != std::string::npos;
			if ((ipv6 && all_ipv6 && host != "::") || (!ipv6 && all_ipv4 && host != "0.0.0.0"))
				continue;
#if defined(_WIN32)
			if (listenSockets.size() == FD_SETSIZE)
				FAILURE(Configuration, "Too many serial listen addresses");
#endif
			addrinfo hints = {};
			hints.ai_family = AF_UNSPEC;
			hints.ai_socktype = SOCK_STREAM;
			hints.ai_protocol = IPPROTO_TCP;
			hints.ai_flags = AI_NUMERICHOST;
			const int error = getaddrinfo(host.c_str(), port.c_str(), &hints, &address);
			if (error != 0)
				FAILURE(Configuration, std::string(label) + ": cannot resolve serial address " +
					host + " (error " + std::to_string(error) + ")");

			const auto listener_failure = [this, &host](const char* operation)
			{
#if defined(_WIN32)
				const int error = WSAGetLastError();
				char text[256] = {};
				FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
					NULL, error, 0, text, sizeof(text), NULL);
				text[strcspn(text, "\r\n")] = '\0';
#else
				const int error = errno;
				const char* text = strerror(error);
#endif
				FAILURE(Configuration, std::string(label) + ": serial address " + host +
					" port " + std::to_string(listenPort) + " " + operation + " failed: " + text +
					" (error " + std::to_string(error) + ")");
			};
			const int64_t listener = socket(address->ai_family, SOCK_STREAM, IPPROTO_TCP);
			if (listener == INVALID_SOCKET)
				listener_failure("socket");
			listenSockets.push_back(listener);
			listenAddresses.push_back(host);
#if !defined(_WIN32)
			if (listener >= FD_SETSIZE)
				FAILURE(Configuration, "Serial listener exceeds FD_SETSIZE");
#endif
#if defined(_WIN32)
			u_long nonblocking = 1;
			if (ioctlsocket(listener, FIONBIO, &nonblocking) != 0)
#else
			int nonblocking = 1;
			if (ioctl(listener, FIONBIO, &nonblocking) != 0)
#endif
				listener_failure("nonblocking mode");
			int optval = 1;
#if defined(_WIN32)
			const int reuse_option = SO_EXCLUSIVEADDRUSE;
#else
			const int reuse_option = SO_REUSEADDR;
#endif
			if (setsockopt(listener, SOL_SOCKET, reuse_option, (char*)&optval, sizeof(optval)) != 0)
				listener_failure("setsockopt");
			if (address->ai_family == AF_INET6 &&
				setsockopt(listener, IPPROTO_IPV6, IPV6_V6ONLY, (char*)&optval, sizeof(optval)) != 0)
				listener_failure("setsockopt(IPV6_V6ONLY)");
			if (bind(listener, address->ai_addr, (socklen_t)address->ai_addrlen) != 0)
				listener_failure("bind");
			if (listen(listener, 8) != 0)
				listener_failure("listen");
			freeaddrinfo(address);
			address = NULL;
			printf("%s: Listening on [%s]:%d.\n", label, host.c_str(), listenPort);
		}
		if (bx_gui && !listenAddresses.empty())
			bx_gui->serial_listening(listenAddresses.front(), listenPort, raw_mode);
		if (wait_for_connection)
		{
			printf("%s: Waiting for connection on port %d.\n", label, listenPort);
			WaitForConnection();
		}
		else
		{
			start_connection_action();
			printf("%s: Continuing without a client on port %d; disconnected output is discarded.\n",
				label, listenPort);
		}
	}
	catch (...)
	{
		if (address)
			freeaddrinfo(address);
		close_sockets();
		throw;
	}

}

void SerialListener::close_connection()
{
	std::lock_guard<std::mutex> lock(m_connection_mutex);
	tx_head = tx_size = 0;
	tx_failed = false;
	if (connectSocket == INVALID_SOCKET)
		return;
#if defined(_WIN32)
	closesocket(connectSocket);
#else
	close(connectSocket);
#endif
	connectSocket = INVALID_SOCKET;
	connection_action_started = false;
}

void SerialListener::close_sockets()
{
	close_connection();
	for (int64_t listener : listenSockets)
	{
#if defined(_WIN32)
		closesocket(listener);
#else
		close(listener);
#endif
	}
	listenSockets.clear();
	listenAddresses.clear();
#if defined(_WIN32)
	if (winsock_started)
	{
		WSACleanup();
		winsock_started = false;
	}
#endif
}

bool SerialListener::serial_io_retryable()
{
#if defined(_WIN32)
	const int error = WSAGetLastError();
	return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
	return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

// Caller holds m_connection_mutex. Overflow ends this client's session.
void SerialListener::queue_output(const char* data, size_t size)
{
	if (tx_failed)
		return;
	if (size > tx_buffer.size() - tx_size)
	{
		tx_failed = true;
		return;
	}
	const size_t tail = (tx_head + tx_size) % tx_buffer.size();
	const size_t first = (std::min)(size, tx_buffer.size() - tail);
	memcpy(tx_buffer.data() + tail, data, first);
	memcpy(tx_buffer.data(), data + first, size - first);
	tx_size += size;
}

// Nonblocking, with at most two sends per call. Caller holds the TX lock.
void SerialListener::flush_output_locked(int64_t connection)
{
	if (connection == INVALID_SOCKET || tx_failed)
		return;
	for (int attempt = 0; attempt < 2 && tx_size != 0; ++attempt)
	{
		int flags = 0;
#if defined(MSG_NOSIGNAL)
		flags |= MSG_NOSIGNAL;
#endif
		const size_t size = (std::min)(tx_size, tx_buffer.size() - tx_head);
		const int sent = send(connection, tx_buffer.data() + tx_head, (int)size, flags);
		if (sent < 0)
		{
			if (!serial_io_retryable())
				tx_failed = true;
			return;
		}
		if (sent == 0)
		{
			tx_failed = true;
			return;
		}
		tx_head = (tx_head + sent) % tx_buffer.size();
		tx_size -= sent;
	}
}

bool SerialListener::flush_output()
{
	std::lock_guard<std::mutex> lock(m_connection_mutex);
	flush_output_locked(connectSocket);
	return !tx_failed;
}

void SerialListener::write(const char* s, int dsize)
{
	if (dsize <= 0)
		return;
	std::lock_guard<std::mutex> lock(m_connection_mutex);
	if (connectSocket == INVALID_SOCKET || tx_failed)
		return;
	flush_output_locked(connectSocket);
	queue_output(s, (size_t)dsize);
	flush_output_locked(connectSocket);
}

void SerialListener::write_cstr(const char* text)
{
	write(text, (int)strlen(text));
}

bool SerialListener::service_connection()
{
	if (break_pending)
		return true;
	if (!flush_output())
	{
		printf("%%SRL-W-DISCONNECT: Serial output failed or queue full on %s.\n", port_name.c_str());
		close_connection();
	}
	// Poll for clients without suspending UART processing.
	if (connectSocket == INVALID_SOCKET)
	{
		start_connection_action();
		accept_connection(0);
		return false;
	}
	return true;
}

int SerialListener::read_input(unsigned char (&data)[input_capacity])
{
	if (break_pending)
		return 0;
	int offset = -1;
	const int size = read_socket(data, &offset);
	if (offset < 0)
		return size;

	menu_pos = 0;
	menu_size = size - offset;
	memcpy(menu_buffer, data + offset, menu_size);
	break_pending = true;
	return offset;
}

int SerialListener::read_socket(unsigned char (&data)[input_capacity], int* break_offset)
{
	unsigned char raw[input_capacity];
	unsigned char* recv_buf = raw + iac_carry_len;

#if defined(_WIN32) || defined(__VMS)
	int size = recv(connectSocket, (char*)recv_buf, 1024, 0);
#else
	int size = read(connectSocket, recv_buf, 1024);
#endif

	if (size < 0 && serial_io_retryable())
	{
		return 0;
	}
	extern int  got_sigint;
	if (size <= 0 && !got_sigint)
	{
		printf("%%SRL-W-DISCONNECT: Write socket closed on other end for %s.\n", port_name.c_str());
		printf("-SRL-I-WAITFOR: Waiting for a new connection on port %d.\n",
			listenPort);
		close_connection();
		return 0;
	}

	if (size <= 0)
	{
		return 0;
	}

	// Prepend carryover from partial telnet sequence
	if (iac_carry_len > 0)
	{
		memcpy(raw, iac_carry, iac_carry_len);
		size += iac_carry_len;
		iac_carry_len = 0;
	}

	if (raw_mode)
	{
		memcpy(data, raw, size);
		return size;
	}
	unsigned char* b = raw;
	unsigned char* c = data;
	unsigned char* end = raw + size;

	while (b < end)
	{
		// ----- Subnegotiation scan (SB ... IAC SE) -----
		if (in_subneg)
		{
			while (b < end)
			{
				if (*b == IAC)
				{
					if (b + 1 >= end)
					{
						iac_carry[0] = IAC;
						iac_carry_len = 1;
						b = end;
						break;
					}
					if (*(b + 1) == SE)
					{
						b += 2;
						in_subneg = false;
						break;
					}
					else if (*(b + 1) == IAC)
					{
						b += 2;
					}
					else
					{
						b += 2;
					}
				}
				else
				{
					b++;
				}
			}
			continue;
		}

		// ----- Telnet IAC with bounds-safe lookahead -----
		if (*b == IAC)
		{
			ssize_t remaining = end - b;

			if (remaining < 2)
			{
				iac_carry[0] = IAC;
				iac_carry_len = 1;
				b = end;
				break;
			}

			unsigned char cmd = *(b + 1);

			if (cmd == IAC)
			{
				*c++ = 0xFF;
				b += 2;
				continue;
			}
			else if (cmd >= WILL && cmd <= DONT)
			{
				if (remaining < 3)
				{
					for (ssize_t i = 0; i < remaining; i++)
						iac_carry[i] = b[i];
					iac_carry_len = (int)remaining;
					b = end;
					break;
				}
				b += 3;
				continue;
			}
			else if (cmd == SB)
			{
				in_subneg = true;
				b += 2;
				continue;
			}
			else if (cmd == BREAK)
			{
				if (break_menu_enabled && break_offset && *break_offset < 0)
					*break_offset = int(c - data);
				b += 2;
				continue;
			}
			else if (cmd == AYT)
			{
				b += 2;
				continue;
			}
			else
			{
				b += 2;
				continue;
			}
		}

		// ----- Normal data byte -----
		*c = *b;
		c++;
		b++;
	}

	return int(c - data);
}

void SerialListener::WaitForConnection()
{
	// Only startup waits; preserve any existing connection.
	if (listenSockets.empty())
		return;
	while (!StopThread && connectSocket == INVALID_SOCKET)
	{
		if (bx_gui) bx_gui->startup_wait(listenPort);
		start_connection_action();
		accept_connection(100000);
	}
	// Stop may have arrived while accept_connection was returning a client.
	if (bx_gui) bx_gui->startup_wait(-1);
}

void SerialListener::start_connection_action()
{
	if (connection_action_started || StopThread || listenSockets.empty())
		return;
	connection_action_started = true;
#if !defined(LS_SLAVE)
	char                s[1000];
	char* nargv = s;
	int                 i = 0;
	char                s2[200];
	char* argv[20];

	strncpy(s, listener_config->get_text_value("action", ""), 999);
	s[999] = '\0';

	//printf("%s: Specified : %s\n",label,s);
	if (strcmp(s, ""))
	{

		// spawn external program (telnet client)...
		while (*nargv)
		{
			argv[i] = nargv;
			if (nargv[0] == '\"')
				nargv = strchr(nargv + 1, '\"');
			if (nargv)
				nargv = strchr(nargv, ' ');
			if (!nargv)
				break;
			*nargv++ = '\0';
			i++;
			argv[i] = NULL;
		}

		argv[i + 1] = NULL;
		strcpy(s2, argv[0]);
		nargv = s2;
		if (nargv[0] == '\"')
		{
			nargv++;
			*(strchr(nargv, '\"')) = '\0';
		}

		//printf("%s: Starting %s\n", label,nargv);
#if defined(_WIN32)
		if (_spawnvp(_P_NOWAIT, nargv, argv) < 0)
			FAILURE_1(Runtime, "Exec of '%s' has failed.\n", argv[0]);
#elif !defined(__VMS)
		pid_t child;
		int   status;
		if (!(child = fork()))
		{
			execvp(argv[0], argv);
			FAILURE_1(Runtime, "Exec of '%s' failed.\n", argv[0]);
		}
		else
		{
			sleep(1); // give it a chance to start up.
			waitpid(child, &status, WNOHANG); // reap it, if needed.
			if (kill(child, 0) < 0)
			{ // uh oh, no kiddo.
				FAILURE_1(Runtime, "Exec of '%s' has failed.\n", argv[0]);
			}
		}
#endif
	}
#endif
}

bool SerialListener::accept_connection(int timeout_us)
{
	if (connectSocket != INVALID_SOCKET)
		return true;
	if (listenSockets.empty() || StopThread)
		return false;
	fd_set          readset;
	struct timeval  tv;
	FD_ZERO(&readset);
#if !defined(_WIN32)
	int highest_socket = 0;
#endif
	for (int64_t listener : listenSockets)
	{
		FD_SET(listener, &readset);
#if !defined(_WIN32)
		if (listener > highest_socket)
			highest_socket = (int)listener;
#endif
	}
	tv.tv_sec = 0;
	tv.tv_usec = timeout_us;
#if defined(_WIN32)
	const int ready = select(0, &readset, NULL, NULL, &tv);
#else
	const int ready = select(highest_socket + 1, &readset, NULL, NULL, &tv);
#endif
	if (ready < 0)
	{
#if defined(_WIN32)
		const int error = WSAGetLastError();
		if (error == WSAEINTR)
#else
		const int error = errno;
		if (error == EINTR)
#endif
			return false;
		FAILURE_2(Runtime, "%s: serial listener select failed (error %d)", label, error);
	}
	if (ready == 0 || StopThread)
		return false;
	for (size_t i = 0; i < listenSockets.size(); ++i)
	{
		if (!FD_ISSET(listenSockets[i], &readset))
			continue;
		const int64_t connection = accept(listenSockets[i], NULL, NULL);
		if (connection == INVALID_SOCKET)
		{
#if defined(_WIN32)
			const int error = WSAGetLastError();
			if (error == WSAEINTR || error == WSAEWOULDBLOCK ||
				error == WSAECONNRESET || error == WSAECONNABORTED)
				continue;
#else
			const int error = errno;
			if (error == EINTR || error == EAGAIN || error == EWOULDBLOCK || error == ECONNABORTED)
				continue;
#if defined(__linux__)
			if (error == ENETDOWN || error == EPROTO || error == ENOPROTOOPT ||
				error == EHOSTDOWN || error == ENONET || error == EHOSTUNREACH ||
				error == EOPNOTSUPP || error == ENETUNREACH)
				continue;
#endif
#endif
			FAILURE(Runtime, std::string(label) + ": serial address " + listenAddresses[i] +
				" accept failed (error " + std::to_string(error) + ")");
		}
		// Queue telnet setup ahead of guest TX before publishing the socket.
		const auto close_pending = [connection]()
		{
#if defined(_WIN32)
			closesocket(connection);
#else
			close(connection);
#endif
		};
		try
		{
#if !defined(_WIN32)
			if (connection >= FD_SETSIZE)
				FAILURE(Runtime, "Accepted serial socket exceeds FD_SETSIZE");
#endif
#if defined(_WIN32)
			u_long nonblocking = 1;
			const int mode_error = ioctlsocket(connection, FIONBIO, &nonblocking);
#else
			int nonblocking = 1;
			const int mode_error = ioctl(connection, FIONBIO, &nonblocking);
#endif
			if (mode_error != 0)
				FAILURE(Runtime, "Cannot set nonblocking mode on serial connection");
#if defined(SO_NOSIGPIPE)
			const int no_sigpipe = 1;
			if (setsockopt(connection, SOL_SOCKET, SO_NOSIGPIPE,
				(const char*)&no_sigpipe, sizeof(no_sigpipe)) != 0)
				FAILURE(Runtime, "Cannot disable SIGPIPE on serial connection");
#endif
			std::lock_guard<std::mutex> lock(m_connection_mutex);
			if (StopThread || !initialize_connection(connection))
			{
				close_pending();
				continue;
			}
			iac_carry_len = 0;
			in_subneg = false;
			connectSocket = connection;
			return true;
		}
		catch (...)
		{
			close_pending();
			throw;
		}
	}
	return false;
}

bool SerialListener::initialize_connection(int64_t connection)
{
	tx_head = tx_size = 0;
	tx_failed = false;
	if (!skip_telnet_setup && !raw_mode)
	{
		// Use explicit lengths: TELOPT_BINARY is zero.
		const unsigned char options[] = {
			IAC, DO, TELOPT_ECHO, IAC, DO, TELOPT_NAWS, IAC, DO, TELOPT_LFLOW,
			IAC, WILL, TELOPT_ECHO, IAC, WILL, TELOPT_SGA,
			IAC, DO, TELOPT_BINARY, IAC, WILL, TELOPT_BINARY
		};
		char banner[100];
		snprintf(banner, sizeof(banner), "This is %s on ES40-Emu DEC Alpha Virtualization Platform\r\n", port_name.c_str());
		queue_output((const char*)options, sizeof(options));
		queue_output(banner, strlen(banner));
		flush_output_locked(connection);
	}
	return !tx_failed;
}
