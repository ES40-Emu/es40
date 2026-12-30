/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2023, 2025-2026 by gdwnldsKSC
 * Copyright (C) 2026 by Cacodemon345
 * Copyright (C) 2026 by BlueRain-debug
 * Copyright (C) 2026 by WNT50
 * Copyright (C) 2026 by Jan-Benedict Glaw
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
  * Configuration file creator.
  *
  * $Id$
  *
  * X-1.7        Camiel Vanderhoeven                             29-APR-2008
  *      Added floppy configuration.
  *
  * X-1.6        Camiel Vanderhoeven                             29-MAR-2008
  *      Replaced SDL with sdl.
  *
  * X-1.5        Camiel Vanderhoeven                             29-MAR-2008
  *      Fix VGA console value.
  *
  * X-1.4        Camiel Vanderhoeven                             29-MAR-2008
  *      Fill in NIC section.
  *
  * X-1.3        Camiel Vanderhoeven                             28-MAR-2008
  *      Fixed CD-ROM question behaviour.
  *
  * X-1.2        Camiel Vanderhoeven                             28-MAR-2008
  *      Properly capitalized "StdAfx.h".
  *
  * X-1.1        Camiel Vanderhoeven                             28-MAR-2008
  *      File created.
  **/

#include "StdAfx.h"
#include "banner.h"
#include "ISASlot.h"
#include "io/SerialListenAddress.h"
#include "gui/win32_hotkey.h"

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
#include <windows.h>
#include <mmsystem.h>
#endif

  // C++ includes
#include <string>
#include <vector>
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <memory>
#include <set>

#if defined(HAVE_PCAP)
#ifdef _WIN32
#include "network/Npcap.h"
#include <winsock.h>
typedef int          bpf_int32;
typedef unsigned int bpf_u_int32;

/*
 * The instruction data structure.
 */
struct bpf_insn {
    unsigned short code;
    unsigned char  jt;
    unsigned char  jf;
    bpf_u_int32    k;
};

/*
 * Structure for "pcap_compile()", "pcap_setfilter()", etc..
 */
struct bpf_program {
    unsigned int     bf_len;
    struct bpf_insn *bf_insns;
};

typedef struct pcap_if pcap_if_t;

#    define PCAP_ERRBUF_SIZE 256

struct pcap_pkthdr {
    struct timeval ts;
    bpf_u_int32    caplen;
    bpf_u_int32    len;
};

struct pcap_if {
    struct pcap_if *next;
    char           *name;
    char           *description;
    void           *addresses;
    bpf_u_int32     flags;
};

struct pcap_send_queue {
    unsigned int maxlen; /* Maximum size of the queue, in bytes. This
             variable contains the size of the buffer field. */
    unsigned int len;    /* Current size of the queue, in bytes. */
    char *buffer; /* Buffer containing the packets to be sent. */
};

typedef struct pcap_send_queue pcap_send_queue;

typedef void (*pcap_handler)(unsigned char *user, const struct pcap_pkthdr *h, const unsigned char *bytes);

typedef struct pcap pcap_t;
typedef struct pcap_dumper pcap_dumper_t;
typedef struct pcap_if pcap_if_t;
typedef struct pcap_addr pcap_addr_t;

/* Pointers to the real functions. */
static const char *(*f_pcap_lib_version)(void);
static int (*f_pcap_findalldevs)(pcap_if_t **, char *);
static void (*f_pcap_freealldevs)(pcap_if_t *);
static pcap_t* (*f_pcap_open_live)(const char *, int, int, int, char *);
static int (*f_pcap_compile)(void *, void *, const char *, int, bpf_u_int32);
static int (*f_pcap_setfilter)(void *, void *);
static const unsigned char
    *(*f_pcap_next)(void *, void *);
static int (*f_pcap_sendpacket)(void *, const unsigned char *, int);
static void (*f_pcap_close)(void *);
static int (*f_pcap_setnonblock)(void *, int, char *);
static int (*f_pcap_set_immediate_mode)(void *, int);
static int (*f_pcap_set_promisc)(void *, int);
static int (*f_pcap_set_snaplen)(void *, int);
static int (*f_pcap_dispatch)(void *, int, pcap_handler callback, unsigned char *user);
static void *(*f_pcap_create)(const char *, char *);
static int (*f_pcap_activate)(void *);
static void *(*f_pcap_geterr)(void *);
static pcap_t* (*f_pcap_open)(const char *source, int snaplen, int flags, int read_timeout, struct pcap_rmtauth *auth, char *errbuf);
static int (*f_pcap_next_ex)(pcap_t *, struct pcap_pkthdr **, const unsigned char **);
#else
#include <pcap.h>
#endif
#endif

using namespace std;

// Question classes

#include "Question.h"
#include "FreeTextQuestion.h"
#include "NumberQuestion.h"
#include "MultipleChoiceQuestion.h"
#include "ShrinkingChoiceQuestion.h"

struct GUIHotkeyPrompt
{
	const char* config_name;
	const char* description;
	const char* default_binding;
	bool modifiers_only = false;
};

#ifdef _WIN32
static string ask_midi_output()
{
	MultipleChoiceQuestion midi_q;
	midi_q.setQuestion("Which MIDI output device should the MPU-401 use (? lists devices)?");
	midi_q.addAnswer("default", "0", "Host MIDI output 0");
	midi_q.setDefault("default");
	const UINT count = midiOutGetNumDevs();
	for (UINT i = 0; i < count; ++i)
	{
		MIDIOUTCAPSA caps{};
		if (midiOutGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR)
			midi_q.addAnswer(to_string(i), to_string(i), caps.szPname);
	}
	return midi_q.ask();
}
#endif

static void add_isa_cards(ostream& os)
{
	MultipleChoiceQuestion card_q;
	card_q.setQuestion("Which ISA card would you like to add?");
	card_q.setDefault("none");
	card_q.addAnswer("none", "", "Finish adding ISA cards");
	card_q.addAnswer("wss", "wss", "Windows Sound System");
#ifdef _WIN32
	card_q.addAnswer("mpu401", "mpu401", "MPU-401 MIDI interface");
#endif

	set<unsigned> slots;
	vector<IsaIoPorts> ports;
	while (!card_q.ask().empty())
	{
		const string type = card_q.getAnswer();
		const IsaIoPorts defaults = type == "mpu401" ? mpu401_io_ports : wss_io_ports;
		unsigned slot = 1, bus;
		while (slots.count(slot)) ++slot;
		FreeTextQuestion slot_q;
		slot_q.setQuestion("Which logical slot on ISA bus 0 should the card use?");
		slot_q.setDefault(to_string(slot));
		while (!parse_isa_slot("isa0." + slot_q.ask(), bus, slot) || slots.count(slot))
			cout << "Enter an unused decimal slot number.\n";

		FreeTextQuestion port_q;
		port_q.setQuestion("Which base I/O port should the card use?");
		port_q.setDefault(type == "mpu401" ? "0x330" : "0x530");
		uint16_t port;
		for (;;)
		{
			const string value = port_q.ask();
			if (!parse_isa_io_port(value.c_str(), defaults, port))
				cout << "Enter a decimal or 0x-prefixed address with room for " << defaults.count << " ports.\n";
			else if (any_of(ports.begin(), ports.end(), [&](IsaIoPorts other) { return isa_io_ports_overlap({port, defaults.count}, other); }))
				cout << "Those ports overlap another ISA card's I/O range.\n";
			else break;
		}
		slots.insert(slot);
		ports.push_back({port, defaults.count});
		os << "  isa0." << slot << " = " << type << "\n  {\n    io_port = " << port_q.getAnswer() << ";\n";
#ifdef _WIN32
		if (type == "mpu401") os << "    midi_out = " << ask_midi_output() << ";\n";
#endif
		os << "  }\n\n";
	}
}

static string trim_answer(const string& value)
{
	size_t first = value.find_first_not_of(" \t\r\n");
	if (first == string::npos)
		return "";
	size_t last = value.find_last_not_of(" \t\r\n");
	return value.substr(first, last - first + 1);
}

static string ask_hotkey_override(const GUIHotkeyPrompt& prompt)
{
	FreeTextQuestion hotkey_q;
	hotkey_q.setQuestion(string(prompt.description) + " hotkey override "
		"(runtime default " + prompt.default_binding +
		"; Enter keeps default; 'none' disables)");
	hotkey_q.setExplanation(prompt.modifiers_only ?
		"Use at least two different modifiers from Ctrl, Alt, Shift and GUI. "
		"Press them together, then release them without using another key." :
		"Enter a modifier-first key combination such as Ctrl+F8 or "
		"Command+Shift+M, without surrounding quotes. Press Enter to use the "
		"runtime default, or enter 'none' to disable this keyboard binding. "
		"Each effective binding must be unique.");

	for (;;)
	{
		string answer = trim_answer(hotkey_q.ask());
		unsigned modifiers;
		if (prompt.modifiers_only && !answer.empty() && !parse_win32_release_chord(answer, modifiers))
		{
			cout << "\nUse two or more different modifiers, such as Ctrl+Alt, or none.\n\n";
			continue;
		}
		if (answer.find('"') == string::npos)
			return answer;

		cout << "\nA hotkey override cannot contain a double quote.\n\n";
	}
}

/**
 * Add disks for a controller to the configuration file.
 *
 * \param disk_q: A ShrinkingChoiceQuestion that contains
 *                all allowed disk names for this controller,
 *                and a special answer "none" with a value
 *                of "".
 * \param os:     Output stream for the configuration file.
 **/
void add_disks(ShrinkingChoiceQuestion* disk_q, ostream* os, bool floppy = false)
{
	/* Loop until there are no more disks to be added.
	 */
	for (;;)
	{
		/* If disk_q has only one answer left, this is the
		 * "none" answer. This controller can contain no
		 * more disks.
		 */
		if (disk_q->countAnswers() == 1)
			break;

		/* If the answer value is "", the answer "none"
		 * was given. Stop adding disks to this controller.
		 */
		if (disk_q->ask() == "")
			break;

		/* Find out if this should be using:
		 *   - a disk image file
		 *   - a raw device
		 *   - a RAM DISK
		 */
		MultipleChoiceQuestion type_q;
		type_q.setQuestion("How should " + disk_q->getAnswer() + " be emulated?");
		type_q.setDefault("file");
		type_q.setExplanation("Disks can be emulated in several ways.");
		type_q.addAnswer("file", "file", "The disk uses a disk image on the host system's disk.");
		type_q.addAnswer("device", "device", "The disk uses one of the host system's raw disks.");
		type_q.addAnswer("ramdisk", "ramdisk", "The disk stores it's data in RAM. Volatile.");

		*os << "    " << disk_q->getAnswer() << " = " << type_q.ask() << "\n";
		*os << "    {\n";

		MultipleChoiceQuestion cdrom_q;
		if (type_q.getAnswer() == "file" || type_q.getAnswer() == "device")
		{
			/* For a file or device, we need to know what
			 * file or device to use.
			 */
			FreeTextQuestion img_q;
			img_q.setQuestion("What " + type_q.getAnswer() + " should " + disk_q->getAnswer() + " use?");
			img_q.setExplanation("Enter the path to the " + type_q.getAnswer() + " to use for this disk.");
			*os << "      " << type_q.getAnswer() << " = \"" << img_q.ask() << "\";\n";

			/* We need to know whether to emulate this as
			 * a cd-rom, or as a hard-disk.
			 */
			cdrom_q.setQuestion("Should " + disk_q->getAnswer() + " be a disk or a cd-rom device?");
			cdrom_q.setExplanation("Do you want the OS to see this " + type_q.getAnswer() + " as a hard-disk, or as a cd-rom?");
			cdrom_q.addAnswer("disk", "false", "Hard-disk");
			cdrom_q.addAnswer("cd-rom", "true", "CD-ROM drive");
			cdrom_q.setDefault("disk");
			if (floppy)
			{
				cdrom_q.setAnswer("false");
				*os << "      cdrom = " << "false" << ";\n";
			}
			else
				*os << "      cdrom = " << cdrom_q.ask() << ";\n";
		}

		std::string disk_image_format = "auto";
		if (type_q.getAnswer() == "file" && cdrom_q.getAnswer() != "true" && !floppy)
		{
			MultipleChoiceQuestion format_q;
			format_q.setQuestion("What format is this disk image?");
			format_q.setExplanation("Detect an existing image from its header, or choose an explicit format.");
			format_q.addAnswer("auto", "auto", "Detect from the image header; unrecognized files are raw (the default)");
			format_q.addAnswer("raw", "raw", "Raw disk image");
			format_q.addAnswer("qcow2", "qcow2", "QCOW2 disk image");
			format_q.setDefault("auto");
			format_q.explain();
			disk_image_format = format_q.ask();
			*os << "      format = \"" << disk_image_format << "\";\n";
		}

		if (type_q.getAnswer() == "file" && cdrom_q.getAnswer() != "true")
		{
			/* For a file, we need to know whether to create
			 * it when it doesn't exist or not.
			 */
			MultipleChoiceQuestion create_q;
			create_q.setQuestion("If the file doesn't exist, do you want us to create it?");
			create_q.setExplanation("The file will be created the first time the emulator runs.");
			create_q.addAnswer("no", "no", "Don't create this file");
			create_q.addAnswer("yes", "yes", "Create this file");
			create_q.setDefault("yes");
			create_q.ask();
			if (create_q.getAnswer() == "yes")
			{
				if (!floppy)
				{
					MultipleChoiceQuestion create_format_q;
					create_format_q.setQuestion("What format should a new disk image use?");
					create_format_q.setExplanation("This applies only when the file is missing. It must match an explicit image format override; existing files are unchanged.");
					create_format_q.addAnswer("raw", "raw", "Raw disk image");
					create_format_q.addAnswer("qcow2", "qcow2", "QCOW2 disk image");
					create_format_q.setDefault(disk_image_format == "auto" ? "raw" : disk_image_format);
					create_format_q.explain();
					*os << "      autocreate_format = \"" << create_format_q.ask() << "\";\n";
				}
				/* If we should create the file, we need to
				 * know it's size.
				 */
				MultipleChoiceQuestion unit_q;
				unit_q.setQuestion("What unit do you want to use to specify the disk size?");
				unit_q.setExplanation("This is needed to create the file if it doesn't exist.");
				unit_q.addAnswer("KB", "K", "Kilobytes");
				unit_q.addAnswer("MB", "M", "Megabytes");
				unit_q.addAnswer("GB", "G", "Gigabytes");
				unit_q.setDefault("MB");
				unit_q.ask();
				NumberQuestion size_q;
				size_q.setQuestion("How many " + unit_q.getAnswer() + "Bytes should the disk be?");
				size_q.setExplanation("This is needed to create the file if it doesn't exist.");
				size_q.setRange(1, 1024);
				size_q.setDefault("10");
				size_q.ask();
				*os << "      autocreate_size = \"" << size_q.getAnswer() << unit_q.getAnswer() << "\";\n";
			}
		}

		if (type_q.getAnswer() == "ramdisk")
		{
			cdrom_q.setQuestion("Should " + disk_q->getAnswer() + " be a disk or a read-only in-memory cd-rom device?");
			cdrom_q.setExplanation("Do you want the OS to see this " + type_q.getAnswer() + " as a hard-disk, or as a read-only in-memory cd-rom?");
			cdrom_q.addAnswer("disk", "false", "Hard-disk");
			cdrom_q.addAnswer("cd-rom", "true", "CD-ROM drive");
			cdrom_q.setDefault("disk");
			if (floppy)
			{
				cdrom_q.setAnswer("false");
				*os << "      cdrom = " << "false" << ";\n";
			}
			else
				*os << "      cdrom = " << cdrom_q.ask() << ";\n";
			if (cdrom_q.getAnswer() == "cd-rom" || cdrom_q.getAnswer() == "true")
			{
				FreeTextQuestion img_q;
				img_q.setQuestion("What file should " + disk_q->getAnswer() + " use?");
				img_q.setExplanation("Enter the path to the file to use for this disk.");
				*os << "      " << "file = \"" << img_q.ask() << "\";\n";
			}
			else
			{
				/* For a RAM DISK, we need to know what
				 * size it should be.
				 */
				MultipleChoiceQuestion unit_q;
				unit_q.setQuestion("What unit do you want to use to specify the disk size?");
				unit_q.setExplanation("This is needed to create the RAMDISK.");
				unit_q.addAnswer("KB", "K", "Kilobytes");
				unit_q.addAnswer("MB", "M", "Megabytes");
				unit_q.addAnswer("GB", "G", "Gigabytes");
				unit_q.setDefault("MB");
				unit_q.ask();
				NumberQuestion size_q;
				size_q.setQuestion("How many " + unit_q.getAnswer() + "Bytes should the disk be?");
				size_q.setExplanation("This is needed to create the RAMDISK.");
				size_q.setRange(1, 1024);
				size_q.setDefault("10");
				size_q.ask();
				*os << "      size = \"" << size_q.getAnswer() << unit_q.getAnswer() << "\";\n";
			}
		}

		/* We also need to know whether this is a
		 * writeable or a read-only device.
		 */
		MultipleChoiceQuestion ro_q;
		ro_q.setQuestion("Should " + disk_q->getAnswer() + " be a read-only disk?");
		ro_q.setExplanation("You might want to write-protect this disk.");
		ro_q.addAnswer("no", "false", "writeable");
		ro_q.addAnswer("yes", "true", "read-only");
		ro_q.setDefault("no");

		if (cdrom_q.getAnswer() == "true")
		{
			/* CD-ROMs are always read-only.
			 */
			ro_q.setAnswer("true");
		}
		else if (type_q.getAnswer() == "ramdisk")
		{
			/* Read-only RAM DISKs don't make any sense.
			 */
			ro_q.setAnswer("false");
		}
		else
		{
			/* Otherwise, ask.
			 */
			ro_q.ask();
		}
		*os << "      read_only = " << ro_q.getAnswer() << ";\n";

		MultipleChoiceQuestion offline_q;
		offline_q.setQuestion("Should " + disk_q->getAnswer() + " start offline (failed)?");
		offline_q.setExplanation("An offline drive remains attached and identifiable, but reports not ready and rejects disk I/O.");
		offline_q.addAnswer("no", "false", "Normal disk operation");
		offline_q.addAnswer("yes", "true", "Inject a disk failure");
		offline_q.setDefault("no");
		if (offline_q.ask() == "true")
			*os << "      offline = true;\n";

		/* The user can define a custom model
		 * number for the device.
		 */
		FreeTextQuestion ft_q;
		ft_q.setQuestion("Would you like to set a disk model number?");
		ft_q.setExplanation("Leave blank to choose the default.");
		if (ft_q.ask() != "")
			*os << "      model_number = \"" << ft_q.getAnswer() << "\";\n";

		/* The user can define a custom revision
		 * number for the device.
		 */
		ft_q.setQuestion("Would you like to set a revision number?");
		if (ft_q.ask() != "")
			*os << "      rev_number = \"" << ft_q.getAnswer() << "\";\n";

		/* The user can define a custom serial
		 * number for the device.
		 */
		ft_q.setQuestion("Would you like to set a serial number?");
		if (ft_q.ask() != "")
			*os << "      serial_number = \"" << ft_q.getAnswer() << "\";\n";

		*os << "    }\n\n";
	}
}

/**
 * Main program entry point.
 **/
int main(int argc, char* argv[])
{
#if defined(_WIN32) && defined(HAVE_PCAP)
	{
		string error;
		auto libhandle = load_npcap(error);
		if (!libhandle) {
			fprintf(stderr, "es40-cfg: %s\n", error.c_str());
			return -1;
		}
		f_pcap_lib_version = (const char *(*)())GetProcAddress(libhandle, "pcap_lib_version");
		f_pcap_findalldevs = (int (*)(pcap_if_t **, char *))GetProcAddress(libhandle, "pcap_findalldevs");
		f_pcap_freealldevs = (void (*)(pcap_if_t *))GetProcAddress(libhandle, "pcap_freealldevs");
		f_pcap_open_live   = (pcap_t *(*)(const char *, int, int, int, char *))GetProcAddress(libhandle, "pcap_open_live");
		f_pcap_open   = (pcap_t* (*)(const char *, int , int , int , pcap_rmtauth *, char *))GetProcAddress(libhandle, "pcap_open");
		f_pcap_compile = (int (*)(void *, void *, const char *, int, bpf_u_int32))GetProcAddress(libhandle, "pcap_compile");
		f_pcap_setfilter = (int (*)(void *, void *))GetProcAddress(libhandle, "pcap_setfilter");
		f_pcap_next = (const unsigned char *(*)(void *, void *))GetProcAddress(libhandle, "pcap_next");
		f_pcap_sendpacket = (int (*)(void *, const unsigned char *, int))GetProcAddress(libhandle, "pcap_sendpacket");
		f_pcap_close = (void (*)(void *))GetProcAddress(libhandle, "pcap_close");
		f_pcap_setnonblock = (int (*)(void *, int, char *))GetProcAddress(libhandle, "pcap_setnonblock");
		f_pcap_set_immediate_mode = (int (*)(void *, int))GetProcAddress(libhandle, "pcap_set_immediate_mode");
		f_pcap_set_promisc = (int (*)(void *, int))GetProcAddress(libhandle, "pcap_set_promisc");
		f_pcap_set_snaplen = (int (*)(void *, int))GetProcAddress(libhandle, "pcap_set_snaplen");
		f_pcap_dispatch = (int (*)(void *, int, pcap_handler callback, unsigned char *user))GetProcAddress(libhandle, "pcap_dispatch");
		f_pcap_create = (void * (*)(const char *, char *))GetProcAddress(libhandle, "pcap_create");
		f_pcap_geterr = (void *(*)(void *))GetProcAddress(libhandle, "pcap_geterr");
		f_pcap_next_ex = (int (*)(pcap *, pcap_pkthdr **, const unsigned char **))GetProcAddress(libhandle, "pcap_next_ex");

		#define pcap_findalldevs f_pcap_findalldevs
		#define pcap_freealldevs f_pcap_freealldevs
		#define pcap_open f_pcap_open
		#define pcap_sendpacket f_pcap_sendpacket
		#define pcap_close f_pcap_close
		#define pcap_setnonblock f_pcap_setnonblock
		#define pcap_setfilter f_pcap_setfilter
		#define pcap_compile f_pcap_compile
		#define pcap_geterr f_pcap_geterr
		#define pcap_next_ex f_pcap_next_ex

		#define PCAP_ERROR -1
		#define PCAP_OPENFLAG_PROMISCUOUS 0x00000001
		#define PCAP_OPENFLAG_NOCAPTURE_LOCAL 0x00000008
	}
#endif
	print_es40_banner("ES40-Emu DEC Alpha Virtualization Platform configuration utility");

	/* Explanation
	 */
	printf("We are now going to set up an initial configuration file for the Emulator.\n");
	printf("This file will be saved as es40.cfg in the current directory.\n\n");
	printf("For more detailed information to the current question, answer '?'.\n");
	
	/* Check if es40.cfg already exists.
	 */
	ifstream check_file("es40.cfg");
	if (check_file.is_open())
	{
		check_file.close();
		MultipleChoiceQuestion overwrite_q;
		overwrite_q.setQuestion("The file es40.cfg already exists. Do you want to overwrite it?");
		overwrite_q.setExplanation("If you answer 'no', the program will exit without overwriting the existing file.");
		overwrite_q.addAnswer("no", "no", "Keep the existing file and exit.");
		overwrite_q.addAnswer("yes", "yes", "Overwrite the existing configuration file.");
		overwrite_q.setDefault("no");
		
		if (overwrite_q.ask() == "no")
		{
			printf("Exiting without changing es40.cfg.\n");
			return 0;
		}
	}
	
	/* Open es40.cfg for writing.
	 */
	filebuf fb;
	fb.open("es40.cfg", ios::out);
	ostream os(&fb);

	/* **************************** *
	 * GUI Choice                   *
	 * **************************** */

	MultipleChoiceQuestion gui_q;

	gui_q.setQuestion("Which display backend do you want to use?");
	gui_q.setExplanation("Choose 'null' to run graphics without a window. Set framebuffer.path in sys0 to export the framebuffer.");
	gui_q.setDefault("null");
	gui_q.addAnswer("null", "null", "Headless graphics output without a GUI.");

#if defined(HAVE_SDL)
	gui_q.addAnswer("SDL", "sdl", "Simple Directmedia Layer. Preferred GUI mechanism.");
#endif
#if defined(HAVE_X11)
	gui_q.addAnswer("X11", "X11", "Unix X-Windows GUI support.");
#endif
#if defined(_WIN32)
	gui_q.addAnswer("win32", "win32", "Windows 32 GUI support.");
#endif

	if (gui_q.countAnswers() == 1)
	{
		// Only the null backend is available.
		cout << "\nUsing the headless display backend.\n";
		gui_q.setAnswer("null");
	}
	else
	{
		/* Ask what GUI to use?
		 */
		gui_q.ask();
	}

	if (gui_q.getAnswer() == "null")
	{
		os << "gui = null\n{\n}\n\n";
	}
	else if (gui_q.getAnswer() != "")
	{
		const bool win32_gui = gui_q.getAnswer() == "win32";
		const bool x11_gui = gui_q.getAnswer() == "X11";
		const char* gui_label = win32_gui ? "Win32" : (x11_gui ? "X11" : "SDL");
		/* Yes, we have a GUI.
		 */
		os << "gui = " << gui_q.getAnswer() << "\n";
		os << "{\n";

		MultipleChoiceQuestion keyboard_mapping_q;
		keyboard_mapping_q.setQuestion("Use a keyboard mapping file?");
		keyboard_mapping_q.setExplanation("Choose yes to configure a file that maps host keys to guest keys.");
		keyboard_mapping_q.addAnswer("no", "false", "Use the default keyboard mapping.");
		keyboard_mapping_q.addAnswer("yes", "true", "Use the specified keyboard mapping file.");
		keyboard_mapping_q.setDefault("no");
		os << "  keyboard.use_mapping = " << keyboard_mapping_q.ask() << ";\n";
		if (keyboard_mapping_q.getAnswer() == "true")
		{
			FreeTextQuestion keyboard_map_q;
			keyboard_map_q.setQuestion("Which keyboard mapping file should be used?");
			keyboard_map_q.setExplanation("Enter the path to the keyboard mapping file, without surrounding quotes.");
			keyboard_map_q.setDefault("keys.map");
			for (;;)
			{
				const string path = trim_answer(keyboard_map_q.ask());
				if (!path.empty() && path.find('"') == string::npos)
				{
					os << "  keyboard.map = \"" << path << "\";\n";
					break;
				}
				cout << "\nEnter a nonempty file path without double quotes.\n\n";
			}
		}

		MultipleChoiceQuestion vid_scale_q;
		vid_scale_q.setQuestion("Do you want to set a custom scale ratio for the display output?");
		vid_scale_q.setExplanation(win32_gui ?
			"Native Win32 uses a 1x scale by default. Choose yes to set an integer scale factor." :
			(x11_gui ? "Choose yes to save an integer display scale factor in the configuration." :
			"SDL uses the OS display scale (DPI) by default. Choose yes to set an integer scale factor."));
		vid_scale_q.addAnswer("no", "no", "Use the default display scale ratio.");
		vid_scale_q.addAnswer("yes", "yes", "Set a custom display scale ratio.");
		vid_scale_q.setDefault("no");
		vid_scale_q.ask();

		NumberQuestion vid_scale_ratio_q;
		/* If none was answered, we don't need to
		 * ask for arguments.
		 */
		if (vid_scale_q.getAnswer() != "no")
		{
			vid_scale_ratio_q.setQuestion("How many times should the display be scaled?");
			vid_scale_ratio_q.setExplanation("Type an integer to set the scale ratio for the display output.");
			vid_scale_ratio_q.setRange(1, 10);
			vid_scale_ratio_q.setDefault("1");
			
			os << "  video.scale_ratio = " << vid_scale_ratio_q.ask() << ";\n";
		}

		if (win32_gui)
		{
			MultipleChoiceQuestion fit_q;
			fit_q.setQuestion("How should the guest picture fit the window?");
			fit_q.addAnswer("aspect", "aspect", "Keep the guest's proportions with black bars when needed.");
			fit_q.addAnswer("fill", "fill", "Stretch the picture to fill the window.");
			fit_q.addAnswer("actual", "actual", "Show guest pixels at 1:1 with scroll bars when needed.");
			fit_q.setDefault("aspect");
			os << "  video.fit = " << fit_q.ask() << ";\n";

			MultipleChoiceQuestion renderer_q;
			renderer_q.setQuestion("Which Win32 video renderer should this machine use?");
			renderer_q.setExplanation("Each display falls back to GDI if its selected drivers fail.");
			renderer_q.addAnswer("auto", "auto", "Try Direct3D 11 hardware, then WARP, then GDI.");
			renderer_q.addAnswer("hardware", "hardware", "Request Direct3D 11 hardware.");
			renderer_q.addAnswer("warp", "warp", "Use Direct3D 11 in software.");
			renderer_q.addAnswer("gdi", "gdi", "Use GDI without Direct3D.");
			renderer_q.setDefault("auto");
			os << "  video.renderer = " << renderer_q.ask() << ";\n";
		}

		MultipleChoiceQuestion vid_linear_q;
		vid_linear_q.setQuestion("Should the display output be nearest or bilinear?");
		vid_linear_q.setExplanation("This affects the resized display output. Nearest looks pixel-y but harsh, while linear does not look as harsh.");
		vid_linear_q.addAnswer("nearest", "false", "Nearest display output.");
		vid_linear_q.addAnswer("bilinear", "true", "Bilinear display output");
		vid_linear_q.setDefault("bilinear");

		os << "  video.linear = " << vid_linear_q.ask() << ";\n";

		MultipleChoiceQuestion vid_scale_change_enable_q;
		vid_scale_change_enable_q.setQuestion("Enable runtime display scale changes via hotkeys?");
		vid_scale_change_enable_q.setExplanation(
			"If enabled, the display scale ratio can be adjusted on the fly "
			"while the emulator is running, without restarting. The change is "
			"not persisted back to this config file.\n"
			"The runtime defaults are:\n"
			"  Ctrl+PageUp   - increase scale by 1 (clamped at 8x)\n"
			"  Ctrl+PageDown - decrease scale by 1 (clamped at 1x)\n"
			"Optional overrides are offered below. These two bindings take effect "
			"only when runtime display scale changes are enabled.");
		vid_scale_change_enable_q.addAnswer("no", "false", "Disable runtime scale change hotkeys.");
		vid_scale_change_enable_q.addAnswer("yes", "true", "Enable the configurable scale hotkeys.");
		vid_scale_change_enable_q.setDefault("no");

		os << "  video.scale_change_enable = " << vid_scale_change_enable_q.ask() << ";\n";

		if (gui_q.getAnswer() == "sdl" || win32_gui || x11_gui)
		{
			FreeTextQuestion mouse_speed_q;
			mouse_speed_q.setQuestion("What mouse speed multiplier should be used?");
			mouse_speed_q.setExplanation("Enter a number greater than 0 and at most 10; 1.0 keeps the default speed.");
			mouse_speed_q.setDefault("1.0");
			for (;;)
			{
				const string answer = trim_answer(mouse_speed_q.ask());
				istringstream value(answer);
				double speed;
				char extra;
				if ((value >> speed) && !(value >> extra) && speed > 0.0 && speed <= 10.0)
				{
					os << "  mouse.speed = " << answer << ";\n";
					break;
				}
				cout << "\nEnter a number greater than 0 and at most 10.\n\n";
			}
			for (const char* axis : { "x", "y" })
			{
				MultipleChoiceQuestion mouse_invert_q;
				mouse_invert_q.setQuestion(string("Invert mouse movement on the ") + axis + " axis?");
				mouse_invert_q.setExplanation("Choose yes to reverse movement on this axis.");
				mouse_invert_q.addAnswer("no", "false", "Keep the normal direction.");
				mouse_invert_q.addAnswer("yes", "true", "Reverse the direction.");
				mouse_invert_q.setDefault("no");
				os << "  mouse.invert_" << axis << " = " << mouse_invert_q.ask() << ";\n";
			}

			MultipleChoiceQuestion mouse_absolute_q;
			mouse_absolute_q.setQuestion(
				"Use absolute pointer input? (normal desktop: no)");
			mouse_absolute_q.setExplanation(
				"Choose no for normal desktop operation (recommended default). "
				"Choose yes if your input source supplies absolute pointer "
				"coordinates. "
				"Movement is derived from successive window "
				"positions while capture is enabled. The guest still receives "
				"relative PS/2 movement, so its pointer is not guaranteed to match "
				"an exact host pixel. Mouse speed and inversion settings still "
				"apply.");
			mouse_absolute_q.addAnswer("no", "false",
				"Normal desktop mouse input (recommended default).");
			mouse_absolute_q.addAnswer("yes", "true",
				"Use absolute coordinates supplied by the input source.");
			mouse_absolute_q.setDefault("no");
			os << "  mouse.absolute = " << mouse_absolute_q.ask() << ";\n";

			if (win32_gui)
			{
				MultipleChoiceQuestion capture_q;
				capture_q.setQuestion("Capture keyboard and mouse input when clicking the console?");
				capture_q.addAnswer("yes", "true", "Click the console to capture input.");
				capture_q.addAnswer("no", "false", "Use the capture hotkey or Machine > Capture input.");
				capture_q.setDefault("yes");
				os << "  mouse.capture_on_click = " << capture_q.ask() << ";\n";
			}

			vector<GUIHotkeyPrompt> hotkeys = {
				{ "hotkey.mouse_capture", "Mouse capture", "Ctrl+F10" },
				{ "hotkey.media", "Disk and media controls", "Ctrl+F11" },
				{ "hotkey.ctrl_alt_delete", "Send Ctrl+Alt+Delete to the guest", "Ctrl+Alt+End" },
				{ "hotkey.reset_window", "Reset window size", "Ctrl+Alt+Home" },
				{ "hotkey.scale_up", "Increase runtime window scale", "Ctrl+PageUp" },
				{ "hotkey.scale_down", "Decrease runtime window scale", "Ctrl+PageDown" }
			};
			if (win32_gui)
				hotkeys.push_back({ "hotkey.release_input", "Release input (modifiers only)", "Ctrl+Alt", true });

			cout << "\n" << gui_label << " GUI runtime hotkey defaults:\n";
			for (const auto& prompt : hotkeys)
				cout << "  " << prompt.description << ": " << prompt.default_binding << "\n";
			cout << "\n";

			MultipleChoiceQuestion customize_hotkeys_q;
			customize_hotkeys_q.setQuestion(string("Would you like to customize the ") +
				gui_label + " GUI keyboard shortcuts?");
			customize_hotkeys_q.setExplanation(
				"Choose 'yes' to enter optional overrides. At each hotkey prompt, "
				"leave the answer blank to keep the built-in default or enter "
				"'none' to disable that keyboard binding.");
			customize_hotkeys_q.addAnswer("no", "no", "Use runtime defaults; write no hotkey settings.");
			customize_hotkeys_q.addAnswer("yes", "yes", "Review each shortcut. Press Enter to keep its default or type 'none' to disable it.");
			customize_hotkeys_q.setDefault("no");

			if (customize_hotkeys_q.ask() == "yes")
			{
				for (const auto& prompt : hotkeys)
				{
					const string answer = ask_hotkey_override(prompt);
					if (!answer.empty())
						os << "  " << prompt.config_name << " = \"" << answer << "\";\n";
				}
			}
		}
		if (x11_gui)
		{
			MultipleChoiceQuestion private_colormap_q;
			private_colormap_q.setQuestion("Use a private X11 colormap?");
			private_colormap_q.setExplanation("Choose yes to request a private colormap, or no to prefer the default colormap.");
			private_colormap_q.addAnswer("yes", "true", "Use a private colormap.");
			private_colormap_q.addAnswer("no", "false", "Prefer the default colormap.");
			private_colormap_q.setDefault("yes");
			os << "  private_colormap = " << private_colormap_q.ask() << ";\n";
		}
		os << "\n";

		os << "}\n\n";
	}

	/* **************************** *
	 * Memory Size                  *
	 * **************************** */

	MultipleChoiceQuestion mem_q;

	mem_q.setQuestion("How much RAM memory do you want to emulate?");
	mem_q.setExplanation("Your system should have enough free memory to emulate the amount you choose here.");
	mem_q.setDefault("256M");

	/* Add memory sizes from 32 MB to 32 GB
	 * (25 to 35 bits).
	 */
	for (int i = 25; i < 36; i++)
	{
		string a;
		int j = i;
		if (i < 30)
		{
			/* Megabyte-range.
			 */
			j -= 20;
			a = "M";
		}
		else
		{
			/* Gigabyte range.
			 */
			j -= 30;
			a = "G";
		}
		mem_q.addAnswer(i2s(1 << j) + a, i2s(i), i2s(1 << j) + a + "Bytes of memory.");
	}

	os << "sys0 = clipper\n";
	os << "{\n";
	os << "  memory.bits = " << mem_q.ask() << ";\n";

	/* **************************** *
	 * ROM Files                    *
	 * **************************** */

	FreeTextQuestion rom_q;
	rom_q.setQuestion("Where can the SRM ROM image be found?");
	rom_q.setExplanation("This file is required.");
#if defined(_WIN32)
	rom_q.setDefault("rom\\cl67srmrom.exe");
#elif defined(__VMS)
	rom_q.setDefault("[.ROM]CL67SRMROM.EXE");
#else
	rom_q.setDefault("rom/cl67srmrom.exe");
#endif

	os << "  rom.srm = \"" << rom_q.ask() << "\";\n";

	rom_q.setQuestion("Where should the Flash ROM image be saved?");
#if defined(_WIN32)
	rom_q.setDefault("rom\\flash.rom");
#elif defined(__VMS)
	rom_q.setDefault("[.ROM]FLASH.ROM");
#else
	rom_q.setDefault("rom/flash.rom");
#endif

	os << "  rom.flash = \"" << rom_q.ask() << "\";\n";

	rom_q.setQuestion("Where should the DPR EEPROM image be saved?");
#if defined(_WIN32)
	rom_q.setDefault("rom\\dpr.rom");
#elif defined(__VMS)
	rom_q.setDefault("[.ROM]DPR.ROM");
#else
	rom_q.setDefault("rom/dpr.rom");
#endif

	os << "  rom.dpr = \"" << rom_q.ask() << "\";\n";

	rom_q.setQuestion("Where should the CMOS/TOY NVRAM image be saved?");
	rom_q.setExplanation("Preserves SRM console CMOS settings across emulator restarts, like the battery-backed CMOS on real hardware.");
#if defined(_WIN32)
	rom_q.setDefault("rom\\toy.rom");
#elif defined(__VMS)
	rom_q.setDefault("[.ROM]TOY.ROM");
#else
	rom_q.setDefault("rom/toy.rom");
#endif

	os << "  rom.toy = \"" << rom_q.ask() << "\";\n\n";

	/* **************************** *
	 * CPU's                        *
	 * **************************** */

	NumberQuestion cpu_q;

	cpu_q.setQuestion("How many CPU's do you want in the system?");
	cpu_q.setRange(1, 4);
	cpu_q.setDefault("1");
	cpu_q.setExplanation("The normal value for the number of CPU's is 1. Up to four are supported on the ES40 (Clipper).");

	cpu_q.ask();

	NumberQuestion mhz_q;

	mhz_q.setQuestion("What should the reported to guest platform speed of the CPUs be in MHz?");
	mhz_q.setExplanation("This only changes the CPU speed reported to the OS; not the speed of the emulation.");
	mhz_q.setRange(10, 1250);
	mhz_q.setDefault("500");

	mhz_q.ask();

	for (int i = 0; i < cpu_q.getNum(); i++)
	{
		/* Repeat the CPU configuration for each
		 * CPU. Differing CPU specs are not supported.
		 */
		os << "  cpu" << i << " = ev68cb\n";
		os << "  {\n";
		os << "    speed = " << mhz_q.getAnswer() << "M;\n";
		os << "  }\n\n";
	}

	/* **************************** *
	 * Serial Ports                 *
	 * **************************** */

	 /* There are two serial ports (0 and 1).
	  */
	for (int i = 0; i < 2; i++)
	{
		/* Port number — accepts a numeric port or "none" for a bit-bucket
		 * (null_attach) UART.
		 */
		FreeTextQuestion port_q;
		port_q.setQuestion("What telnet port should serial " + i2s(i) + " listen?");
		port_q.setOptions("1-65535 or 'none'");
		/* The default ports are 21264 and 21265. */
		port_q.setDefault(i2s(21264 + i));
		port_q.setExplanation(
			"You will telnet to this port to establish a connection with emulated serial port "
			+ i2s(i) + ".\n"
			"Answer 'none' to make this port a bit-bucket: the UART still exists on the bus and "
			"presents itself to the guest as a healthy idle 16550 (THRE/TSRE, CTS/DSR), but no "
			"telnet listener is opened and any bytes the guest transmits are silently discarded. "
			"Useful since two are required by the platform firmwares in case you don't need them.");

		bool is_null = false;
		for (;;)
		{
			port_q.ask();
			if (port_q.getAnswer() == "none")
			{
				is_null = true;
				break;
			}
			try
			{
				int v = s2i(port_q.getAnswer());
				if (v >= 1 && v <= 65535)
					break;
				cout << "\nPlease enter a port in 1..65535, or 'none'.\n\n";
			}
			catch (CLogicException)
			{
				cout << "\nPlease enter an integer port number, or 'none'.\n\n";
			}
		}

		if (is_null)
		{
			/* Bit-bucket port — skip the listener and action/args prompts. */
			os << "  serial" << i << " = serial\n";
			os << "  {\n";
			os << "    null_attach = true;\n";
			os << "  }\n\n";
			continue;
		}

		FreeTextQuestion address_q;
		address_q.setQuestion("What addresses should serial " + i2s(i) + " listen on?");
		address_q.setOptions("comma-separated IPv4/IPv6 addresses; Enter for all interfaces");
		address_q.setExplanation(
			"Blank listens on all IPv4 and IPv6 interfaces. "
			"Use 0.0.0.0 for IPv4 only, :: for IPv6 only, or 127.0.0.1, ::1 for local connections. "
			"Use numeric addresses separated by commas, with an IPv6 scope if needed "
			"(e.g. fe80::1%3). No hostnames or ports.");
		string listen_address;
		vector<string> listen_addresses;
		string address_error;
		for (;;)
		{
			listen_address = trim_answer(address_q.ask());
			if (serial_parse_listen_addresses(listen_address, listen_addresses, address_error))
				break;
			cout << "\n" << address_error << "\n\n";
		}
		if (!listen_address.empty())
		{
			listen_address.clear();
			for (const string& address : listen_addresses)
			{
				if (!listen_address.empty())
					listen_address += ", ";
				listen_address += address;
			}
		}

		MultipleChoiceQuestion wait_q;
		wait_q.setQuestion("Wait for a client on serial " + i2s(i) + " before starting the emulator?");
		wait_q.setExplanation("The manager skips the default wait for a graphics console. "
			"Clients can still connect later, but output while disconnected is discarded. "
			"A configured client program still launches.");
		wait_q.addAnswer("yes", "true", "Wait for a client before startup");
		wait_q.addAnswer("no", "false", "Start without a client");
		wait_q.addAnswer("default", "default", "Use the machine's startup default");
		wait_q.setDefault("default");
		wait_q.ask();

		FreeTextQuestion exec_q;
		exec_q.setQuestion("What program should be started automatically for serial " + i2s(i) + "?");
#if defined(_WIN32)
		/* On windows, default to
		 * C:\Program Files\Putty\Putty.exe
		 */
		exec_q.setDefault("C:\\Program Files\\Putty\\Putty.exe");
#else
		/* On other OS'es, default to
		 * putty
		 */
		exec_q.setDefault("putty");
#endif
		exec_q.setExplanation("Enter the path to a program to start this to create an automatic connection with the serial port. Set to 'none' to establish the connection manually.");

		exec_q.ask();
		FreeTextQuestion arg_q;

		/* If none was answered, we don't need to
		 * ask for arguments.
		 */
		if (exec_q.getAnswer() != "none")
		{
			arg_q.setQuestion("What arguments should the program use to connect to the serial port?");
			arg_q.setExplanation("Client arguments. The default uses the first listen address. "
				"Use brackets around IPv6 URL hosts, e.g. telnet://[::1]:21264.");
			/* This is the argument format for PuTTy.
			 */
			string connect_address = listen_addresses.empty() ? "" : listen_addresses.front();
			if (connect_address.empty() || connect_address == "0.0.0.0")
				connect_address = "localhost";
			else if (connect_address == "::")
				connect_address = "[::1]";
			else if (connect_address.find(':') != string::npos)
				connect_address = "[" + connect_address + "]";
			arg_q.setDefault("telnet://" + connect_address + ":" + port_q.getAnswer());

			arg_q.ask();
		}

		os << "  serial" << i << " = serial\n";
		os << "  {\n";
		os << "    port = " << port_q.getAnswer() << ";\n";
		if (!listen_address.empty())
			os << "    listen_address = \"" << listen_address << "\";\n";
		if (wait_q.getAnswer() != "default")
			os << "    wait_for_connection = " << wait_q.getAnswer() << ";\n";
		if (exec_q.getAnswer() != "none")
		{
#if defined(_WIN32)
			/* Quote the program path/name in "",
			 * as it may contain spaces.
			 */

			string exec = exec_q.getAnswer();
			if (exec.size() >= 2 && exec.front() == '"' && exec.back() == '"')
				exec = exec.substr(1, exec.size() - 2);

			os << "    action = \"\"\"" << exec << "\"\" " << arg_q.getAnswer() << "\";\n";
#else
			os << "    action = \"" << exec_q.getAnswer() << " " << arg_q.getAnswer() << "\";\n";
#endif

		}
		os << "  }\n\n";
	}

	/* **************************** *
	 * Floppy Disks                *
	 * **************************** */

	/* The floppy controller is always present. The user only chooses
	 * whether to attach any drives to it.
	 */
	ShrinkingChoiceQuestion fd_q;
	fd_q.setQuestion("Do you want to add any disks to the Floppy controller?");
	fd_q.setDefault("none");
	fd_q.setExplanation("Here, you can add floppy drives to your system.");
	fd_q.addAnswer("none", "", "stop adding disks");
	fd_q.addAnswer("0", "disk0.0", "A:");
	fd_q.addAnswer("1", "disk0.1", "B:");

	os << "  fdc0 = floppy\n";
	os << "  {\n";
	/* Ask what disks to add. */
	add_disks(&fd_q, &os, true);
	os << "  }\n\n";

	/* **************************** *
	 * ALi IDE Disks                *
	 * **************************** */

	cout << "\nWARNING: IDE disk emulation is not well maintained and has seen "
		"little ongoing support.\n"
		"Use IDE disks only when absolutely necessary. For OS booting and "
		"installation,\n"
		"select 'none' here, then choose 'scsi' later to add the Symbios "
		"53C810,\n"
		"the most tested and proven SCSI controller.\n\n";

	 /* Use a ShrinkingChoiceQuestion; once
	  * a disk position has been used, it
	  * can't be used again.
	  */
	ShrinkingChoiceQuestion ide_q;
	ide_q.setQuestion("Do you want to add any disks to the built-in IDE controller?");
	ide_q.setDefault("none");
	ide_q.setExplanation(
		"The built-in IDE controller is always present, but attaching IDE "
		"disks is discouraged because IDE emulation is not well maintained "
		"and has seen little ongoing support. Choose 'none' unless IDE is "
		"absolutely necessary. For OS booting and installation, later choose "
		"'scsi' to add the Symbios 53C810, the most tested and proven SCSI "
		"controller.");
	ide_q.addAnswer("none", "", "leave the IDE controller empty (recommended)");
	ide_q.addAnswer("0.0", "disk0.0", "primary master");
	ide_q.addAnswer("0.1", "disk0.1", "primary slave");
	ide_q.addAnswer("1.0", "disk1.0", "secondary master");
	ide_q.addAnswer("1.1", "disk1.1", "secondary slave");

	os << "  pci0.15 = ali_ide\n";
	os << "  {\n";
	/* Ask what disks to add.
	 */
	add_disks(&ide_q, &os);
	os << "  }\n\n";

	/* **************************** *
	 * VGA Card                     *
	 * **************************** */

	 /* Use a ShrinkingChoiceQuestion. Once a
	  * card is using a specific PCI slot, it
	  * can't be used by another card.
	  */
	ShrinkingChoiceQuestion pci_q;

	/* Only add the PCI bus 0 slots, as the
	 * VGA card is only supported on hose 0.
	 */
	for (int i = 1; i < 5; i++)
	{
		pci_q.addAnswer("0." + i2s(i), "pci0." + i2s(i), "Bus 0, Slot " + i2s(i));
	}
	pci_q.setExplanation("Only free PCI slots are listed.");

	MultipleChoiceQuestion vga_q;

	if (gui_q.getAnswer() != "")
	{
		vga_q.setQuestion("What (if any) VGA card do you wish to add to the system?");
		vga_q.setExplanation("Functionality of the different cards is pretty much the same; some OS'es seem to have a preference, though.");
		vga_q.setDefault("S3");
		vga_q.addAnswer("none", "", "No graphics card");
		vga_q.addAnswer("VGA", "vga", "Generic PCI VGA (VGABIOS)");
		vga_q.addAnswer("Cirrus", "cirrus", "Cirrus Logic / Acumos VGA");
		vga_q.addAnswer("S3", "s3", "S3 Trio 64");
		vga_q.addAnswer("Gloria", "gloria", "ELSA GLoria Synergy (Permedia 2)");
		vga_q.addAnswer("Radeon", "radeon", "ATI Radeon 7500 (RV200)");
		vga_q.addAnswer("PowerStorm", "powerstorm", "Digital PowerStorm 300/350 (REALimage 2100)");

		vga_q.ask();
	}

	if (vga_q.getAnswer() != "")
	{
		pci_q.setQuestion("What PCI slot should the " + vga_q.getAnswer() + " card be on?");
		pci_q.setDefault("0.1");

		rom_q.setQuestion("Where can the VGA BIOS ROM image be found?");
		rom_q.setExplanation("This file is required.");
#if defined(_WIN32)
		rom_q.setDefault("rom\\CHANGE_ME_TO_CORRECT_VGA_BIOS_FOR_SELECTED_CARD_NOT_VGABIOS-0.6a.bin");
#elif defined(__VMS)
		rom_q.setDefault("[.ROM]CHANGE_ME_TO_CORRECT_VGA_BIOS_FOR_SELECTED_CARD_NOT_VGABIOS-0.6a.bin");
#else
		rom_q.setDefault("rom/CHANGE_ME_TO_CORRECT_VGA_BIOS_FOR_SELECTED_CARD_NOT_VGABIOS-0.6a.bin");
#endif

		if (vga_q.getAnswer() == "vga")
		{
			rom_q.setExplanation("Use the standard VGABIOS image, such as VGABIOS-lgpl-latest.bin.");
			rom_q.setDefault("vgabios.bin");
		}

		os << "  " << pci_q.ask() << " = " << vga_q.getAnswer() << "\n";
		os << "  {\n";
		os << "    rom = \"" << rom_q.ask() << "\";\n";
		if (vga_q.getAnswer() == "gloria")
		{
			MultipleChoiceQuestion layout_q;
			layout_q.setQuestion("How should the GLoria option ROM fill its 64 KiB aperture?");
			layout_q.setExplanation("Choose how the ROM image is mapped into the card's 64 KiB ROM aperture.");
			layout_q.addAnswer("exact", "exact", "Use a complete 64 KiB dump");
			layout_q.addAnswer("mirror32", "mirror32", "Repeat a 32 KiB image in the upper half");
			layout_q.addAnswer("pad_ff", "pad_ff", "Fill the upper half with 0xFF for a 32 KiB image");
			layout_q.setDefault("exact");
			os << "    rom_layout = \"" << layout_q.ask() << "\";\n";
			os << "    allow_dma = true;\n";
		}
		else if (vga_q.getAnswer() == "radeon")
		{
			MultipleChoiceQuestion layout_q;
			layout_q.setQuestion("How should the Radeon option ROM fill its ROM aperture?");
			layout_q.setExplanation("48 KiB PCI images need pad_ff; the aperture is rounded up to a power of two.");
			layout_q.addAnswer("exact", "exact", "Use a power-of-two ROM dump as is");
			layout_q.addAnswer("pad_ff", "pad_ff", "Pad the image to a power of two with 0xFF");
			layout_q.setDefault("pad_ff");
			os << "    rom_layout = \"" << layout_q.ask() << "\";\n";
		}
		if (vga_q.getAnswer() == "cirrus")
		{
			MultipleChoiceQuestion model_q;
			model_q.setQuestion("Which Cirrus model should be emulated?");
			model_q.addAnswer("GD5401", "GD5401", "Cirrus Logic GD5401");
			model_q.addAnswer("GD5428", "GD5428", "Cirrus Logic GD5428");
			model_q.addAnswer("GD5430", "GD5430", "Cirrus Logic GD5430");
			model_q.addAnswer("GD5446", "GD5446", "Cirrus Logic GD5446");
			model_q.addAnswer("AVGA1", "AVGA1", "Acumos AVGA1 (GD5401)");
			model_q.setDefault("GD5430");
			os << "    model = \"" << model_q.ask() << "\";\n";
		}
		os << "  }\n\n";
	}

	/* **************************** *
	 * Free Form PCI Cards          *
	 * **************************** */

	 /* Add the PCI bus 1 slots. All non-VGA
	  * PCI cards can be on either hose 0 or
	  * hose 1.
	  */
	for (int i = 1; i < 7; i++)
	{
		pci_q.addAnswer("1." + i2s(i), "pci1." + i2s(i), "Bus 1, Slot " + i2s(i));
	}

	MultipleChoiceQuestion card_q;

	card_q.setQuestion("Would you like to add another PCI card to the system?");
	card_q.setDefault("none");
	card_q.setExplanation("Choose what PCI card you'd like to add. Choose none if you have no more cards to add.");
	card_q.addAnswer("none", "", "No more cards to add");
#if defined(HAVE_PCAP) || defined(HAVE_TAP_NET) || defined(HAVE_SLIRP)
	card_q.addAnswer("nic", "dec21143", "DEC 21143 Network Interface (1 max)");
#endif
	card_q.addAnswer("scsi", "sym53c810",
		"Symbios 53C810 narrow SCSI controller (most tested/proven for OS boot/install)");
	card_q.addAnswer("lsi scsi", "lsi53c1020",
		"LSI 53C1020 Fusion-MPT Ultra320 SCSI controller NOT SRM BOOT CAPABLE");
	card_q.addAnswer("es1370 audio", "es1370", "ES1370 Audio card (works only with Windows NT 4.0)");
	card_q.addAnswer("es1371 audio", "es1371", "ES1371 Audio card with an AC'97 codec (requires an ES1371 guest driver)");

	/* Loop until there are no more PCI
	 * cards to add.
	 */
	for (;;)
	{
		/* If there are no more free PCI slots,
		 * stop adding PCI cards.
		 */
		if (pci_q.countAnswers() == 0)
			break;

		/* Default to the first available free
		 * PCI slot.
		 */
		pci_q.setDefault(pci_q.getFirstChoice());

		/* If this answer has been answered with
		 * "none", stop adding PCI cards.
		 */
		if (card_q.ask() == "")
			break;

		/* Determine where to put this card.
		 */
		pci_q.setQuestion("In what PCI slot would you like to put the " + card_q.getAnswer() + " card?");
		os << "  " << pci_q.ask() << " = " << card_q.getAnswer() << "\n";
		os << "  {\n";

		if (card_q.getAnswer() == "dec21143")
		{
			/* Due to limitations in our network
			 * emulation, only one NIC is allowed.
			 * Remove it from the list of choices.
			 */
			card_q.dropChoice("nic");

#if defined(HAVE_PCAP) || defined(HAVE_TAP_NET) || defined(HAVE_SLIRP)
			/* Pick a sensible default for this build; ask only when there
			 * is more than one backend to choose from. */
			string nic_type;
#if defined(HAVE_PCAP)
			nic_type = "pcap";
#elif defined(HAVE_TAP_NET)
			nic_type = "tap";
#elif defined(HAVE_SLIRP)
			nic_type = "slirp";
#endif

#if (defined(HAVE_PCAP) + defined(HAVE_TAP_NET) + defined(HAVE_SLIRP)) > 1
			const bool nic_type_choice = true;
			MultipleChoiceQuestion type_q;
			type_q.setQuestion("How should this NIC connect to the host network?");
			type_q.setDefault(nic_type);
			type_q.setExplanation(
				"pcap captures/injects packets on an existing host adapter "
				"(works everywhere, but usually requires a bridge/promiscuous "
				"setup on the host to reach a wired LAN).\n"
				"tap uses a TAP virtual network device (Linux/FreeBSD/NetBSD "
				"only), which plays more nicely with host firewalling and "
				"bridging.\n"
				"slirp gives the guest a private user-space network with NAT, "
				"DHCP and DNS. It needs no host privileges and no pre-created "
				"interface, but the guest is not reachable from the host LAN.");
#if defined(HAVE_PCAP)
			type_q.addAnswer("pcap", "pcap", "libpcap (default, all platforms)");
#endif
#if defined(HAVE_TAP_NET)
			type_q.addAnswer("tap", "tap", "TAP device (Linux/FreeBSD/NetBSD)");
#endif
#if defined(HAVE_SLIRP)
			type_q.addAnswer("slirp", "slirp", "User-space NAT (no privileges needed)");
#endif
			nic_type = type_q.ask();
#else
			const bool nic_type_choice = false;
#endif

			/* pcap is the main program's default, so only spell out the
			 * type when it differs or the user had a choice. */
			if (nic_type_choice || nic_type != "pcap")
				os << "    type = \"" << nic_type << "\";\n";

			if (nic_type == "slirp") {
#if defined(HAVE_SLIRP)
				FreeTextQuestion network_q;
				network_q.setQuestion("What private IPv4 network should the guest use?");
				network_q.setExplanation("Format: address/prefix, for example 10.0.2.0/24.");
				network_q.setDefault("10.0.2.0/24");
				os << "    network = \"" << network_q.ask() << "\";\n";

				FreeTextQuestion gateway_q;
				gateway_q.setQuestion("What address should the guest use as its gateway?");
				gateway_q.setExplanation("Must be inside the network above; this is the emulator itself.");
				gateway_q.setDefault("10.0.2.2");
				os << "    gateway = \"" << gateway_q.ask() << "\";\n";

				FreeTextQuestion dhcp_start_q;
				dhcp_start_q.setQuestion("First address of the guest DHCP pool?");
				dhcp_start_q.setDefault("10.0.2.15");
				os << "    dhcp_start = \"" << dhcp_start_q.ask() << "\";\n";

				FreeTextQuestion dhcp_end_q;
				dhcp_end_q.setQuestion("Last address of the guest DHCP pool?");
				dhcp_end_q.setDefault("10.0.2.30");
				os << "    dhcp_end = \"" << dhcp_end_q.ask() << "\";\n";

				FreeTextQuestion dns_q;
				dns_q.setQuestion("DNS servers to hand to the guest (comma separated)?");
				dns_q.setExplanation("Leave empty to use the host's own resolvers.");
				dns_q.setDefault("");
				string dns = dns_q.ask();
				if (dns != "")
					os << "    dns = \"" << dns << "\";\n";

				NumberQuestion lease_q;
				lease_q.setQuestion("DHCP lease length, in seconds?");
				lease_q.setRange(60, 2147483);
				lease_q.setDefault("3600");
				os << "    dhcp_lease = " << lease_q.ask() << ";\n";
#endif
			} else if (nic_type == "tap") {
#if defined(HAVE_TAP_NET)
				FreeTextQuestion tap_q;
				tap_q.setQuestion("What should the TAP device be named?");
				tap_q.setExplanation(
					"On Linux this can be any name (e.g. \"tap0\"). "
					"FreeBSD/NetBSD this must be the device name, eg. "
					"/dev/tapN or similar.");
#if defined(__FreeBSD__) || defined(__NetBSD__)
				tap_q.setDefault("/dev/tap0");
#else
				tap_q.setDefault("tap0");
#endif
				os << "    adapter = \"" << tap_q.ask() << "\";\n";
#endif
			} else {
#if defined(HAVE_PCAP)
				MultipleChoiceQuestion if_q;
				if_q.setQuestion("What host network interface should we connect to (answer ? for a list)?");
				if_q.setExplanation("Choose 'list' to get a list at run-time.");
				if_q.addAnswer("list", "", "Get a list at run-time");

				/* Get a list of network interfaces and
				 * add them to the list.
				 */
				pcap_if_t* alldevs = nullptr;
				pcap_if_t* d;
				char        errbuf[PCAP_ERRBUF_SIZE];

				if (pcap_findalldevs(&alldevs, errbuf) == -1)
				{
					/* No devices to add.
					 */
					printf("Error in pcap_findalldevs_ex: %s", errbuf);
				}
				else
				{
					std::unique_ptr<pcap_if_t, void (*)(pcap_if_t *)> adapter_list(
						alldevs, pcap_freealldevs);
					int i = 1;
					for (d = alldevs; d; d = d->next)
					{
						const char* description = d->description ? d->description : "No description available";
						if_q.addAnswer(i2s(i), d->name, string(d->name) + " (" + description + ")");
						i++;
					}
				}

				if (if_q.ask() != "")
					os << "    adapter = \"" << if_q.getAnswer() << "\";\n";
#endif
			}

			FreeTextQuestion mac_q;
			mac_q.setQuestion("What should the NIC's MAC address be?");
			mac_q.setExplanation("This should be unique on your network.");
			mac_q.setDefault("08-00-2B-E5-40-00");
			os << "    mac = \"" << mac_q.ask() << "\";\n";
#endif
		}
		else if (card_q.getAnswer() == "sym53c810")
		{
			/* Use a ShrinkingChoiceQuestion; once
			 * a disk position has been used, it
			 * can't be used again.
			 */
			ShrinkingChoiceQuestion disk_q;
			disk_q.setQuestion("Do you want to add any disks to the Sym53C810 controller?");
			disk_q.setDefault("none");
			disk_q.setExplanation("Add disks. Select 'none' if you have no more disks to add.");
			disk_q.addAnswer("none", "", "stop adding disks");
			/* The narrow SCSI controller supports
			 * devices at targets 0..6.
			 */
			for (int i = 0; i < 7; i++)
			{
				disk_q.addAnswer(i2s(i), "disk0." + i2s(i), "Target " + i2s(i));
			}
			/* Ask what disks to add.
			 */
			add_disks(&disk_q, &os);
		}
		else if (card_q.getAnswer() == "lsi53c1020")
		{
			MultipleChoiceQuestion flash_q;
			flash_q.setQuestion("Do you want the LSI card flash to persist between emulator runs?");
			flash_q.setExplanation("The optional backing file is a raw 512 KiB image of the card's "
				"flash. If it does not exist, ES40 creates it when possible. Without a flash backing "
				"file, BIOS and IOC firmware changes remain volatile.");
			flash_q.addAnswer("no", "", "Use volatile card flash");
			flash_q.addAnswer("yes", "yes", "Configure a persistent raw flash image");
			flash_q.setDefault("no");
			if (flash_q.ask() != "")
			{
				FreeTextQuestion lsi_flash_q;
				lsi_flash_q.setQuestion("Where should the LSI card flash image be stored?");
				lsi_flash_q.setExplanation("Use a different 512 KiB backing file for each emulated "
					"controller. An existing image always takes precedence over seed files.");
#if defined(_WIN32)
				lsi_flash_q.setDefault("rom\\lsi53c1020.flash");
#elif defined(__VMS)
				lsi_flash_q.setDefault("[.ROM]LSI53C1020.FLASH");
#else
				lsi_flash_q.setDefault("rom/lsi53c1020.flash");
#endif
				os << "    flash = \"" << lsi_flash_q.ask() << "\";\n";
			}

			MultipleChoiceQuestion firmware_q;
			firmware_q.setQuestion("Do you want to configure initial LSI BIOS and IOC firmware images?");
			firmware_q.setExplanation("These files seed the card only when no persistent flash image "
				"has been loaded. They are not reapplied on later starts, so changes made by firmware or "
				"an operating system remain intact. The behavioral controller starts without either seed.");
			firmware_q.addAnswer("no", "", "Use the built-in behavioral controller without external images");
			firmware_q.addAnswer("yes", "yes", "Configure first-use LSI flash seed files");
			firmware_q.setDefault("no");
			if (firmware_q.ask() != "")
			{
				FreeTextQuestion lsi_rom_q;
				FreeTextQuestion lsi_firmware_q;
				lsi_rom_q.setQuestion("Where can the LSI PCI BIOS image be found?");
				lsi_rom_q.setExplanation("Use the unmodified mptps.rom file from a compatible LSI firmware "
					"package. It is used only when initializing card flash. AlphaBIOS can execute this "
					"x86 ROM and expose attached disks through SCSIBIOS; SRM does not use it.");
				lsi_firmware_q.setQuestion("Where can the LSI IOC firmware image be found?");
				lsi_firmware_q.setExplanation("Use the supplied it_1030.fw compatibility image for the "
					"plain 53C1020; the T image is for 53C1020A/1030T controllers. The image is used only "
					"when initializing flash, and does not change the emulated card's 53C1020 identity.");
#if defined(_WIN32)
				lsi_rom_q.setDefault("rom\\mptps.rom");
				lsi_firmware_q.setDefault("rom\\it_1030.fw");
#elif defined(__VMS)
				lsi_rom_q.setDefault("[.ROM]MPTPS.ROM");
				lsi_firmware_q.setDefault("[.ROM]IT_1030.FW");
#else
				lsi_rom_q.setDefault("rom/mptps.rom");
				lsi_firmware_q.setDefault("rom/it_1030.fw");
#endif
				os << "    rom = \"" << lsi_rom_q.ask() << "\";\n";
				os << "    firmware = \"" << lsi_firmware_q.ask() << "\";\n";
			}

			/* Use a ShrinkingChoiceQuestion; once
			 * a disk position has been used, it
			 * can't be used again.
			 */
			ShrinkingChoiceQuestion disk_q;
			disk_q.setQuestion("Do you want to add any disks to the LSI53C1020 controller?");
			disk_q.setDefault("none");
			disk_q.setExplanation("Alpha SRM can identify the PCI card as a pka device, but has no "
				"boot-capable 53C1020 Fusion-MPT driver. With the optional x86 LSI BIOS, AlphaBIOS "
				"can expose attached disks through SCSIBIOS managed devices, although OS function  "
				"has not yet been validated. Otherwise disks require guest OS Fusion-MPT support.  "
				"Select 'none' if you have no more disks to add.");
			disk_q.addAnswer("none", "", "stop adding disks");
			/* The wide SCSI controller supports targets
			 * 0..6 and 8..15; target 7 is the initiator.
			 */
			for (int i = 0; i < 16; i++)
			{
				if (i == 7)
					continue;
				disk_q.addAnswer(i2s(i), "disk0." + i2s(i), "Target " + i2s(i));
			}
			/* Ask what disks to add.
			 */
			add_disks(&disk_q, &os);
		}
		os << "  }\n\n";
	}

	MultipleChoiceQuestion vgacons_q;
	vgacons_q.setQuestion("Where would you like console output to go?");
	vgacons_q.setExplanation("This is the SRM console option");
	vgacons_q.addAnswer("serial", "false", "Console on serial port 0");
	vgacons_q.addAnswer("graphics", "true", "Console on graphics controller");
	vgacons_q.setDefault("graphics");

	if (vga_q.getAnswer() != "")
	{
		/* If a VGA card is present, ask about
		 * the console.
		 */
		vgacons_q.ask();
	}
	else
	{
		/* No VGA card present, the console goes
		 * to serial port 0.
		 */
		vgacons_q.setAnswer("false");
	}

	FreeTextQuestion lpt_q;
	lpt_q.setQuestion("Where would you like printer output to go?");
	lpt_q.setExplanation("Output from the printer port will be saved to this file. Leave blank if not wanted.");
	lpt_q.ask();


	MultipleChoiceQuestion pmu_q;
	pmu_q.setQuestion("Enable the M7101 power-management / ACPI device at PCI 0:17?");
	pmu_q.setExplanation("AliM1543C chipset power management unit");
	pmu_q.addAnswer("yes", "true", "Enable the PMU");
	pmu_q.addAnswer("no", "false", "Disable the PMU");
	pmu_q.setDefault("yes");
	pmu_q.ask();

	MultipleChoiceQuestion usb_q;
	usb_q.setQuestion("Enable the USB OHCI controller at PCI 0:19?");
	usb_q.setExplanation("AliM1543C chipset USB controller");
	usb_q.addAnswer("yes", "true", "Enable the USB controller");
	usb_q.addAnswer("no", "false", "Disable the USB controller");
	usb_q.setDefault("yes");
	usb_q.ask();

	add_isa_cards(os);

	MultipleChoiceQuestion arc_compat_q;
	arc_compat_q.setQuestion("Which OS the reported year should be compatible with?");
	arc_compat_q.setExplanation("This only affects the year reported to the guest. Use \"nt\" if planning to run Windows OSes.");
	arc_compat_q.addAnswer("nt", "true", "Report the year as an offset from 1980, as expected by Windows OSes and AlphaBIOS.");
	arc_compat_q.addAnswer("vms", "false", "Report the year as expected by OpenVMS, Tru64 UNIX, Linux and BSDs.");
	arc_compat_q.setDefault("vms");
	arc_compat_q.ask();
	os << "\n  arc_year_compat = " << arc_compat_q.getAnswer() << ";\n\n";

	MultipleChoiceQuestion time_q;
	time_q.setQuestion("Do you want to set a fixed date and time when the VM starts?");
	time_q.setExplanation("By default, the VM's date and time is initialized to the current host date and time at startup. If you want to set a fixed date and time instead, you can do so here.");
	time_q.addAnswer("yes", "true", "Set a fixed date and time");
	time_q.addAnswer("no", "false", "Initialize the VM's date and time to the current host date and time at startup");
	time_q.setDefault("no");
	time_q.ask();

	if (time_q.getAnswer() == "yes")
	{
		for (;;)
		{
			FreeTextQuestion datetime_q;
			datetime_q.setQuestion("What date and time should the VM have at startup? (format: YYYY-MM-DD HH:MM:SS)");
			datetime_q.setExplanation("Enter the date and time in the format shown above. For example, '2000-01-01 12:00:00' for January 1st, 2000 at noon.");
			datetime_q.ask();
			struct tm ft = {};
			int n = sscanf(datetime_q.getAnswer().c_str(), "%d-%d-%d %d:%d:%d",
				&ft.tm_year, &ft.tm_mon, &ft.tm_mday,
				&ft.tm_hour, &ft.tm_min, &ft.tm_sec);
			if (n < 3) {
				cout << "\nInvalid date/time format.\n";
				continue;
			}
			std::string datestr = i2s(ft.tm_year) + "-" + i2s(ft.tm_mon) + "-" + i2s(ft.tm_mday);
			if (n >= 4) datestr += " " + i2s(ft.tm_hour);
			if (n >= 5) datestr += ":" + i2s(ft.tm_min);
			if (n >= 6) datestr += ":" + i2s(ft.tm_sec);
			os << "  time = \"" << datestr << "\";\n\n";
			break;
		}
	}


	os << "  pci0.7 = ali\n";
	os << "  {\n";
	os << "    vga_console = " << vgacons_q.getAnswer() << ";\n";
	if (lpt_q.getAnswer() != "")
		os << "    lpt.outfile = \"" << lpt_q.getAnswer() << "\";\n";
	os << "  }\n\n";

	if (usb_q.getAnswer() == "true")
	{
		os << "  pci0.19 = ali_usb\n";
		os << "  {\n";
		os << "  }\n";
	}

	if (pmu_q.getAnswer() == "true")
	{
		os << "  pci0.17 = ali_pmu\n";
		os << "  {\n";
		os << "  }\n";
	}

	os << "}\n";

	/* Close es40.cfg.
	 */
	fb.close();

	/* All is well.
	 */
	return 0;
}

