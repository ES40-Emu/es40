/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2023-2026 by gdwnldsKSC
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

 /**
  * \file
  * Contains the code for the emulated Serial Port devices.
  *
  * $Id$
  *
  * X-1.51       Camiel Vanderhoeven                             03-JUN-2008
  *      Fixed misplaced semicolon.
  *
  * X-1.50       Camiel Vanderhoeven                             01-JUN-2008
  *      Error message if execution of 'action' fails on Windows.
  *
  * X-1.49       Camiel Vanderhoeven                             31-MAY-2008
  *      Changes to include parts of Poco.
  *
  * X-1.47       Camiel Vanderhoeven                             31-MAR-2008
  *      Compileable on OpenVMS.
  *
  * X-1.46       Camiel Vanderhoeven                             19-MAR-2008
  *      Initialize breakHit.
  *
  * X-1.45       Camiel Vanderhoeven                             13-MAR-2008
  *      Fixed FAILURE macro's for Unix.
  *
  * X-1.44       Camiel Vanderhoeven                             13-MAR-2008
  *      Formatting.
  *
  * X-1.42       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.41       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init(), start_threads() and stop_threads() functions.
  *
  * X-1.40       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.39       Camiel Vanderhoeven                             02-MAR-2008
  *      Natural way to specify large numeric values ("10M") in the config file.
  *
  * X-1.38       Brian Wheeler                                   29-FEB-2008
  *      Restart serial port connection if lost.
  *
  * X-1.37       Brian Wheeler                                   27-FEB-2008
  *      Avoid compiler warnings.
  *
  * X-1.36       Camiel Vanderhoeven                             06-JAN-2008
  *      Proper interrupt handling.
  *
  * X-1.35       Camiel Vanderhoeven                             02-JAN-2008
  *      Cleanup.
  *
  * X-1.34       Camiel Vanderhoeven                             30-DEC-2007
  *      Print file id on initialization.
  *
  * X-1.33       Camiel Vanderhoeven                             28-DEC-2007
  *      Throw exceptions rather than just exiting when errors occur.
  *
  * X-1.32       Camiel Vanderhoeven                             28-DEC-2007
  *      Keep the compiler happy.
  *
  * X-1.31       Camiel Vanderhoeven                             17-DEC-2007
  *      SaveState file format 2.1
  *
  * X-1.30       Camiel Vanderhoeven                             16-DEC-2007
  *      Added menu option to load state.
  *
  * X-1.29       Brian Wheeler                                   10-DEC-2007
  *      Better exec handling.
  *
  * X-1.28       Camiel Vanderhoeven                             10-DEC-2007
  *      Use configurator.
  *
  * X-1.27		Camiel Vanderhoeven								10-NOV-2007
  *	    Add possibility to save system state when not in debug mode.
  *
  * X-1.26		Camiel Vanderhoeven								09-NOV-2007
  *	    Drop LF when received; OpenVMS expects to receive a CR only on its
  *      console. This allows entering the password during the OpenVMS 8.3
  *      installation procedure.
  *
  * X-1.25       Camiel Vanderhoeven                             17-APR-2007
  *      Allow a telnet client program to be in a directory containing
  *      spaces on Windows ("c:\program files\putty\putty.exe")
  *
  * X-1.24       Camiel Vanderhoeven                             17-APR-2007
  *      Only include process.h on Windows.
  *
  * X-1.23       Camiel Vanderhoeven                             16-APR-2007
  *      Never start a telnet client when running as lockstep slave, because
  *      we want to receive a connection from the master instead.
  *
  * X-1.22       Camiel Vanderhoeven                             16-APR-2007
  *      Added possibility to start a Telnet client automatically.
  *
  * X-1.21       Camiel Vanderhoeven                             31-MAR-2007
  *      Added old changelog comments.
  *
  * X-1.20	    Camiel Vanderhoeven				                26-MAR-2007
  *	Unintentional CVS commit / version number increase.
  *
  * X-1.19	    Camiel Vanderhoeven				                27-FEB-2007
  *   a) Moved tons of defines to telnet.h
  *   b) When this emulator is the lockstep-master, connect to the slave's
  *	    serial port.
  *
  * X-1.18	    Camiel Vanderhoeven				                27-FEB-2007
  *	    Define socklen_t as unsigned int on OpenVMS.
  *
  * X-1.17	    Camiel Vanderhoeven				                27-FEB-2007
  *	    Add support for OpenVMS.
  *
  * X-1.16	    Camiel Vanderhoeven				                20-FEB-2007
  *	    Use small menu to determine what to do when a <BREAK> is received.
  *
  * X-1.15	    Camiel Vanderhoeven				                16-FEB-2007
  *	    Directly use the winsock functions, don't use the CTelnet class
  *	    any more. windows and Linux code are more alike now.
  *
  * X-1.14	    Brian Wheeler					                13-FEB-2007
  *	    Formatting.
  *
  * X-1.13	    Camiel Vanderhoeven				                12-FEB-2007
  *	    Added comments.
  *
  * X-1.12       Camiel Vanderhoeven                             9-FEB-2007
  *      Added comments.
  *
  * X-1.11	    Camiel Vanderhoeven				                9-FEB-2007
  *	    Enable eating of first characters (needed for now for WINDOWS).
  *
  * X-1.10	    Brian Wheeler					                7-FEB-2007
  *	    Disable eating of first characters. Treat Telnet commands properly
  *	    for Linux.
  *
  * X-1.9	    Camiel Vanderhoeven				                7-FEB-2007
  * 	    Calls to trace_dev now use the TRC_DEVx macro's.
  *
  * X-1.8	    Camiel Vanderhoeven				                3-FEB-2007
  *   a)	Restructure Linux/Windows code mixing to make more sense.
  *   b)	Eat first incoming characters (so we don't burden the SRM with
  *	    weird incoming characters.
  *
  * X-1.7	    Camiel Vanderhoeven				                3-FEB-2007
  * 	    No longer start PuTTy. We might just want to do something wild like
  *	    connecting from a different machine!
  *
  * X-1.6        Brian Wheeler                                   3-FEB-2007
  *      Formatting.
  *
  * X-1.5	    Brian Wheeler					                3-FEB-2007
  *	    Get the Telnet port number from the configuration file.
  *
  * X-1.4	    Brian Wheeler					                3-FEB-2007
  *	    Add support for Linux.
  *
  * X-1.3        Brian Wheeler                                   3-FEB-2007
  *      64-bit literals made compatible with Linux/GCC/glibc.
  *
  * X-1.2        Brian Wheeler                                   3-FEB-2007
  *      Includes are now case-correct (necessary on Linux)
  *
  * X-1.1        Camiel Vanderhoeven                             19-JAN-2007
  *      Initial version in CVS.
  *
  * \author Camiel Vanderhoeven
  **/

  // =============================================================================
  // Design:
  //
  //   socket --> recv() --> raw buf --> cook IAC --> staging buffer --> FIFO
  //                                                      |              |
  //                                                      |              v
  //                                                 every execute()   guest reads
  //                                                   (~20 ms)       via ReadMem
  //
  //   - recv() and IAC cooking happen every RECV_TICKS cycles (~200ms).
  //     Cooked data goes into the staging buffer.
  //   - drain_staging() runs every execute() cycle (~20ms) but only
  //     delivers one character when the guest has consumed the previous
  //     one (FIFO empty).  This self-clocks to the emulated CPU speed,
  //     matching how a real UART works — the next character doesn't
  //     arrive until the line shifts it in, and the CPU is always fast
  //     enough to read it before then.
  //   - If staging still has data, recv() is skipped — TCP provides
  //     backpressure at the OS level.
  // =============================================================================

#include "StdAfx.h"
#include "Serial.h"
#include "system/System.h"
#include "chipset/AliM1543C.h"

#include "network/lockstep.h"
#include <algorithm>
#include <chrono>
#if defined(__VMS)
#include <ioctl.h>
#elif !defined(_WIN32)
#include <sys/ioctl.h>
#endif

#define UART_BASE_CLOCK  1843200
#define CYCLE_TIME_MS    20

#define RECV_TICKS  10

int iCounter = 0;

#define FIFO_SIZE 1024

//#define DEBUG_SERIAL 1

/**
 * Constructor.
 **/
CSerial::CSerial(CConfigurator* cfg, CSystem* c, u16 number)
	: CSystemComponent(cfg, c), SerialListener(number), uart(Uart::Model::Legacy16550),
	terminal_config(cfg), irq_output([this](bool level) {
		if (isa_bridge)
			isa_bridge->pic_set_line(0, 4 - port_number, level);
	})
{
}

CSerial::CSerial(CConfigurator* cfg, CSystem* c, u16 number, std::function<void(bool)> irq)
	: CSystemComponent(cfg, c), SerialListener(number), uart(Uart::Model::VL16C450B),
	irq_output(std::move(irq))
{
}

void CSerial::configure_terminal(CConfigurator* cfg)
{
	if (terminal_config)
		FAILURE(Configuration, "Duplicate serial terminal configuration");
	terminal_config = cfg;
}

std::string CSerial::snapshot_identity() const
{
	auto identity = CSystemComponent::snapshot_identity();
	if (uart.is_vl16c450())
		identity += "/com" + std::to_string(port_number + 1);
	return identity;
}

const CSystemComponent* CSerial::memory_decode_owner() const noexcept
{
	return isa_bridge ? static_cast<const CSystemComponent*>(isa_bridge) : this;
}

bool CSerial::decodes_memory_access(int index, u64 address, int, bool) const noexcept
{
	if (!(index == 0 && address < 8))
		return false;
	if (!isa_bridge)
		return true;
	const u32 port = 0x3f8u - 0x100u * (u32)port_number + (u32)address;
	return isa_bridge->isa_io_decode(port) != CAliM1543C::IsaIoDecode::None;
}

bool CSerial::uses_subtractive_decode(int index, u64 address, int dsize,
	bool write) const noexcept
{
	if (!isa_bridge || !decodes_memory_access(index, address, dsize, write))
		return false;
	const u32 port = 0x3f8u - 0x100u * (u32)port_number + (u32)address;
	return isa_bridge->isa_io_decode(port) == CAliM1543C::IsaIoDecode::Subtractive;
}

/**
 * Initialize the Serial port device.
 **/
void CSerial::init()
{
	const bool onboard = uart.is_vl16c450();
	const bool host_disabled = terminal_config && terminal_config->get_bool_value("disabled");
	disabled = !onboard && host_disabled;
	null_attach = !terminal_config || host_disabled || terminal_config->get_bool_value("null_attach");
	if (!onboard)
		cSystem->RegisterMemory(this, 0, U64(0x00000801fc0003f8) - (0x100 * port_number), 8);

	if (disabled)
	{
		// The port is claimed, but scratchpad writes don't stick and MSR/LSR/IIR read 0xff.
		// KDCOM and SERIAL.SYS recognize the missing UART and skip further probing.
		printf("%s: disabled - guest will see no UART at this address.\n", devid_string);
		return;
	}

	if (null_attach)
	{
		// This bit-bucket UART discards guest TX and has no socket or BREAK menu.
		// The legacy 16550 needs no worker and keeps THRE/TSRE and CTS/DSR set.
		// Register reads, MCR.LOOP self-tests and TX-empty interrupts still work.
		printf("%s: COM%d has no host terminal.\n", devid_string, port_number + 1);
		return;
	}

	skip_telnet_setup = port_number == 1; // Only serial1 is the kgdb-default port, not SCC1-B.
	open(terminal_config, devid_string, !onboard);

#if defined(IDB) && defined(LS_MASTER)
	struct sockaddr_in  dest_addr;
	int                 result = -1;

	throughSocket = socket(AF_INET, SOCK_STREAM, 0);

	dest_addr.sin_family = AF_INET;
	dest_addr.sin_port = htons((u16)(listenPort + port_number));
	dest_addr.sin_addr.s_addr = inet_addr(ls_IP);

	printf("%s: Waiting to initiate remote connection to %s.\n", devid_string,
		ls_IP);

	while (result == -1)
	{
		result = connect(throughSocket, (struct sockaddr*)&dest_addr,
			sizeof(struct sockaddr));
	}
#endif
	printf("%s: $Id$\n",
		devid_string);
}

void CSerial::start_threads()
{
	char  buffer[5];
	if (disabled || (null_attach && !uart.is_vl16c450()))
		return;
	if (!myThread)
	{
		sprintf(buffer, "srl%d", port_number);
		myThread = new CThread(buffer);
		printf(" %s", myThread->getName().c_str());
		StopThread = false;
		myThread->start(*this);
	}
}

void CSerial::stop_threads()
{
	{
		std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
		StopThread = true;
		uart_wakeup.notify_all();
	}
	if (myThread)
	{
		printf(" %s", myThread->getName().c_str());
		myThread->join();
		delete myThread;
		myThread = 0;
	}
	prepare_snapshot();
}

void CSerial::prepare_snapshot()
{
	std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
	if (uart.is_vl16c450() && uart_sample != Clock::time_point{})
	{
		advance_uart(cSystem->device_access_time());
		publish_irq();
		uart_sample = {};
	}
}

/**
 * Destructor.
 **/
CSerial::~CSerial()
{
	if (myThread)
		stop_threads();
#if defined(IDB) && defined(LS_MASTER)
	if (throughSocket != INVALID_SOCKET)
	{
#if defined(_WIN32)
		closesocket(throughSocket);
#else
		close(throughSocket);
#endif
	}
#endif
}

u64 CSerial::ReadMem(int index, u64 address, int dsize)
{
	if (disabled)
		return 0xffu;  // missing-UART signature

	std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
	if (uart.is_vl16c450())
		advance_uart(cSystem->device_access_time());
	const bool had_data = uart.data_ready();
	const u8 value = uart.read((unsigned)address);
	if (address == 0 && !(uart.regs.lcr & 0x80))
	{
		if (had_data)
		{
			TRC_DEV4("Read character %02x (%c) on serial port %d\n", value, printable(value), port_number);
#if defined(DEBUG_SERIAL)
			printf("Read character %02x (%c) on serial port %d\n", value, printable(value), port_number);
#endif
		}
		else
		{
			TRC_DEV2("Read past FIFO on serial port %d\n", port_number);
#if defined(DEBUG_SERIAL)
			printf("Read past FIFO on serial port %d\n", port_number);
#endif
		}
	}
	publish_irq();
	return value;
}

void CSerial::WriteMem(int index, u64 address, int dsize, u64 data)
{
	if (disabled)
		return;

	std::unique_lock<std::recursive_mutex> lock(m_register_mutex);
	if (uart.is_vl16c450())
		advance_uart(cSystem->device_access_time());
	const u8 previous_mcr = uart.regs.mcr;
	const auto output = uart.write((unsigned)address, (u8)data);
	if (address == 0 && !(uart.regs.lcr & 0x80))
	{
		const u8 d = (u8)data;
		TRC_DEV4("Write character %02x (%c) on serial port %d\n", d, printable(d), port_number);
#if defined(DEBUG_SERIAL)
		printf("Write character %02x (%c) on serial port %d\n", d, printable(d), port_number);
#endif
	}
	if (!uart.is_vl16c450() && previous_mcr != uart.regs.mcr)
	{
		const u8 d = uart.regs.mcr;
		printf("SRL%d: MCR %02x -> %02x (LOOP=%d DTR=%d RTS=%d OUT1=%d OUT2=%d), MSR now %02x\n",
			port_number, previous_mcr, d, (d >> 4) & 1, d & 1, (d >> 1) & 1,
			(d >> 2) & 1, (d >> 3) & 1, uart.regs.msr);
	}
	publish_irq();
	if (uart.is_vl16c450() && uart.next_event_ns())
		uart_wakeup.notify_one();
	lock.unlock();  // Legacy THR writes can release the UART lock before sending.
	if (output)
		write((const char*)&*output, 1);
}

void CSerial::publish_irq(bool force)
{
	const bool level = uart.interrupt_pending();
	if (force || level != irq_level)
	{
		irq_level = level;
		irq_output(level);
	}
}

void CSerial::eval_interrupts()
{
	if (!disabled)
	{
		std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
		publish_irq(!uart.is_vl16c450());
	}
}

void CSerial::ResetPCI()
{
	if (uart.is_vl16c450())
	{
		std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
		uart.reset();
		uart_sample = {};
		uart_wakeup.notify_one();
		publish_irq(true);
	}
}

void CSerial::finalize_restore() noexcept
{
	if (!disabled)
	{
		std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
		publish_irq(true);
	}
}

void CSerial::write_cstr(const char* s)
{
	write(s, (int)strlen(s));
}

/**
 * receive  — Push data into the FIFO.  Returns number of bytes consumed.
 *            Stops when FIFO is full.
 **/

int CSerial::receive(const char* data, int dsize)
{
	std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
	int consumed = 0;

	while (consumed < dsize && uart.receive((u8)data[consumed]))
		consumed++;
	publish_irq();
	return consumed;
}

/**
 * drain_staging  — Move data from the staging buffer into the FIFO,
 *                  limited to max_bytes.  Compacts after partial drain.
 **/
void CSerial::drain_staging()
{
	if (uart.is_vl16c450() || stageLen == 0)
		return;

	std::lock_guard<std::recursive_mutex> lock(m_register_mutex);

	// Only deliver when the guest has consumed the previous character.
	// This self-clocks to the emulated CPU speed, just like a real
	// UART where the next character doesn't arrive until the baud
	// rate shifts it in — and the CPU is always fast enough to read
	// it before then.
	if (uart.data_ready())
		return;  // previous character not yet read

	// Deliver exactly one character
	receive(stageBuf, 1);
	stageLen--;
	if (stageLen > 0)
		memmove(stageBuf, stageBuf + 1, stageLen);
}


/**
 * Thread entry point.
 **/
void CSerial::run()
{
	if (disabled)
		return;
	try
	{
		if (uart.is_vl16c450())
		{
			run_onboard();
			return;
		}
		for (;;)
		{
			if (StopThread)
				return;
			execute();
			CThread::sleep(20);
		}
	}

	catch (CException& e)
	{
		printf("Exception in Serial thread: %s.\n", e.displayText().c_str());

		// Let the thread die...
	}
}

void CSerial::advance_uart(Clock::time_point now)
{
	if (now <= uart_sample)
		return;
	if (uart_sample != Clock::time_point{} && uart.next_event_ns())
	{
		const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - uart_sample);
		const auto output = uart.advance(elapsed.count());
		if (output.size)
			write((const char*)output.bytes, output.size);
	}
	uart_sample = now;
}

void CSerial::stage_uart_input(const char* data, int size)
{
	std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
	advance_uart(Clock::now());
	uart.stage_input(data, size);
	publish_irq();
	uart_wakeup.notify_one();
}

void CSerial::run_onboard()
{
	std::unique_lock<std::recursive_mutex> lock(m_register_mutex);
	auto next_poll = Clock::now();
	while (!StopThread)
	{
		const auto now = Clock::now();
		advance_uart(now);
		publish_irq();
		if (!null_attach && now >= next_poll)
		{
			next_poll = now + std::chrono::milliseconds(CYCLE_TIME_MS);
			lock.unlock();
			execute();
			lock.lock();
			continue;
		}
		auto wake = null_attach ? (Clock::time_point::max)() : next_poll;
		if (uart.next_event_ns())
			wake = (std::min)(wake, now + std::chrono::ceil<Clock::duration>(std::chrono::nanoseconds(uart.next_event_ns())));
		if (wake == (Clock::time_point::max)())
			uart_wakeup.wait(lock);
		else
			uart_wakeup.wait_until(lock, wake);
	}
}

/**
 * Check if threads are still running.
 *
 * Enter serial port menu if <break> was received.
 **/
void CSerial::check_state()
{
	if (disabled || (null_attach && !uart.is_vl16c450()))
		return;
	if (breakHit)
		serial_menu();

	if (myThread && !myThread->isRunning())
		FAILURE(Thread, "Serial thread has died");
}

void CSerial::serial_menu()
{
	fd_set          readset;
	fd_set          writeset;
	unsigned char   buffer[FIFO_SIZE + 1];
	int             size;
	struct timeval  tv;
	bool            exitLoop = false;
	bool            waitForChoice = false;

	cSystem->stop_threads();
	auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);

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
	while (!exitLoop)
	{
		// The worker is stopped; the menu must drain its own output.
		if (connectSocket == INVALID_SOCKET || !flush_output())
		{
			close_connection();
			printf("%%SRL-W-DISCONNECT: Serial menu connection unavailable. Continuing emulation.\n");
			break;
		}
		const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
			deadline - std::chrono::steady_clock::now()).count();
		if (!waitForChoice && remaining <= 0)
		{
			write_cstr("%SRL-I-TIMEOUT: no timely answer received. Continuing emulation.\r\n");
			break;
		}
		FD_ZERO(&readset);
		FD_ZERO(&writeset);
		FD_SET(connectSocket, &readset);
		if (tx_size != 0)
			FD_SET(connectSocket, &writeset);
		tv.tv_sec = waitForChoice ? 0 : (long)(remaining / 1000000);
		tv.tv_usec = waitForChoice ? 0 : (long)(remaining % 1000000);
#if defined(_WIN32)
		int ready = select(0, &readset, &writeset, NULL,
#else
		int ready = select((int)connectSocket + 1, &readset, &writeset, NULL,
#endif
			waitForChoice ? NULL : &tv);
		if (ready < 0)
		{
			if (serial_io_retryable())
				continue;
			close_connection();
			printf("%%SRL-W-DISCONNECT: Serial menu connection failed. Continuing emulation.\n");
			break;
		}
		if (ready == 0 || !FD_ISSET(connectSocket, &readset))
			continue;

#if defined(_WIN32) || defined(__VMS)
		size = recv(connectSocket, (char*)buffer, FIFO_SIZE, 0);
#else
		size = read(connectSocket, &buffer, FIFO_SIZE);
#endif
		if (size < 0 && serial_io_retryable())
			continue;
		if (size <= 0)
		{
			close_connection();
			printf("%%SRL-W-DISCONNECT: Serial menu connection closed or failed. Continuing emulation.\n");
			break;
		}
		deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		switch (buffer[0])
		{
		case '0':
			write_cstr("%SRL-I-CONTINUE: continuing emulation.\r\n");
			exitLoop = true;
			break;

		case '1':
			write_cstr("%SRL-I-EXIT: exiting emulation gracefully.\r\n");
			FAILURE(Graceful, "Graceful exit");
			break;

		case '2':
			write_cstr("%SRL-I-ABORT: aborting emulation.\r\n");
			FAILURE(Abort, "Aborting");
			break;

		case '3':
			write_cstr("%SRL-I-SAVESTATE: Saving state to autosave.axp.\r\n");
			try
			{
				cSystem->SaveState("autosave.axp");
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
			if (!cSystem->RestoreState("autosave.axp"))
				write_cstr("%SRL-W-LOADSTATE: Restore skipped; current state is unchanged.\r\n");
			write_cstr("%SRL-I-CONTINUE: continuing emulation.\r\n");
			exitLoop = true;
			break;

		case '5':
			write_cstr("%SRL-I-SAVESTATE: Saving state to autosave.axp.\r\n");
			try
			{
				cSystem->SaveState("autosave.axp");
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

		default:
			write_cstr("%SRL-W-INVALID: Not a valid answer.\r\n");
			break;
		}
	}

	breakHit = false;
	cSystem->start_threads();
}

// ---------------------------------------------------------------------------
// execute  — Main loop body, called every ~20ms from the serial thread.
// ---------------------------------------------------------------------------
void CSerial::execute()
{
	if (!service_connection())
	{
		stageLen = serial_cycles = 0;
		eval_interrupts();
		return;
	}
	drain_staging();
	if (++serial_cycles >= RECV_TICKS)
	{
		serial_cycles = 0;
		{
			std::lock_guard<std::recursive_mutex> lock(m_register_mutex);
			if (stageLen > 0 || (uart.is_vl16c450() && uart.input_staged()))
			{
				publish_irq();
				return;
			}
		}
		unsigned char input[input_capacity];
		bool got_break = false;
		const int size = read_input(input, got_break);
		if (got_break)
			breakHit = true;
		if (size && uart.is_vl16c450())
			stage_uart_input((const char*)input, size);
		else if (size && raw_mode)
		{
			// Raw legacy UART traffic bypasses staging for windbg/kgdb.
			const int delivered = receive((const char*)input, size);
			if (delivered != size)
				printf("%%SRL-W-RAWFULL: raw_mode FIFO full on port %d, dropped %d byte(s)\n", port_number, size - delivered);
		}
		else if (size)
		{
			static_assert(input_capacity <= STAGE_SIZE);
			memcpy(stageBuf, input, size);
			stageLen = size;
		}
	}
	eval_interrupts();
}

static u32  srl_magic1 = 0x5A15A15A;
static u32  srl_magic2 = 0x1A51A51A;

/**
 * Save state to a Virtual Machine State file.
 **/
int CSerial::SaveState(FILE* f)
{
	const SSrl_state state{uart.regs, serial_cycles, uart.queue, port_number, uart.thre_pending};
	const u8 routing = u8(uart.tx.loopback) | (u8(uart.tx.suppress) << 1);
	const long ss = sizeof(state) + (uart.is_vl16c450() ? 2 * sizeof(u64) + 2 : 0);
	if (!fwrite(&srl_magic1, sizeof(u32), 1, f) || !fwrite(&ss, sizeof(long), 1, f)
		|| !fwrite(&state, sizeof(state), 1, f))
		return -1;
	if (uart.is_vl16c450() && (!fwrite(&uart.tx.remaining_ns, sizeof(u64), 1, f)
		|| !fwrite(&uart.tx.shift, 1, 1, f) || !fwrite(&routing, 1, 1, f)
		|| !fwrite(&uart.rx_remaining_ns, sizeof(u64), 1, f)))
		return -1;
	if (!fwrite(&srl_magic2, sizeof(u32), 1, f))
		return -1;
	printf("%s: %d bytes saved.\n", devid_string, (int)ss);
	return 0;
}

/**
 * Restore state from a Virtual Machine State file.
 **/
int CSerial::RestoreState(FILE* f)
{
	SSrl_state state{};
	long    ss;
	u32     m1;
	u32     m2;
	size_t  r;

	r = fread(&m1, sizeof(u32), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (m1 != srl_magic1)
	{
		printf("%s: MAGIC 1 does not match!\n", devid_string);
		return -1;
	}

	r = fread(&ss, sizeof(long), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (ss != sizeof(state) + (uart.is_vl16c450() ? 2 * sizeof(u64) + 2 : 0))
	{
		printf("%s: STRUCT SIZE does not match!\n", devid_string);
		return -1;
	}

	r = fread(&state, sizeof(state), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	Uart::Transmitter tx{};
	u64 rx_remaining_ns = 0;
	if (uart.is_vl16c450())
	{
		u8 routing;
		if (!fread(&tx.remaining_ns, sizeof(u64), 1, f) || !fread(&tx.shift, 1, 1, f)
			|| !fread(&routing, 1, 1, f) || !fread(&rx_remaining_ns, sizeof(u64), 1, f)
			|| routing > 3 || tx.remaining_ns > 10000000000ULL || rx_remaining_ns > 10000000000ULL)
			return -1;
		tx.loopback = (routing & 1) != 0;
		tx.suppress = (routing & 2) != 0;
	}
	r = fread(&m2, sizeof(u32), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (m2 != srl_magic2)
	{
		printf("%s: MAGIC 1 does not match!\n", devid_string);
		return -1;
	}

	const unsigned queue_limit = sizeof(state.queue.bytes) - (uart.is_vl16c450() ? 0 : 1);
	if (state.iNumber != port_number || (unsigned)state.queue.read > queue_limit
		|| (unsigned)state.queue.write > queue_limit)
		return -1;
	if (uart.is_vl16c450() && (state.queue.read > state.queue.write
		|| (rx_remaining_ns && state.queue.read == state.queue.write)))
		return -1;
	uart.regs = state.regs;
	uart.queue = state.queue;
	uart.thre_pending = state.thre_pending != 0;
	uart.tx = tx;
	uart.rx_remaining_ns = rx_remaining_ns;
	uart_sample = {};
	serial_cycles = state.serial_cycles;
	printf("%s: %d bytes restored.\n", devid_string, (int)ss);
	return 0;
}
