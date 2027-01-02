/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by gdwnldsKSC
 * Copyright (C) 2026 by Cacodemon345
 * Copyright (C) 2026 by Martin Vorländer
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
  * Contains the code for the configuration file interpreter.
  *
  * $Id$
  *
  * X-1.31       Camiel Vanderhoeven                             30-APR-2008
  *      For disk controllers, myDevice points to the CDiskController part
  *      of the class as it's used to register disks to.
  *
  * X-1.30       Camiel Vanderhoeven                             29-APR-2008
  *      Fixed a mistake in the last commit.
  *
  * X-1.28       Brian Wheeler/Camiel Vanderhoeven               29-APR-2008
  *      Added Floppy Controller.
  *
  * X-1.27       Camiel Vanderhoeven                             26-MAR-2008
  *      Fix compiler warnings.
  *
  * X-1.26       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.25       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.24       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init() start_threads() and stop_threads() functions.
  *
  * X-1.23       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.22       David Hittner                                   04-MAR-2008
  *      Allow curly braces inside strings.
  *
  * X-1.21       Camiel Vanderhoeven                             04-MAR-2008
  *      Merged Brian wheeler's New IDE code into the standard controller.
  *
  * X-1.20       Pepito Grillo                                   02-MAR-2008
  *      Avoid compiler warnings.
  *
  * X-1.19       Camiel Vanderhoeven                             02-MAR-2008
  *      Natural way to specify large numeric values ("10M") in the config file.
  *
  * X-1.18       Brian Wheeler                                   27-FEB-2008
  *      Avoid compiler warnings.
  *
  * X-1.17       Brian Wheeler                                   26-FEB-2007
  *      Better syntax checking and error reporting.
  *
  * X-1.16       Camiel Vanderhoeven                             26-FEB-2008
  *      Moved DMA code into it's own class (CDMA)
  *
  * X-1.15       Camiel Vanderhoeven                             16-FEB-2008
  *      Forgot something on last change.
  *
  * X-1.14       Camiel Vanderhoeven                             16-FEB-2008
  *      Added Symbios 53C810 controller.
  *
  * X-1.13       Camiel Vanderhoeven                             12-FEB-2008
  *      Moved keyboard code into it's own class (CKeyboard)
  *
  * X-1.12       Camiel Vanderhoeven                             20-JAN-2008
  *      Added X11 GUI.
  *
  * X-1.11       Camiel Vanderhoeven                             19-JAN-2008
  *      Added win32 GUI.
  *
  * X-1.10       Camiel Vanderhoeven                             09-JAN-2008
  *      Save disk state to state file.
  *
  * X-1.9        Camiel Vanderhoeven                             08-JAN-2008
  *      Use Brian Wheeler's CNewIde class instead of the CAliM1543C_ide
  *      class if HAVE_NEW_IDE is defined. This change will be undone when
  *      the new ide controller will replace the old standard one.
  *
  * X-1.8        Camiel Vanderhoeven                             05-JAN-2008
  *      Added CDiskDevice class.
  *
  * X-1.7        Camiel Vanderhoeven                             02-JAN-2008
  *      Better handling of configuration errors.
  *
  * X-1.6        Camiel Vanderhoeven                             28-DEC-2007
  *      Throw exceptions rather than just exiting when errors occur.
  *
  * X-1.5        Camiel Vanderhoeven                             28-DEC-2007
  *      Keep the compiler happy.
  *
  * X-1.4        Camiel Vanderhoeven                             14-DEC-2007
  *      Add support for Symbios SCSI controller.
  *
  * X-1.3        Camiel Vanderhoeven                             12-DEC-2007
  *      Add support for file- and RAM-disk.
  *
  * X-1.2        Brian Wheeler                                   10-DEC-2007
  *      Better error reporting.
  *
  * X-1.1        Camiel Vanderhoeven                             10-DEC-2007
  *      Initial version in CVS.
  **/
#include "StdAfx.h"
#include "Configurator.h"
#include "ISASlot.h"
#include <charconv>
#include <cctype>

#ifndef CONFIGURATION_ONLY

#include "chipset/TurboChannel.h"
#include "system/System_jensen.h"
#include "system/System_pelican.h"
#include "system/System_sandpiper.h"
#include "system/System_flamingo.h"
#include "system/System_ruby.h"
#include "system/System_tsunami.h"
#include "CPU/AlphaCPU.h"
#include "CPU/EV4/Ev4CPUProfile.h"
#include "CPU/EV68/Ev68CPUProfile.h"
#include "io/Serial.h"
#include "chipset/AliM1543C.h"
#include "io/Keyboard.h"
#include "chipset/DMA.h"
#include "chipset/AliM1543C_ide.h"
#include "chipset/AliM1543C_usb.h"
#include "chipset/AliM1543C_pmu.h"
#include "storage/DiskFile.h"
#include "storage/DiskDevice.h"
#include "storage/DiskRam.h"
#include "io/Port80.h"
#include "graphics/GenericVGA.h"
#include "graphics/HX.h"
#include "graphics/S3Trio64.h"
#include "graphics/NumberNineGXE.h"
#include "graphics/GloriaSynergy.h"
#include "graphics/Radeon7500.h"
#include "graphics/PowerStorm3xx.h"
//#ifdef HAVE_CIRRUS
#include "graphics/Cirrus.h" // to be re-added and fixed in the future
//#endif
#include "storage/FloppyController.h"
#include "gui/plugin.h"
#include "network/DE422.h"
#include "network/DEC21143.h"
#include "storage/AHA1742.h"
#include "storage/KDM70.h"
#include "chipset/EISABus.h"
#include "storage/LSI53C1020.h"
#include "storage/Sym53C895.h"
#include "storage/Sym53C810.h"
#include "audio/ES1370.h"
#include "audio/ES1371.h"
#ifdef _WIN32
#include "audio/MPU401.h"
#endif
#include "audio/WSS.h"

#endif // !CONFIGURATION_ONLY

  /**
   * Constructor.
   *
   * The portion of the configuration file that corresponds with the device we are the configurator for
   * is passed as text, with a length of textlen.
   * We parse this text portion, creating values and children configurators as needed.
   * If parent is NULL, we are the master configurator, and we will call initialize for our children
   * (probably GUI and System) so they can instantiate the classes that correspond to the devices that
   * they configure for. The children will in turn initialize their children.
   *
   * \bug This needs to be more robust! As it is now, this code was more or less "hacked together" in a
   *      few minutes. Also, more comments should be provided to make it more readable.
   **/
CConfigurator::CConfigurator(class CConfigurator* parent, char* name,
	char* value, char* text, size_t textlen, bool initialize_root)
{
	if (parent == 0)
	{

		/* Phase 1:  Basic Syntax Check & Strip [first pass only]
		 * - Make sure quotes and comments are closed.
		 * - Make sure braces are balanced
		 * - remove everything except configuration data.
		 */
		char* dst = (char*)malloc(textlen + 1);
		char* p = dst;
		char* q = text;

		int     cbrace = 0;
		enum
		{
			STATE_NONE,
			STATE_C_COMMENT,
			STATE_CC_COMMENT,
			STATE_STRING
		}

		state = STATE_NONE;

		int state_start = 0;
		int line = 1;
		int col = 1;
		bool line_has_content = false;
		for (unsigned i = 0; i < textlen; i++, q++, col++)
		{
			if (*q == 0x0a)
			{
				line++;
				col = 1;
				line_has_content = false;
			}

			switch (state)
			{
			case STATE_NONE:
				switch (*q)
				{
				case '"':
					state = STATE_STRING;
					state_start = line;
					line_has_content = true;
					*p++ = *q;
					break;

				case '/':
					if (i == textlen - 1)
						FAILURE_2(Configuration,
							"Configuration file ends in mid-token at line %d, col %d",
							line, col);

					if (*(q + 1) == '/')
					{
						state = STATE_CC_COMMENT;
						state_start = line;
					}
					else if (*(q + 1) == '*')
					{
						state = STATE_C_COMMENT;
						state_start = line;
					}
					break;

				case '{':
					cbrace++;
					line_has_content = true;
					*p++ = *q;
					break;

				case '}':
					if (cbrace == 0)
						FAILURE_2(Configuration,
							"Too many closed braces at line %d, col %d", line, col);
					cbrace--;
					line_has_content = true;
					*p++ = *q;
					break;

				case ';':
					// A ';' as the first non-whitespace character of a line is
					// an INI-style comment running to end of line. Elsewhere it
					// keeps its meaning as the value terminator.
					if (!line_has_content)
					{
						state = STATE_CC_COMMENT;
						state_start = line;
					}
					else
						*p++ = *q;
					break;

				default:
					if (!isspace(*q))
					{
						line_has_content = true;
						if (isalnum(*q) || *q == '_' || *q == '.' || *q == '=')
						{
							*p++ = *q;
						}
						else
							FAILURE_3(Configuration,
								"Illegal character %c at line %d, col %d", *q, line, col);
					}
				}
				break;

			case STATE_CC_COMMENT:  // c++ comment
				if (*q == 0x0d || *q == 0x0a)
				{
					state = STATE_NONE;
					state_start = line;
				}
				break;

			case STATE_C_COMMENT:   // c comment
				if (*q == '*')
				{
					if (i == textlen - 1)
						FAILURE_2(Configuration,
							"Configuration file ends in mid-comment at line %d, col %d",
							line, col);
					if (*(q + 1) == '/')
					{
						state = STATE_NONE;
						state_start = line;
					}
				}
				break;

			case STATE_STRING:      // string
				if (*q == '"')
				{
					if (i == textlen - 1)
						FAILURE_2(Configuration,
							"Configuration file ends in mid-string at line %d, col %d",
							line, col);
					if (*(q + 1) != '"')
					{
						state_start = line;
						state = STATE_NONE;
					}
					else
					{
						*p++ = *q;
						i++;
						q++;
					}
				}
				else if (*q == 0x0a || *q == 0x0d)
					FAILURE_2(Configuration,
						"Multi-line strings are forbidden at line %d, col %d", line,
						col);
				*p++ = *q;
				break;
			}
		}

		*p++ = 0;

		if (state != 0 && state != 1)
		{
			printf("%%SYS-E-PARSE: unclosed %s.  Started on line %d.\n",
				state == STATE_C_COMMENT ? "comment" : "string", state_start);
		}

		if (cbrace != 0)
		{
			printf("%%SYS-E-PARSE: unclosed brace in file.\n");
		}

		textlen = strlen(dst);
		memcpy(text, dst, textlen + 1);
		free(dst);
	}

	/* Phase 2: Parse the file [every time]
	 * The data is in a very compressed form at this point.  We also
	 * know some important things about the data:
	 * - There is no whitespace (except in strings)
	 * - the braces are all closed
	 * - comments have been removed.
	 * - strings are valid.
	 */
	enum
	{
		STATE_NONE,
		STATE_NAME,
		STATE_IS,
		STATE_VALUE,
		STATE_QUOTE,
		STATE_CHILD
	}

	state = STATE_NONE;

	char* cur_name;
	char* cur_value;

	int     child_depth = 0;

	size_t  name_start = 0;
	size_t  name_len = 0;

	size_t  value_start = 0;
	size_t  value_len = 0;

	size_t  child_start = 0;
	size_t  child_len = 0;

	pParent = parent;
	iNumChildren = 0;
	iNumValues = 0;
	myName = name;
	myValue = value;
	legacy_tsunami = parent && !parent->pParent && value && !strcasecmp(value, "tsunami");
#ifdef CONFIGURATION_ONLY
	// Preserve unrelated top-level blocks in the editor.
	legacy_tsunami = legacy_tsunami && name && !strcasecmp(name, "sys0");
#endif
	if (legacy_tsunami)
	{
		static char clipper[] = "clipper";
		myValue = clipper;
	}
	myDevice = nullptr;
	myClassId = c_none;
	myFlags = 0;

	for (size_t curtext = 0; curtext < textlen; curtext++)
	{
		switch (state)
		{
		case STATE_NONE:
			if (isalnum((unsigned char)text[curtext]) || text[curtext] == '.'
				|| text[curtext] == '_')
			{
				name_start = curtext;
				state = STATE_NAME;
			}
			break;

		case STATE_NAME:
			if (text[curtext] == '=')
			{
				state = STATE_IS;
				name_len = curtext - name_start;
			}
			break;

		case STATE_IS:
			if (isalnum((unsigned char)text[curtext]) || text[curtext] == '.'
				|| text[curtext] == '_')
			{
				value_start = curtext;
				value_len = 1;
				state = STATE_VALUE;
			}

			if (text[curtext] == '\"')
			{
				value_start = curtext;
				state = STATE_QUOTE;

				//curtext--;
			}
			break;

		case STATE_VALUE:
			if (text[curtext] == ';')
			{
				value_len = curtext - value_start;
				cur_name = (char*)malloc(name_len + 1);
				memcpy(cur_name, &text[name_start], name_len);
				cur_name[name_len] = '\0';
				cur_value = (char*)malloc(value_len + 1);
				memcpy(cur_value, &text[value_start], value_len);
				cur_value[value_len] = '\0';

				//        printf("Calling strip_string for  <%s>. \n",cur_value);
				strip_string(cur_value);
				add_value(cur_name, cur_value);

				state = STATE_NONE;
			}
			else if (text[curtext] == '{')
			{
				value_len = curtext - value_start;
				state = STATE_CHILD;
				child_start = curtext + 1;
				child_depth = 1;
			}
			break;

		case STATE_QUOTE:
			if ((text[curtext] == '\"') && (text[curtext + 1] == '\"'))
			{
				curtext++;
			}
			else if (text[curtext] == '\"')
			{
				state = STATE_VALUE;
			}
			break;

		case STATE_CHILD:
			if (text[curtext] == '{')
				child_depth++;
			else if (text[curtext] == '}')
			{
				child_depth--;
				if (!child_depth)
				{
					if (iNumChildren >= CFG_MAX_CHILDREN)
						FAILURE(Configuration, "Too many child devices in configuration block");
					cur_name = (char*)malloc(name_len + 1);
					memcpy(cur_name, &text[name_start], name_len);
					cur_name[name_len] = '\0';
					cur_value = (char*)malloc(value_len + 1);
					memcpy(cur_value, &text[value_start], value_len);
					cur_value[value_len] = '\0';
					child_len = curtext - child_start;
					state = STATE_NONE;

					strip_string(cur_value);

					pChildren[iNumChildren++] = new CConfigurator(this, cur_name,
						cur_value,
						&text[child_start],
						child_len);
				}
			}
		}
	}

	if (!parent && initialize_root) initialize();
}

std::optional<bool> CConfigurator::parse_win32_workstation(const char* value)
{
	if (!value) return std::nullopt;
	if (!strcasecmp(value, "enable") || !strcasecmp(value, "true")) return true;
	if (!strcasecmp(value, "disable") || !strcasecmp(value, "false")) return false;
	return std::nullopt;
}

bool CConfigurator::win32_workstation_enabled() const
{
	for (int i = 0; i < iNumChildren; ++i)
	{
		auto* child = pChildren[i];
		if (!strcasecmp(child->myName, "gui") && !strcasecmp(child->myValue, "win32"))
			return parse_win32_workstation(child->get_text_value("workstation")).value_or(false);
	}
	return false;
}

/**
 * Destructor.
 *
 * \bug This does nothing now; it should:
 *       - if we are a top-level component (System or GUI) delete the component (which
 *         will delete the components children).
 *       - delete our children.
 *       - free memory we allocated for values.
 *       .
 **/
CConfigurator::~CConfigurator(void)
{
	for (int i = 0; i < iNumChildren; ++i)
		delete pChildren[i];
}

/**
 * Reduce a quoted string to it's real value.
 * Some values are enclosed in double quotes("), in this case, we take off the quotes,
 * and replace all double double quotes ("") with single double quotes ("). Quoting values
 * is particularly useful if values contain forbidden characters such as spaces, quotes,
 * semicolons, etc. e.g. a text like
 *   "c:\program files\putty\putty.exe" telnet://localhost:8000
 * should be quoted as
 *   """c:\program files\putty\putty.exe"" telnet://localhost:8000"
 **/
char* CConfigurator::strip_string(char* c)
{
	char* pos = c;
	char* org = c + 1;
	bool    end_it = false;

	if (c[0] == '\"')
	{
		while (!end_it)
		{
			if (*org == '\"')
			{
				org++;
				if (*org == '\"')
					*pos++ = *org++;
				else
					end_it = true;
			}
			else
				*pos++ = *org++;
		}

		*pos = '\0';
	}

	return c;
}

/**
 * Add a value to our list of values.
 **/
void CConfigurator::add_value(char* n, char* v)
{
	if (iNumValues >= CFG_MAX_VALUES)
		FAILURE(Configuration, "Too many values in configuration block");
	pValues[iNumValues].name = n;
	pValues[iNumValues].value = v;
	iNumValues++;
}

/**
 * Return a text value, if the name of the value can't be found in
 * our list of values, return def.
 **/
char* CConfigurator::get_text_value(const char* n, const char* def)
{
	int i;
	for (i = 0; i < iNumValues; i++)
	{
		if (!strcasecmp(pValues[i].name, n))
			return pValues[i].value;
	}

	return (char*)def;
}

/**
 * Return a boolean value, if the name of the value can't be found in
 * our list of values, or if the value isn't valid, return def.
 *
 * Valid values are strings that have a first character of:
 *  - t (true)
 *  - y (yes, evaluates to true)
 *  - 1 (evaluates to true)
 *  - f (false)
 *  - n (no, evaluates to false)
 *  - 0 (evaluates to false)
 *  .
 **/
bool CConfigurator::get_bool_value(const char* n, bool def)
{
	int i;
	for (i = 0; i < iNumValues; i++)
	{
		if (!strcasecmp(pValues[i].name, n))
		{
			switch (pValues[i].value[0])
			{
			case 't':
			case 'T':
			case 'y':
			case 'Y':
			case '1':
				return true;

			case 'f':
			case 'F':
			case 'n':
			case 'N':
			case '0':
				return false;

			default:
				FAILURE_2(Configuration, "Illegal boolean value (%s) for %s",
					pValues[i].value, n);
			}
		}
	}

	return def;
}

/**
 * Return a numeric value, if the name of the value can't be found in
 * our list of values, return def.
 **/
u64 CConfigurator::get_num_value(const char* n, bool decimal, u64 def)
{
	int i;
	u64 multiplier = decimal ? 1000 : 1024;
	for (i = 0; i < iNumValues; i++)
	{
		if (!strcasecmp(pValues[i].name, n))
		{
			u64     retval = 0;
			u64     partval = 0;
			char* val = pValues[i].value;
			int     j = 0;
			for (;;)
			{
				while (val[j] && strchr("0123456789", val[j]))
				{
					partval *= 10;
					partval += val[j] - '0';
					j++;
				}

				switch (val[j])
				{
				case 't':
				case 'T':
					partval *= multiplier;
					[[fallthrough]];
				case 'g':
				case 'G':
					partval *= multiplier;
					[[fallthrough]];
				case 'm':
				case 'M':
					partval *= multiplier;
					[[fallthrough]];
				case 'k':
				case 'K':
					retval += partval * multiplier;
					partval = 0;
					j++;
					break;

				case '\0':
					retval += partval;
					return retval;

				default:
					FAILURE_2(Configuration, "Illegal numeric value (%s) for %s",
						pValues[i].value, n);
				}
			}
		}
	}

	return def;
}

// THIS IS WHERE THINGS GET COMPLICATED...
#define NO_FLAGS  0

#define IS_CS     1
#define ON_CS     2

#define HAS_PCI   4
#define IS_PCI    8

#define HAS_ISA   16
#define IS_ISA    32

#define HAS_DISK  64
#define IS_DISK   128

#define IS_GUI    256
#define ON_GUI    512

#define N_P       2048  // no parent
#define ON_ISA    4096  // also made as an ISA card; it is one when named isa<bus>.<slot>
#define IS_TC     8192

// Configuration values each device class actually reads. Anything else found
// in a device's config section is ignored by the code, so initialize() warns
// the user to remove it.
static const char* const kv_none[] = { 0 };
static const char* const kv_clipper[] = {
  "memory.bits", "rom.srm", "rom.flash", "rom.dpr", "rom.toy", "time",
  "arc_year_compat", "exit_on_pal_halt", "graphics.multihead", "qmp.port", "debug.stop_on_decode_conflict",
  "debug.shared_read_policy", "debug.shared_read_claimant", "framebuffer.path", 0 };
static const char* const kv_jensen[] = {
  "memory.bits", "rom.srom", "rom.flash0", "rom.flash0.nvram",
  "rom.flash0.vpp", "rom.flash1", "rom.flash1.nvram", "rom.flash1.vpp",
  "rom.toy", "time", "graphics.multihead", "framebuffer.path", "qmp.port", 0 };
static const char* const kv_pelican[] = {
  "memory.bits", "memory.pairs", "boot.direct_srm", "jumper.w2", "rom.srom", "rom.flash0", "rom.flash1", "rom.flash2", "rom.flash3", "rom.toy", "graphics.multihead", "framebuffer.path", "qmp.port", 0 };
static const char* const kv_kn15[] = { "memory.bits", "boot.direct_srm", "switch.s3", "rom.srom", "rom.flash0", "rom.flash2", "rom.toy", "graphics.multihead", "framebuffer.path", "qmp.port", 0 };
static const char* const kv_ruby[] = { "memory.bits", "rom.srom", "rom.grom", "rom.eeprom", "rom.eeprom.nvram", "rom.toy", "qmp.port", 0 };
static const char* const kv_alpha_cpu[] = {
  "speed", "palcode.vms.nohle", "idle_nap", "idle_detect",
  "idle_spin_count", "idle_nap_poll_us", "idle_pc_lo", "idle_pc_hi",
  "idle_mp_nap_us", "idle_mp_wake", "idle_detect_debug", "unaligned_fixup",
  "timer.max_instr_per_tick", 0 };
static const char* const kv_serial[] = {
  "port", "listen_address", "action", "disabled", "raw_mode", "null_attach",
  "wait_for_connection", "break_menu", 0 };
static const char* const kv_ali[] = { "vga_console", "lpt.outfile", "timezone", 0 };
static const char* const kv_ali_ide[] = { "dma", 0 };
static const char* const kv_aha1742[] = { "floppy", 0 };
static const char* const kv_lance_network[] = {
  "mac", "type", "adapter", "drop_privileges",
  "network", "gateway", "dhcp_start", "dhcp_end", "dns", "dhcp_lease", 0 };
static const char* const kv_vga[] = { "rom", 0 };
static const char* const kv_cirrus[] = { "rom", "model", 0 };
static const char* const kv_gloria[] = {
  "rom", "rom_layout", "subsystem_from_rom", "vendor", "device", "revision",
  "subsystem_vendor", "subsystem_device", "chip_config", "mem_control",
  "mem_config", "fifo_entries", "service_budget", "scanline_access_divisor",
  "allow_dma", "trace", "trace_apertures", "frame_file", 0 };
static const char* const kv_radeon[] = {
  "rom", "rom_layout", "vram", "revision", "subsystem_vendor",
  "subsystem_device", "strict_mmio", "scanline_access_divisor", "trace",
  "trace_apertures", "frame_file", 0 };
static const char* const kv_powerstorm[] = {
  "rom", "rom_layout", "model", "vga_enabled", "revision", "subsystem_vendor",
  "subsystem_device", "bar0_size", "bar1_size", "trace", "trace_apertures",
  "frame_file", 0 };
static const char* const kv_lsi53c1020[] = { "flash", "rom", "firmware", 0 };
static const char* const kv_es1370[] = { "latency_ms", 0 };
static const char* const kv_es1371[] = { "latency_ms", 0 };
static const char* const kv_dec21143[] = {
  "adapter", "mac", "queue", "crc", "trace_packets",
  "type", "autonegotiate_delay", "drop_privileges",
  "network", "gateway", "dhcp_start", "dhcp_end", "dns", "dhcp_lease", 0 };
static const char* const kv_disk_file[] = {
  "file", "model_number", "serial_number", "serial_num", "rev_number",
  "rev_num", "read_only", "cdrom", "autocreate_size", "format",
  "autocreate_format", "overlay_file", "offline", 0 };
static const char* const kv_disk_device[] = {
  "device", "model_number", "serial_number", "serial_num", "rev_number",
  "rev_num", "read_only", "cdrom", "offline", 0 };
static const char* const kv_disk_ram[] = {
  "size", "file", "model_number", "serial_number", "serial_num", "rev_number",
  "rev_num", "read_only", "cdrom", "offline", 0 };
static const char* const kv_gui_sdl[] = {
  "keyboard.use_mapping", "keyboard.map", "mouse.speed", "mouse.invert_x",
  "mouse.invert_y", "mouse.absolute", "video.linear", "video.scale_ratio",
  "video.scale_change_enable", "hotkey.mouse_capture", "hotkey.media",
  "hotkey.ctrl_alt_delete", "hotkey.reset_window", "hotkey.scale_up",
  "hotkey.scale_down", 0 };
static const char* const kv_gui_x11[] = {
  "keyboard.use_mapping", "keyboard.map", "mouse.speed", "mouse.invert_x",
  "mouse.invert_y", "mouse.absolute", "video.linear", "video.scale_ratio",
  "video.scale_change_enable", "hotkey.mouse_capture", "hotkey.media",
  "hotkey.ctrl_alt_delete", "hotkey.reset_window", "hotkey.scale_up",
  "hotkey.scale_down", "private_colormap", 0 };
static const char* const kv_gui_win32[] = {
  "keyboard.use_mapping", "keyboard.map", "mouse.speed", "mouse.invert_x",
  "mouse.invert_y", "mouse.absolute", "mouse.capture_on_click",
  "hotkey.mouse_capture", "hotkey.release_input", "hotkey.ctrl_alt_delete",
  "hotkey.reset_window", "video.scale_ratio", "video.scale_change_enable",
  "hotkey.scale_up", "hotkey.scale_down", "video.fit", "video.linear", "video.renderer",
  "video.probe", "hotkey.media", "workstation", 0 };
static const char* const kv_mpu401[] = { "io_port", "midi_out", 0 };
static const char* const kv_wss[] = { "io_port", 0 };

static constexpr classinfo classes[] = {
  {"clipper", c_clipper, N_P | IS_CS | HAS_PCI, kv_clipper},
  {"jensen", c_jensen, N_P | IS_CS | HAS_ISA, kv_jensen},
  {"pelican", c_pelican, N_P | IS_CS, kv_pelican},
  {"sandpiper", c_sandpiper, N_P | IS_CS, kv_kn15},
  {"flamingo", c_flamingo, N_P | IS_CS, kv_kn15},
  {"ruby", c_ruby, N_P | IS_CS, kv_ruby},
  {"lance", c_lance, ON_CS, kv_lance_network},
  {"ev68cb", c_ev68cb, ON_CS, kv_alpha_cpu},
  {"ev6v", c_ev6v, ON_CS, kv_alpha_cpu},
  {"ev4", c_ev4, ON_CS, kv_alpha_cpu},
  {"ali", c_ali, IS_PCI | HAS_ISA, kv_ali},
  {"ali_ide", c_ali_ide, IS_PCI | HAS_DISK, kv_ali_ide},
  {"ali_usb", c_ali_usb, IS_PCI, kv_none},
  {"ali_pmu", c_ali_pmu, IS_PCI, kv_none},
  {"serial", c_serial, ON_CS, kv_serial},
  {"vga", c_vga, IS_PCI | ON_GUI, kv_vga},
  {"hx", c_hx, IS_TC | ON_GUI, kv_vga},
  {"s3", c_s3, IS_PCI | ON_GUI, kv_vga},
  {"number9_gxe", c_number9_gxe, IS_ISA | ON_CS | ON_GUI, kv_vga},
  {"gloria", c_gloria, IS_PCI | ON_GUI, kv_gloria},
  {"radeon", c_radeon, IS_PCI | ON_GUI, kv_radeon},
  {"powerstorm", c_powerstorm, IS_PCI | ON_GUI, kv_powerstorm},
  {"cirrus", c_cirrus, IS_PCI | ON_ISA | ON_GUI, kv_cirrus},
  {"dec21143", c_dec21143, IS_PCI, kv_dec21143},
  {"lsi53c1020", c_lsi53c1020, IS_PCI | HAS_DISK, kv_lsi53c1020},
  {"sym53c895", c_sym53c895, IS_PCI | HAS_DISK, kv_none},
  {"sym53c810", c_sym53c810, IS_PCI | HAS_DISK, kv_none},
  {"floppy", c_floppy, ON_CS | HAS_DISK, kv_none},
  {"tcds", c_tcds, ON_CS | HAS_DISK, kv_none},
  {"kdm70", c_kdm70, ON_CS | HAS_DISK, kv_none},
  {"file", c_file, IS_DISK, kv_disk_file},
  {"device", c_device, IS_DISK, kv_disk_device},
  {"ramdisk", c_ramdisk, IS_DISK, kv_disk_ram},
  {"null", c_gui_null, N_P | IS_GUI, kv_none},
  {"sdl", c_sdl, N_P | IS_GUI, kv_gui_sdl},
  {"win32", c_win32, N_P | IS_GUI, kv_gui_win32},
  {"X11", c_x11, N_P | IS_GUI, kv_gui_x11},
  {"mpu401", c_mpu401, IS_ISA | ON_CS, kv_mpu401},
  {"wss", c_wss, IS_ISA | ON_CS, kv_wss},
  {"aha1742", c_aha1742, IS_ISA | ON_CS | HAS_DISK, kv_aha1742},
  {"de422", c_de422, IS_ISA | ON_CS, kv_lance_network},
  {"es1370", c_es1370, IS_PCI, kv_es1370},
  {"es1371", c_es1371, IS_PCI, kv_es1371},
};

static constexpr classinfo unknown_class{};
static_assert(std::size(classes) == c_count - 1);

bool classinfo::is_system() const
{
	return (flags & IS_CS) != 0;
}

/**
 * Use the configured address as a one-slot range.
 **/
static ConfigSlotRange fixed_slot(const char* name, classid device)
{
	const std::string_view address(name);
	const auto pos = address.find_first_of("0123456789");
	unsigned bus, slot;
	if (pos == address.npos || !parse_bus_slot(address.substr(pos), bus, slot))
		FAILURE_1(Configuration, "Invalid fixed slot %s", name);
	return {address.substr(0, pos), bus, SLOT_FIXED, slot, slot, device, name};
}

const std::vector<ConfigSlotRange>& config_slot_ranges(classid board)
{
	static const struct
	{
		classid board;
		std::vector<ConfigSlotRange> ranges;
	} boards[] = {
		{c_clipper, {
			{"pci", 0, SLOT_EXPANSION, 1, 4},
			{"pci", 1, SLOT_EXPANSION, 1, 6},
			fixed_slot(PCI_SLOT_ALI, c_ali),
			fixed_slot(PCI_SLOT_IDE, c_ali_ide),
			fixed_slot(PCI_SLOT_PMU, c_ali_pmu),
			fixed_slot(PCI_SLOT_USB, c_ali_usb),
			{"isa", 0, SLOT_LOGICAL} // Clipper accepts ISA cards for compatibility.
		}},
		{c_jensen, {
			{"isa", 0, SLOT_LOGICAL},
			{"eisa", 0, SLOT_EXPANSION, 1, 15} // EISA cards also use isa0.N.
		}},
		{c_pelican,   {{"tc", 0, SLOT_EXPANSION, 0, 1}}},
		{c_sandpiper, {{"tc", 0, SLOT_EXPANSION, 0, 2}}},
		{c_flamingo,  {{"tc", 0, SLOT_EXPANSION, 0, 5}}},
		{c_ruby,      {fixed_slot("xmi0.4", c_kdm70)}}
	};
	static const std::vector<ConfigSlotRange> none;
	for (const auto& entry : boards)
		if (entry.board == board) return entry.ranges;
	return none;
}

const ConfigSlotRange* config_slot(classid board, std::string_view type, unsigned bus, unsigned slot)
{
	for (const auto& range : config_slot_ranges(board))
	{
		if (range.bus_type != type || range.bus != bus) continue;
		if (range.kind == SLOT_LOGICAL || (slot >= range.first && slot <= range.last)) return &range;
	}
	return nullptr;
}

std::string config_slot_name(std::string name)
{
	for (char& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
	unsigned bus, slot;
	if ((!name.compare(0, 3, "pci") || !name.compare(0, 3, "isa")) &&
		parse_bus_slot(std::string_view(name).substr(3), bus, slot))
		return name.substr(0, 3) + std::to_string(bus) + "." + std::to_string(slot);
	return name;
}

std::vector<ConfigDriveSlot> config_drive_slots(classid board, classid controller)
{
	unsigned channels = 1, targets = 8;
	switch (controller)
	{
	case c_ali_ide:
		return {{0, 0, "Primary master"}, {0, 1, "Primary slave"},
		        {1, 0, "Secondary master"}, {1, 1, "Secondary slave"}};
	case c_floppy:
		return {{0, 0, "Drive A", "SRM device: DVA0:"}, {0, 1, "Drive B", "SRM device: DVA1:"}};
	case c_kdm70:
		return {{0, 0, "Unit 0"}, {0, 1, "Unit 1"}};
	case c_tcds:
		if (board == c_sandpiper || board == c_flamingo) channels = 2;
		else if (board != c_pelican) return {};
		break;
	case c_sym53c895:
	case c_lsi53c1020: targets = 16; break;
	case c_sym53c810:
	case c_aha1742: break;
	default: return {};
	}

	std::vector<ConfigDriveSlot> slots;
	for (unsigned bus = 0; bus < channels; ++bus)
		for (unsigned id = 0; id < targets; ++id)
		{
			// AHA-1742A does not register its initiator as a target.
			ConfigDriveSlot slot{bus, id, "Target " + std::to_string(id)};
			slot.host = id == 7 && controller != c_aha1742;
			if (controller == c_tcds)
			{
				slot.label = (bus ? "DKB" : "DKA") + std::to_string(id * 100);
				slot.details = "SCSI target " + std::to_string(id);
			}
			slots.push_back(slot);
		}
	return slots;
}

ConfigDriveSlot* config_drive_slot(std::vector<ConfigDriveSlot>& slots, classid controller, const char* name)
{
	unsigned bus, unit;
	if (strncasecmp(name, "disk", 4) || !parse_bus_slot(name + 4, bus, unit)) return nullptr;
	for (auto& slot : slots)
	{
		if (slot.bus != bus || slot.unit != unit) continue;
		if ((controller == c_tcds || controller == c_kdm70) && strcasecmp(name, slot.name().c_str()))
			return nullptr;
		return &slot;
	}
	return nullptr;
}

int ConfigBoardLimits::memory_bits(const char* text) const
{
	if (!text) return default_bits;
	const char* end = text + strlen(text);
	int bits;
	const auto parsed = std::from_chars(text, end, bits);
	return parsed.ec == std::errc() && parsed.ptr == end && bits >= min_bits && bits <= max_bits ? bits : 0;
}

bool classinfo::is_display() const
{
	return (flags & ON_GUI) != 0;
}

bool classinfo::is_pci() const
{
	return (flags & IS_PCI) != 0;
}

bool classinfo::is_disk() const
{
	return (flags & IS_DISK) != 0;
}

static const classinfo& config_class(const char* name)
{
	if (name)
		for (const auto& entry : classes)
			if (!strcasecmp(name, entry.name)) return entry;
	return unknown_class;
}

const classinfo& registered_class(int id)
{
	for (const auto& entry : classes)
		if (static_cast<int>(entry.id) == id) return entry;
	return unknown_class;
}

const classinfo& registered_class(const char* name)
{
	return config_class(name && !strcasecmp(name, "tsunami") ? "clipper" : name);
}

bool CConfigurator::is_cpu_class(const char* value)
{
	const classid id = config_class(value).id;
	return id == c_ev4 || id == c_ev6v || id == c_ev68cb;
}

// A class that is also made as an ISA card is one when its name is an ISA slot.
bool is_isa_card(const classinfo& device, const char* name)
{
	return (device.flags & IS_ISA) || ((device.flags & ON_ISA) && !strncasecmp(name, "isa", 3));
}

static const IsaIoPorts* isa_card_ports(classid type)
{
	switch (type)
	{
	case c_wss:    return &wss_io_ports;
	case c_mpu401: return &mpu401_io_ports;
	default:       return nullptr;
	}
}

const char* CConfigurator::isa_card_config_error(const CConfigurator* card, const char* name,
	classid type, const char* io_port) const
{
	unsigned bus, slot;
	const auto& board = config_class(myValue);
	if (!(board.flags & IS_CS)) return "ISA slots must be direct children of the system";
	if (!parse_isa_slot(name, bus, slot))
		return "Name an ISA card isa<bus>.<slot> using decimal bus and slot numbers";
	if (board.id == c_clipper && bus != 0) return "The ES40 ISA bridge provides bus isa0";
	if (board.id == c_jensen && bus != 0) return "The Jensen EISA bridge provides bus isa0";
	const auto* ports = isa_card_ports(type);
	u16 port = 0;
	if (ports && !parse_isa_io_port(io_port, *ports, port))
		return type == c_wss ? "WSS io_port must be a decimal or hexadecimal address from 0 through 0xfff8" :
			"MPU-401 io_port must be a decimal or hexadecimal address from 0 through 0xfffe";
	for (int i = 0; i < iNumChildren; ++i)
	{
		CConfigurator* other = pChildren[i];
		unsigned other_bus, other_slot;
		if (other == card || !parse_isa_slot(other->myName, other_bus, other_slot) || bus != other_bus)
			continue;
		if (slot == other_slot) return "Two ISA cards use the same slot";
		const auto* other_ports = isa_card_ports(config_class(other->myValue).id);
		u16 other_port;
		if (ports && other_ports && parse_isa_io_port(other->get_text_value("io_port"), *other_ports, other_port) &&
			isa_io_ports_overlap({port, ports->count}, {other_port, other_ports->count}))
			return "ISA card I/O port ranges overlap on the same bus";
	}
	return nullptr;
}

const char* CConfigurator::isa_config_error() const
{
	bool has_cards = false;
	bool has_bridge = (config_class(myValue).flags & HAS_ISA) != 0;
	for (int i = 0; i < iNumChildren; ++i)
	{
		CConfigurator* child = pChildren[i];
		const classinfo& device = config_class(child->myValue);
		if (device.flags & HAS_ISA) has_bridge = true;
		if (is_isa_card(device, child->myName))
		{
			has_cards = true;
			if (const char* error = isa_card_config_error(child, child->myName, device.id, child->get_text_value("io_port")))
				return error;
		}
		else if (!strncasecmp(child->myName, "isa", 3) && isdigit((unsigned char)child->myName[3]))
			return "An ISA slot requires an ISA card";
		if (const char* error = child->isa_config_error()) return error;
	}
	if (has_cards && !has_bridge) return "ISA cards require an ISA bridge on this system";
	return nullptr;
}

void CConfigurator::warn_deprecated_sys0(FILE* output) const
{
	if (!legacy_tsunami)
		return;

	for (int repeat = 0; repeat < 3; ++repeat)
		fputs("!!!!!WARNING!!!!!\n"
		      "USING TSUNAMI AS THE SYS0 OPTION IS DEPRECATED AND WILL BE REMOVED IN THE JUNE 2027\n"
		      "USE SYS0 = CLIPPER FOR AN ES40 MACHINE INSTEAD\n"
		      "!!!!!WARNING!!!!!\n", output);
}

const char* CConfigurator::get_gui_name() const
{
#if defined(_WIN32) && !defined(CONFIGURATION_ONLY)
    // Audio follows the active GUI.
    const char* requested_gui = getenv("ES40_GUI");
    if (requested_gui && !strcasecmp(requested_gui, "win32")) return "win32";
#endif
    const CConfigurator* root = this;
    while (root->pParent) root = root->pParent;
    for (int i = 0; i < root->iNumChildren; ++i) {
        const CConfigurator* child = root->pChildren[i];
        for (const auto& entry : classes)
            if ((entry.flags & IS_GUI) && child->myValue &&
                !strcasecmp(child->myValue, entry.name)) return entry.name;
    }
    return nullptr;
}

/**
 * Determine what device this configurator represents, and instantiate it;
 * then call initialize for our children.
 **/
void CConfigurator::initialize(bool resume, CSuspendMedia* media)
{
	if (!pParent)
	{
		resume_startup = resume;
		if (const char* error = isa_config_error())
			FAILURE_1(Configuration, "%s", error);
#if defined(_WIN32) && !defined(CONFIGURATION_ONLY)
		// Serial-only children still need a shutdown endpoint.
		const char* managed_gui = getenv("ES40_GUI");
		if (managed_gui && !strcasecmp(managed_gui, "win32"))
		{
			bool has_gui = false;
			for (int i = 0; i < iNumChildren; ++i)
			{
				const char* value = pChildren[i]->get_myValue();
				if (!strcasecmp(value, "null") || !strcasecmp(value, "sdl") ||
					!strcasecmp(value, "win32") || !strcasecmp(value, "X11"))
					has_gui = true;
			}
			if (!has_gui)
			{
				if (iNumChildren >= CFG_MAX_CHILDREN)
					FAILURE(Configuration, "No room for the managed GUI configuration");
				// Names must outlive the parsed configuration.
				static char gui_name[] = "gui", gui_value[] = "win32";
				auto* gui = new CConfigurator(this, gui_name, gui_value, nullptr, 0);
				for (int i = iNumChildren; i > 0; --i) pChildren[i] = pChildren[i - 1];
				pChildren[0] = gui;
				++iNumChildren;
			}
		}
#endif
		// Bind the host GUI before constructing boards with integrated or plug-in displays.
		for (bool gui_first : { true, false })
			for (int i = 0; i < iNumChildren; ++i)
				if (bool(config_class(pChildren[i]->myValue).flags & IS_GUI) == gui_first)
					pChildren[i]->initialize(resume, media);
		resume_startup = false;
		return;
	}

	int     i = 0;
	int     pcibus = 0;
	int     pcidev = 0;
	int     idedev = 0;
	int     idebus = 0;
	int     fdcbus = 0;
	char* pt;

	const classinfo* device = &config_class(myValue);
	myClassId = device->id;
	myFlags = device->flags;
	if (is_resuming() && (myFlags & IS_CS) && myClassId != c_clipper)
		FAILURE(Configuration, "Resume requires an ES40 (Clipper) configuration");
	if (myClassId == c_none)
		FAILURE_2(Configuration, "Class %s for %s not known", myValue, myName);
	// Board checks cover fixed devices; both IOCTL boards share the LANCE check, and option cards use the bus.
	std::vector<CConfigurator*> board_devices;
	if (myFlags & IS_CS)
		for (int child = 0; child < iNumChildren; ++child) {
			auto* entry = pChildren[child];
			const auto& type = config_class(entry->myValue);
			if ((myClassId == c_pelican || myClassId == c_sandpiper) && !strcasecmp(entry->myName, "onboard.net0")) {
				if (type.id != c_lance)
					FAILURE(Configuration, "onboard.net0 is a LANCE controller");
				continue;
			}
			if (!(type.flags & IS_TC))
				board_devices.push_back(entry);
		}

	if (myClassId == c_clipper || myClassId == c_jensen)
	{
		const auto limits = config_board_limits(myClassId);
		int cpus = 0;
		for (auto* child : board_devices) {
			if (!is_cpu_class(child->myValue)) continue;
			if (config_class(child->myValue).id != limits.cpu)
				FAILURE_2(Configuration, "Class %s is unavailable on %s", child->myValue, myValue);
			++cpus;
		}
		if (myClassId == c_jensen && cpus != limits.max_cpus)
			FAILURE(Configuration, "Jensen requires one EV4 CPU");
		if (!cpus || cpus > limits.max_cpus)
			FAILURE(Configuration, "Clipper requires one to four EV68CB CPUs");
	}
	if (myClassId == c_sandpiper || myClassId == c_flamingo)
	{
		const char* board = myClassId == c_sandpiper ? "Sandpiper" : "Flamingo";
		unsigned cpus = 0, comm = 0, printer = 0, controllers = 0;
		for (auto* child : board_devices) {
			const auto id = config_class(child->myValue).id;
			const bool comm_port = !strcasecmp(child->myName, "onboard.scc0.b");
			const bool printer_port = !strcasecmp(child->myName, "onboard.scc1.b");
			if (comm_port || printer_port) {
				if (id != c_serial || child->iNumChildren)
					FAILURE_1(Configuration, "%s SCC ports require serial without child devices", board);
				if (comm_port) ++comm;
				else ++printer;
			} else if (id == c_ev4) ++cpus;
			else if (id == c_tcds) ++controllers;
			else FAILURE_2(Configuration, "Class %s is unavailable on %s", child->myValue, board);
		}
		if (controllers > 1)
			FAILURE_1(Configuration, "%s accepts only one onboard scsi0=tcds", board);
		if (cpus != 1 || comm > 1 || printer > 1)
			FAILURE_1(Configuration, "%s requires one EV4 CPU and accepts one onboard.scc0.b and one onboard.scc1.b", board);
		const bool direct_srm = get_bool_value("boot.direct_srm", false);
		const char* srom = get_text_value("rom.srom");
		if (direct_srm && srom)
			FAILURE_1(Configuration, "Choose either %s boot.direct_srm or rom.srom", board);
		if (!direct_srm && (!srom || !*srom))
			FAILURE_2(Configuration, "%s cold boot requires the 64 KiB %s CPU EPROM dump (rom.srom)",
				board, myClassId == c_sandpiper ? "400/400S" : "500/500S");
	}
	if (myClassId == c_ruby)
	{
		unsigned cpus = 0, ports = 0;
		for (int n = 0; n < iNumChildren; ++n) {
			auto* child = pChildren[n];
			const auto id = config_class(child->myValue).id;
			if (!strcasecmp(child->myName, "onboard.scc0.a")) {
				if (id != c_serial || child->iNumChildren)
					FAILURE(Configuration, "Ruby onboard.scc0.a requires a serial terminal");
				++ports;
			} else if (!strcasecmp(child->myName, "xmi0.4")) {
				if (id != c_kdm70 || find_direct_child("xmi0.4") != child)
					FAILURE(Configuration, "Ruby accepts only one xmi0.4=kdm70");
			} else if (id == c_ev4 || id == c_ev6v) {
				++cpus;
			} else {
				FAILURE_1(Configuration, "Class %s is unavailable on Ruby", child->myValue);
			}
		}
		if (!cpus || cpus > unsigned(config_board_limits(c_ruby).max_cpus) || ports > 1)
			FAILURE(Configuration, "Ruby requires one to six CPUs and at most one onboard.scc0.a");
		auto* first = find_direct_child("cpu0");
		for (unsigned i = 0; i < cpus; ++i) {
			auto* cpu = find_direct_child(("cpu" + std::to_string(i)).c_str());
			if (!cpu || config_class(cpu->myValue).id != config_class(first->myValue).id)
				FAILURE(Configuration, "Ruby requires matching CPUs numbered consecutively from cpu0");
		}
		const char* srom = get_text_value("rom.srom");
		if (!srom || !*srom)
			FAILURE(Configuration, "Ruby requires rom.srom");
	}
	if (myClassId == c_pelican)
	{
		unsigned cpus = 0, controllers = 0, serial = 0;
		for (auto* child : board_devices) {
			const auto id = config_class(child->myValue).id;
			const bool comm_port = !strcasecmp(child->myName, "onboard.scc0.b");
			if (comm_port != (id == c_serial) || (comm_port && child->iNumChildren))
				FAILURE(Configuration, "Name the Pelican communications port onboard.scc0.b=serial without child devices");
			if (id == c_ev4) ++cpus;
			else if (id == c_tcds) ++controllers;
			else if (id == c_serial) ++serial;
			else FAILURE_1(Configuration, "Class %s is unavailable on Pelican", child->myValue);
		}
		if (cpus != 1 || controllers > 1)
			FAILURE(Configuration, "Pelican requires one EV4 CPU and accepts one onboard scsi0=tcds");
		if (serial > 1)
			FAILURE(Configuration, "Pelican accepts only one onboard.scc0.b=serial");
	}
	if (myClassId == c_hx && iNumChildren)
		FAILURE(Configuration, "HX does not accept child devices");
	if (myClassId == c_lance)
	{
		const auto board = pParent->get_class_id();
		if ((board != c_pelican && board != c_sandpiper) || strcasecmp(myName, "onboard.net0") || iNumChildren)
			FAILURE(Configuration, "Name the onboard Pelican or Sandpiper Ethernet controller onboard.net0=lance without child devices");
		if (pParent->find_direct_child(myName) != this)
			FAILURE(Configuration, "Only one onboard.net0=lance is allowed");
	}
	if (myClassId == c_kdm70)
	{
		if (pParent->get_class_id() != c_ruby)
			FAILURE(Configuration, "KDM70 requires Ruby");
		for (int i = 0; i < iNumChildren; ++i) {
			const char* name = pChildren[i]->myName;
			if (!(config_class(pChildren[i]->myValue).flags & IS_DISK) ||
				(strcasecmp(name, "disk0.0") && strcasecmp(name, "disk0.1")))
				FAILURE(Configuration, "KDM70 accepts disk0.0 and disk0.1");
			if (find_direct_child(name) != pChildren[i])
				FAILURE_1(Configuration, "Duplicate KDM70 unit %s", name);
		}
	}
	if (myClassId == c_tcds)
	{
		const auto board = pParent->get_class_id();
		const bool dual_channel = board == c_sandpiper || board == c_flamingo;
		if ((board != c_pelican && !dual_channel) || strcasecmp(myName, "scsi0"))
			FAILURE(Configuration, "Name the onboard Pelican, Sandpiper or Flamingo SCSI controller scsi0=tcds");
		const char last_bus = dual_channel ? '1' : '0';
		unsigned targets = 0;
		for (int child = 0; child < iNumChildren; ++child) {
			const char* name = pChildren[child]->myName;
			if (!(config_class(pChildren[child]->myValue).flags & IS_DISK) || strncasecmp(name, "disk", 4) ||
				name[4] < '0' || name[4] > last_bus || name[5] != '.' || name[6] < '0' || name[6] > '6' || name[7])
				FAILURE_2(Configuration, "TCDS target %s must be disk0.0 through disk0.6%s", name,
					dual_channel ? " or disk1.0 through disk1.6" : "");
			const unsigned bit = 1u << (8 * (name[4] - '0') + (name[6] - '0'));
			if (targets & bit) FAILURE_1(Configuration, "Duplicate TCDS SCSI target %s", name);
			targets |= bit;
		}
	}

#if defined(_WIN32) && !defined(CONFIGURATION_ONLY)
	// Override the GUI in memory.
	const char* requested_gui = getenv("ES40_GUI");
	if ((myFlags & IS_GUI) && requested_gui && !strcasecmp(requested_gui, "win32"))
	{
		device = &config_class("win32");
		myClassId = device->id;
		myFlags = device->flags;
	}
#endif

	// An ISA slot name selects the ISA form of the card; the slot stands in for the PCI position.
	if (is_isa_card(*device, myName))
	{
		unsigned bus, slot;
		if (!parse_isa_slot(myName, bus, slot))
			FAILURE_1(Configuration, "Name an ISA card isa<bus>.<slot>, not %s", myName);
		myFlags = (myFlags & ~IS_PCI) | IS_ISA;
		pcibus = bus;
		pcidev = slot;
	}

#ifndef CONFIGURATION_ONLY
	// Warn about configuration values this device class does not read;
	// they have no effect and should be removed from the config file.
	if (device->known_values)
	{
		for (int v = 0; v < iNumValues; v++)
		{
			bool recognized = false;
			for (const char* const* k = device->known_values; *k; k++)
			{
				if (!strcasecmp(pValues[v].name, *k))
				{
					recognized = true;
					break;
				}
			}

			if (!recognized)
				printf("%%SYS-W-UNKNOWNCFG: %s(%s): \"%s\" is not a recognized "
					"configuration value for this device; it has been ignored "
					"and should be removed from the configuration file.\n",
					myName, myValue, pValues[v].name);
		}
	}
#endif

	if (myFlags & N_P)
	{
		if (pParent->get_flags())
			FAILURE_2(Configuration, "Class %s for %s needs a parent", myValue, myName);
	}

	const bool aha_floppy = myClassId == c_floppy && pParent->get_class_id() == c_aha1742;
	if ((myFlags & ON_CS) && !aha_floppy)
	{
		if (!(pParent->get_flags() & IS_CS))
			FAILURE_2(Configuration, "Class %s for %s needs a chipset parent",
				myValue, myName);
		if (pParent->get_class_id() == c_jensen && !(myFlags & IS_ISA) &&
			myClassId != c_ev4 && myClassId != c_serial)
			FAILURE_2(Configuration, "Class %s for %s is unavailable on Jensen", myValue, myName);
		if (pParent->get_class_id() == c_clipper && (myClassId == c_ev4 || myClassId == c_ev6v))
			FAILURE_2(Configuration, "Class %s for %s is unavailable on Clipper", myValue, myName);
	}

	unsigned tc_number = 0;
	if (myFlags & IS_TC)
	{
		if (!(pParent->get_flags() & IS_CS) || strncasecmp(myName, "tc", 2))
			FAILURE_1(Configuration, "Name the %s card tc<slot> under the system", myValue);
		const char* end = myName + strlen(myName);
		const auto slot = std::from_chars(myName + 2, end, tc_number);
		if (slot.ec != std::errc() || slot.ptr != end || (myName[2] == '0' && myName[3]))
			FAILURE_1(Configuration, "Invalid TURBOchannel slot %s", myName);
		if (pParent->find_direct_child(myName) != this)
			FAILURE_1(Configuration, "Two TURBOchannel cards use the same slot %s", myName);
	}
	else if ((pParent->get_flags() & IS_CS) && !strncasecmp(myName, "tc", 2) && isdigit((unsigned char)myName[2]))
		FAILURE_1(Configuration, "%s requires a TURBOchannel card", myName);

	if (myFlags & ON_GUI)
	{
#ifndef CONFIGURATION_ONLY
		if (!bx_gui)
			FAILURE_2(Configuration, "Class %s for %s needs a GUI", myValue, myName);
#endif
	}

	if (myFlags & IS_GUI)
	{
#ifndef CONFIGURATION_ONLY
		if (bx_gui)
			FAILURE_2(Configuration, "Class %s for %s already found a gui", myValue,
				myName);
#endif
	}

	if (myFlags & IS_PCI)
	{
		if (strncasecmp(myName, "pci", 3))
			FAILURE_2(Configuration,
				"Name %s for class %s should be pci<bus>.<device>", myName,
				myValue);
		if (!(pParent->get_flags() & HAS_PCI))
		{
			FAILURE_2(Configuration,
				"Class %s for %s should have a pci-bus capable parent device", myValue,
				myName);
		}

		pt = &myName[3];
		pcibus = atoi(pt);
		pt = strchr(pt, '.');
		if (!pt)
			FAILURE_2(Configuration,
				"Name %s for class %s should be pci<bus>.<device>", myName,
				myValue);
		pt++;
		pcidev = atoi(pt);

		// Validate PCI slot assignments. On the Tsunami chipset, certain
		// pci0 slots are reserved for system-internal devices. Placing an
		// add-in device on one of those slots causes the SRM firmware to
		// malfunction (e.g. SCSI disks not detected, device conflicts).
		if (pcibus == 0)
		{
			bool is_system_device = (myClassId == c_ali
				|| myClassId == c_ali_ide
				|| myClassId == c_ali_usb
				|| myClassId == c_ali_pmu);
			if (!is_system_device)
			{
				if (pcidev == 0)
					FAILURE_2(Configuration,
						"%s (%s): PCI slot pci0.0 is reserved and cannot be "
						"used for add-in devices. Use pci0.1 through pci0.4",
						myName, myValue);
				if (pcidev == 7 || pcidev == 15 || pcidev == 17 || pcidev == 19)
					FAILURE_3(Configuration,
						"%s (%s): PCI slot pci0.%d is reserved for a "
						"system-internal device. Use pci0.1 through pci0.4 "
						"for add-in devices",
						myName, myValue, pcidev);
			}
		}
	}

	if (myClassId == c_floppy)
	{
		if (strncasecmp(myName, "fdc", 3))
			FAILURE_2(Configuration,
				"Name %s for class %s should be fdc<bus>", myName,
				myValue);

		pt = &myName[3];
		fdcbus = atoi(pt);
	}

	if (myFlags & IS_DISK)
	{
		if (strncasecmp(myName, "disk", 4))
			FAILURE_2(Configuration,
				"Name %s for class %s should be disk<bus>.<device>", myName,
				myValue);
		if (!(pParent->get_flags() & HAS_DISK))
		{
			FAILURE_2(Configuration,
				"Class %s for %s should have a disk-controller parent device", myValue,
				myName);
		}

		pt = &myName[4];
		idebus = atoi(pt);
		pt = strchr(pt, '.');
		if (!pt)
			FAILURE_2(Configuration,
				"Name %s for class %s should be disk<bus>.<device>", myName,
				myValue);
		pt++;
		idedev = atoi(pt);
	}

#ifndef CONFIGURATION_ONLY
	std::optional<TurboChannel::Slot> tc_slot;
	if (myFlags & IS_TC)
	{
		auto* bus = static_cast<CSystem*>(pParent->get_device())->turbochannel();
		if (!bus)
			FAILURE_1(Configuration, "No TURBOchannel bus provides slot %s", myName);
		tc_slot.emplace(bus->option_slot(tc_number));
	}

	int number;
	switch (myClassId)
	{
	case c_clipper:
	case c_jensen:
	case c_pelican:
	case c_sandpiper:
	case c_flamingo:
	case c_ruby:
	{
		CSystem* system;
		if (myClassId == c_clipper)
		{
			warn_deprecated_sys0();
			system = new Tsunami(this);
		}
		else if (myClassId == c_jensen)
			system = new Jensen(this);
		else if (myClassId == c_pelican)
			system = new Pelican(this);
		else if (myClassId == c_sandpiper)
			system = new Sandpiper(this);
		else if (myClassId == c_flamingo)
			system = new Flamingo(this);
		else
			system = new Ruby(this);
		myDevice = system;
		system->attach_board_devices(this);
		break;
	}

	case c_ev68cb:
		myDevice = new CAlphaCPU(this, (CSystem*)pParent->get_device(), kEv68CBProfile);
		break;
	case c_ev6v:
		// Ruby creates these processors with their LSB modules at serial reset.
		if (pParent->get_class_id() == c_ruby) break;
		[[fallthrough]];
	case c_ev4:
		myDevice = new CAlphaCPU(this, (CSystem*)pParent->get_device(), kEv4Profile);
		break;
	case c_kdm70:
		myDevice = static_cast<CDiskController*>(new CKDM70(this, static_cast<CSystem*>(pParent->get_device())));
		break;
	case c_tcds:
	{
		auto* system = static_cast<CSystem*>(pParent->get_device());
		if (pParent->get_class_id() == c_sandpiper)
			myDevice = &static_cast<Sandpiper*>(system)->scsi_controller();
		else if (pParent->get_class_id() == c_flamingo)
			myDevice = &static_cast<Flamingo*>(system)->scsi_controller();
		else
			myDevice = &static_cast<Pelican*>(system)->scsi_controller();
		break;
	}
	case c_hx:
		myDevice = new HX(this, *tc_slot, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_ali:
	{
		auto* system = static_cast<CSystem*>(pParent->get_device());
		auto* bridge = new CAliM1543C(this, system, pcibus, pcidev);
		myDevice = bridge;
		new CPort80(this, system);
		new CKeyboard(this, system);
		auto* dma = new CDMA(this, system, *bridge);
		bridge->bind_dma(*dma);
		system->register_isa_bus(0, *bridge);
		break;
	}

	case c_floppy:
		/* For disk controllers, myDevice points to the
		 * CDiskController part of the class as it's used
		 * to register disks to.
		 */
		if (aha_floppy) {
			auto* card = static_cast<AHA1742*>(static_cast<CDiskController*>(pParent->get_device()));
			myDevice = card->floppy_controller();
		} else
			myDevice = (CDiskController*) new CFloppyController(this, (CSystem*)pParent->get_device(), fdcbus);
		break;

	case c_ali_ide:
		/* For disk controllers, myDevice points to the
		 * CDiskController part of the class as it's used
		 * to register disks to.
		 */
		myDevice = (CDiskController*) new CAliM1543C_ide(this, (CSystem*)pParent->get_device(),
			pcibus, pcidev);
		break;

	case c_ali_usb:
		myDevice = new CAliM1543C_usb(this, (CSystem*)pParent->get_device(),
			pcibus, pcidev);
		break;

	case c_ali_pmu:
		myDevice = new CAliM1543C_pmu(this, (CSystem*)pParent->get_device(),
			pcibus, pcidev);
		break;

	case c_number9_gxe:
		myDevice = new NumberNineGXE(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_vga:
		myDevice = new CGenericVGA(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_s3:
		myDevice = new CS3Trio64(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_gloria:
		myDevice = new CGloriaSynergy(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_radeon:
		myDevice = new CRadeon7500(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

	case c_powerstorm:
		myDevice = new CPowerStorm3xx(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev, bx_gui->display_for_output(get_device_path(), 0));
		break;

		// i broke this, my bad. To be restored in the future. 
	case c_cirrus:
	{
		CSystem* const system = (CSystem*)pParent->get_device();
		bx_gui_c& display = bx_gui->display_for_output(get_device_path(), 0);
		const char* model = get_text_value("model", "GD5430");
		// GD5430 and GD5446 are PCI chips; an ISA slot takes GD5401, GD5428 or AVGA1.
		if ((myFlags & IS_ISA) && (!strcasecmp(model, "GD5430") || !strcasecmp(model, "GD5446")))
			FAILURE_2(Configuration, "cirrus model %s is a PCI chip and cannot sit in %s", model, myName);
		const std::string tag = get_device_path();
		if (!strcasecmp(model, "GD5401"))
			myDevice = new cirrus_gd5401_vga_device(
				machine_config(this, system, pcibus, pcidev, display, 0), tag.c_str(), nullptr);
		else if (!strcasecmp(model, "GD5428"))
			myDevice = new cirrus_gd5428_vga_device(
				machine_config(this, system, pcibus, pcidev, display, 1), tag.c_str(), nullptr);
		else if (!strcasecmp(model, "GD5430"))
			myDevice = new cirrus_gd5430_vga_device(
				machine_config(this, system, pcibus, pcidev, display, 2), tag.c_str(), nullptr);
		else if (!strcasecmp(model, "GD5446"))
			myDevice = new cirrus_gd5446_vga_device(
				machine_config(this, system, pcibus, pcidev, display, 3), tag.c_str(), nullptr);
		else if (!strcasecmp(model, "AVGA1"))
			myDevice = new cirrus_gd5401_vga_device(
				machine_config(this, system, pcibus, pcidev, display, 4), tag.c_str(), nullptr);
		else FAILURE_1(Configuration,
			"cirrus model must be GD5401, GD5428, GD5430, GD5446 or AVGA1 (got %s)", model);
		break;
	}
	case c_wss:
	case c_mpu401:
	{
		auto* system = static_cast<CSystem*>(pParent->myDevice);
		unsigned bus, slot;
		u16 port;
		if (!parse_isa_slot(myName, bus, slot) ||
			!parse_isa_io_port(get_text_value("io_port"), *isa_card_ports(myClassId), port))
			FAILURE_1(Configuration, "Invalid ISA slot or io_port for %s", myName);
		auto* owner = system->isa_bus(bus);
		if (!owner) FAILURE_1(Configuration, "No ISA bridge provides bus isa%u", bus);
		if (myClassId == c_wss)
			myDevice = new CWSS(this, system, *owner, port);
		else
		{
#ifdef _WIN32
			myDevice = new CMPU401(this, system, *owner, port);
#else
			FAILURE(Configuration, "MPU-401 MIDI output requires a Windows host");
#endif
		}
		break;
	}
	case c_de422:
	case c_aha1742:
	{
		auto* system = static_cast<CSystem*>(pParent->myDevice);
		unsigned bus, slot;
		if (!parse_isa_slot(myName, bus, slot))
			FAILURE_1(Configuration, "Invalid slot for %s", myName);
		// The card identifies itself by slot, which only an EISA bus provides.
		auto* eisa = dynamic_cast<EISABus*>(system->isa_bus(bus));
		if (!eisa) FAILURE_1(Configuration, "%s needs an EISA slot", myName);
		if (myClassId == c_de422) {
			myDevice = new DE422(this, system, *eisa, slot);
			break;
		}
		// J6 selects primary or secondary diskette ports and can disable the controller (Adaptec TRM, p. 3-15).
		const char* setting = get_text_value("floppy", "primary");
		const bool enabled = strcasecmp(setting, "disabled") != 0;
		const bool secondary = !strcasecmp(setting, "secondary");
		if (enabled && !secondary && strcasecmp(setting, "primary"))
			FAILURE_1(Configuration, "AHA-1742A floppy must be primary, secondary or disabled (got %s)", setting);
		CConfigurator* floppy = nullptr;
		for (int i = 0; i < iNumChildren; ++i) {
			auto* child = pChildren[i];
			if (strcasecmp(child->myValue, "floppy")) continue;
			if (!enabled || floppy || strcasecmp(child->myName, "fdc0"))
				FAILURE_1(Configuration, "%s accepts one fdc0=floppy child with its floppy jumper enabled", myName);
			floppy = child;
		}
		if (enabled && !floppy) {
			if (iNumChildren >= CFG_MAX_CHILDREN) FAILURE(Configuration, "No room for the AHA-1742A floppy controller");
			static char fdc_name[] = "fdc0", fdc_class[] = "floppy";
			floppy = new CConfigurator(this, fdc_name, fdc_class, nullptr, 0);
			pChildren[iNumChildren++] = floppy;
		}
		// As with the other disk controllers, myDevice is the CDiskController part that disks register with.
		myDevice = static_cast<CDiskController*>(new AHA1742(this, system, *eisa, slot, floppy, secondary));
		break;
	}
	case c_es1370:
		myDevice = new CES1370(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev);
		break;
	case c_es1371:
		myDevice = new CES1371(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev);
		break;

	case c_dec21143:
		myDevice = new CDEC21143(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev);
		break;

	case c_lsi53c1020:
		/* For disk controllers, myDevice points to the
		 * CDiskController part of the class as it's used
		 * to register disks to.
		 */
		myDevice = (CDiskController*) new CLSI53C1020(this,
			(CSystem*)pParent->get_device(), pcibus, pcidev);
		break;

	case c_sym53c895:
		/* For disk controllers, myDevice points to the
		 * CDiskController part of the class as it's used
		 * to register disks to.
		 */
		myDevice = (CDiskController*) new CSym53C895(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev);
		break;

	case c_sym53c810:
		/* For disk controllers, myDevice points to the
		 * CDiskController part of the class as it's used
		 * to register disks to.
		 */
		myDevice = (CDiskController*) new CSym53C810(this, (CSystem*)pParent->get_device(), pcibus,
			pcidev);
		break;

	case c_file:
		myDevice = new CDiskFile(this, theSystem,
			(CDiskController*)pParent->get_device(), idebus, idedev, media);
		break;

	case c_device:
		if (is_resuming()) FAILURE(Configuration, "Cannot resume with a physical disk");
		myDevice = new CDiskDevice(this, theSystem,
			(CDiskController*)pParent->get_device(),
			idebus, idedev);
		break;

	case c_ramdisk:
		myDevice = new CDiskRam(this, theSystem,
			(CDiskController*)pParent->get_device(), idebus,
			idedev);
		break;

	case c_serial:
		if (pParent->get_class_id() == c_ruby)
			break;
		if (pParent->get_class_id() == c_pelican || pParent->get_class_id() == c_sandpiper || pParent->get_class_id() == c_flamingo)
			break; // Dec3000IOCTL attaches each terminal to its fitted SCC.
		if (pParent->get_class_id() == c_jensen)
		{
			if (strcasecmp(myName, "serial0") && strcasecmp(myName, "serial1"))
				FAILURE_1(Configuration, "Jensen serial port %s must be named serial0 or serial1", myName);
			auto* system = static_cast<CSystem*>(pParent->get_device());
			auto& port = static_cast<Jensen*>(system)->serial_port(myName[6] - '0');
			port.configure_terminal(this);
			myDevice = &port;
			break;
		}
		number = 0;
		if (!strncasecmp(myName, "serial", 6))
		{
			pt = &myName[6];
			number = atoi(pt);
		}

		myDevice = new CSerial(this, (CSystem*)pParent->get_device(), number);
		break;

	case c_gui_null:
		PLUG_load_plugin(this, null);
		break;

	case c_sdl:
#if defined(HAVE_SDL)
		PLUG_load_plugin(this, sdl);
#else
		FAILURE_2(Configuration,
			"Class %s for %s needs compilation with SDL support", myValue,
			myName);
#endif
		break;

	case c_win32:
#if defined(_WIN32)
		PLUG_load_plugin(this, win32);
#else
		FAILURE_2(Configuration, "Class %s for %s needs a Win32 platform", myValue,
			myName);
#endif
		break;

	case c_x11:
#if defined(HAVE_X11)
		PLUG_load_plugin(this, x11);
#else
		FAILURE_2(Configuration, "Class %s for %s needs an X11 platform", myValue,
			myName);
#endif
		break;

	case c_lance:
		// Dec3000IOCTL reads this block when initializing the fitted Ethernet hardware.
		break;
	case c_none:
		break;

	default:
		FAILURE_1(Configuration, "Enum case not handled: %i", myClassId);
		break;
	}

	// The ES40 has a built-in 3.5-inch 1.44 MB drive A; Jensen connects drive A to the AHA-1742A (EK-A0636-TM, Table 5-2).
	if (myClassId == c_floppy && fdcbus == 0)
	{
		bool have_drive_a = false;
		for (i = 0; i < iNumChildren; i++)
		{
			int disk_bus;
			int disk_device;
			char trailing;
			const char* disk_name = pChildren[i]->get_myName();
			if (!strncasecmp(disk_name, "disk", 4) &&
				sscanf(disk_name + 4, "%d.%d%c",
				&disk_bus, &disk_device, &trailing) == 2 &&
				disk_bus == 0 && disk_device == 0)
			{
				have_drive_a = true;
				break;
			}
		}

		if (!have_drive_a)
		{
			if (iNumChildren >= CFG_MAX_CHILDREN)
				FAILURE(Configuration,
					"No room to add the built-in floppy drive A");

			printf("%%SYS-I-DEFAULTFLOPPY: disk0.0 is not configured; "
				"adding the built-in 3.5-inch %sdrive with no media.\n", aha_floppy ? "" : "1.44 MB ");

			char* dname;
			CHECK_ALLOCATION(dname = (char*)malloc(8));
			strcpy(dname, "disk0.0");
			char* dvalue;
			CHECK_ALLOCATION(dvalue = (char*)malloc(5));
			strcpy(dvalue, "file");
			char dtext[] = "";
			CConfigurator* drive_a = new CConfigurator(this, dname, dvalue,
				dtext, 0);
			for (i = iNumChildren; i > 0; i--)
				pChildren[i] = pChildren[i - 1];
			pChildren[0] = drive_a;
			iNumChildren++;
		}
	}

	// Synthesize mandatory system hardware omitted from the configuration.
	// Missing serial ports use null_attach (bit-bucket) mode; the IDE and
	// floppy controllers are chipset integrated and always exist.
	if (myClassId == c_clipper)
	{
		bool have_serial[2] = { false, false };
		bool have_ide = false;
		bool have_fdc0 = false;
		for (i = 0; i < iNumChildren; i++)
		{
			if (!strcasecmp(pChildren[i]->get_myValue(), "serial"))
			{
				number = 0;
				if (!strncasecmp(pChildren[i]->get_myName(), "serial", 6))
					number = atoi(&pChildren[i]->get_myName()[6]);
				if (number >= 0 && number < 2)
					have_serial[number] = true;
			}
			else if (!strcasecmp(pChildren[i]->get_myValue(), "ali_ide"))
			{
				have_ide = true;
			}
			else if (!strcasecmp(pChildren[i]->get_myValue(), "floppy") &&
				!strncasecmp(pChildren[i]->get_myName(), "fdc", 3) &&
				atoi(&pChildren[i]->get_myName()[3]) == 0)
			{
				have_fdc0 = true;
			}
		}

		if (!have_ide)
		{
			if (iNumChildren >= CFG_MAX_CHILDREN)
				FAILURE(Configuration,
					"No room to add the default IDE controller configuration");

			printf("%%SYS-I-DEFAULTIDE: IDE controller is not configured; "
				"adding the built-in controller at pci0.15 with no drives.\n");

			char* ide_name;
			CHECK_ALLOCATION(ide_name = (char*)malloc(9));
			strcpy(ide_name, "pci0.15");
			char* ide_value;
			CHECK_ALLOCATION(ide_value = (char*)malloc(8));
			strcpy(ide_value, "ali_ide");
			char ide_text[] = "";
			pChildren[iNumChildren++] = new CConfigurator(this, ide_name,
				ide_value, ide_text, 0);
		}

		if (!have_fdc0)
		{
			if (iNumChildren >= CFG_MAX_CHILDREN)
				FAILURE(Configuration,
					"No room to add the default fdc0 configuration");

			printf("%%SYS-I-DEFAULTFDC: fdc0 is not configured; "
				"adding the built-in floppy controller.\n");

			char* fname;
			CHECK_ALLOCATION(fname = (char*)malloc(5));
			strcpy(fname, "fdc0");
			char* fvalue;
			CHECK_ALLOCATION(fvalue = (char*)malloc(7));
			strcpy(fvalue, "floppy");
			char ftext[] = "";
			pChildren[iNumChildren++] = new CConfigurator(this, fname, fvalue,
				ftext, 0);
		}

		for (number = 0; number < 2; number++)
		{
			if (have_serial[number])
				continue;

			if (iNumChildren >= CFG_MAX_CHILDREN)
				FAILURE_1(Configuration,
					"No room to add default configuration for serial%d", number);

			printf("%%SYS-W-NOSERIAL: serial%d is not configured; "
				"defaulting to null_attach mode.\n", number);

			char* sname = (char*)malloc(8);
			sprintf(sname, "serial%d", number);
			char* svalue = (char*)malloc(7);
			strcpy(svalue, "serial");
			char stext[] = "null_attach=true;";
			pChildren[iNumChildren++] = new CConfigurator(this, sname, svalue,
				stext, strlen(stext));
		}
	}

	// ISA cards need their bridge even when their slots appear first in the file.
	std::vector<CConfigurator*> isa_cards;
	for (i = 0; i < iNumChildren; i++)
	{
		auto* child = pChildren[i];
		if ((myFlags & IS_CS) && is_isa_card(config_class(child->myValue), child->myName))
			isa_cards.push_back(child);
		else
			child->initialize(resume, media);
	}
	for (auto* card : isa_cards) card->initialize(resume, media);

	if (myFlags & IS_CS)
		((CSystem*)myDevice)->init();
#else
	// Check nested placement without creating devices or adding defaults.
	for (int child = 0; child < iNumChildren; ++child)
		pChildren[child]->initialize();
#endif // !CONFIGURATION_ONLY
}

#ifndef CONFIGURATION_ONLY
/** Confirm Clipper's console selection before the devices finish initialization. **/
bool CConfigurator::has_graphics_console() const
{
	if (myClassId != c_clipper) return false;
	bool graphics = false;
	CConfigurator* card = nullptr;
	for (int i = 0; i < iNumChildren; ++i)
	{
		auto* device = pChildren[i];
		if (device->myClassId == c_ali && !strcasecmp(device->myName, PCI_SLOT_ALI))
			graphics = device->get_bool_value("vga_console");
		if (!(device->myFlags & ON_GUI)) continue;
		if (card || !device->myDevice || strncasecmp(device->myName, "pci0.", 5)) return false;
		card = device;
	}
	if (!graphics || !card) return false;
	switch (card->myClassId)
	{
	case c_vga: case c_s3: case c_cirrus: return true;
	case c_powerstorm:
		if (!card->get_bool_value("vga_enabled", true)) return false;
		[[fallthrough]];
	case c_gloria: case c_radeon: return *card->get_text_value("rom", "") != 0;
	default: return false;
	}
}

bool CConfigurator::supports_suspend() const
{
	if (myClassId != c_clipper) return false;
	int cpus = 0, displays = 0;
	bool serial_console = false;
	for (int i = 0; i < iNumChildren; ++i)
	{
		const auto* device = pChildren[i];
		switch (device->myClassId)
		{
		case c_ev68cb: ++cpus; break;
		case c_s3: ++displays; break;
		case c_serial:
			// Omitted ports are synthesized with null_attach.
			if (device->myDevice && static_cast<const CSerial*>(device->myDevice)->has_console_listener())
				serial_console = true;
			break;
		case c_ali: case c_ali_usb: case c_ali_pmu: break;
		case c_floppy: case c_ali_ide:
			for (int j = 0; j < device->iNumChildren; ++j)
				if (device->pChildren[j]->myClassId != c_file) return false;
			break;
		default: return false;
		}
	}
	return cpus == 1 && (displays == 1 || (displays == 0 && serial_console));
}
#endif

CConfigurator *CConfigurator::find_direct_child(const char *name)
{
	for (int i = 0; i < iNumChildren; ++i)
		if (!strcasecmp(pChildren[i]->myName, name))
			return pChildren[i];
	return nullptr;
}

#ifdef CONFIGURATION_ONLY
/** The draft owns its names and values. **/
CConfigurator* CConfigurator::add_draft_child(char* name, char* value)
{
	return attach_child(std::make_unique<CConfigurator>(this, name, value, nullptr, 0));
}

/** Publish a completed editor block only if its parent still has room. **/
CConfigurator* CConfigurator::attach_child(std::unique_ptr<CConfigurator> child)
{
	if (iNumChildren >= CFG_MAX_CHILDREN)
		FAILURE(Configuration, "No more children can be added");
	auto* node = child.release();
	pChildren[iNumChildren++] = node;
	return node;
}

  /**
   * Constructor
   * 
   * Create an empty Configurator object, only setting name and value,
   * and linking it to its parent.
   **/
CConfigurator::CConfigurator(class CConfigurator* parent, char* name, char* value)
: CConfigurator(parent, strdup(name), strdup(value), nullptr, 0)
{
	if (parent->iNumChildren >= CFG_MAX_CHILDREN)
		FAILURE(Configuration, "No more children can be added");
	// Each source block needs its own node, even when names repeat.
	parent->pChildren[parent->iNumChildren++] = this;
}

/**
 * Set a value in our list of values.
 * If a value with this name does not exist, add it.
 **/
void CConfigurator::set_value(char *name, char *value)
{
	for (int i = 0; i < iNumValues; ++i)
		if (!strcasecmp(pValues[i].name, name))
		{
			pValues[i].value = value;
			return;
		}
	add_value(name, value);
}

  /**
   * Remove all values with the given name.
   **/
void CConfigurator::remove_value(char *name)
{
	int kept = 0;
	for (int i = 0; i < iNumValues; ++i)
		if (strcasecmp(pValues[i].name, name))
			pValues[kept++] = pValues[i];
	iNumValues = kept;
}

  /**
   * Find a child with the given name (recursively).
   * Returns a pointer to the child, or nullptr if not found.
   **/
CConfigurator *CConfigurator::find_child(const char *name)
{
	if (myName != NULL && !strcasecmp(myName, name))
		return this;
	for (int i = 0; i < iNumChildren; ++i)
	{
		CConfigurator *c = pChildren[i]->find_child(name);
		if (c != nullptr)
			return c;
	}
		
    return nullptr;
}

  /**
   * Find the first (direct) child with the given myValue.
   * Returns a pointer to the child, or nullptr if not found.
   **/
CConfigurator *CConfigurator::find_child_myValue(const char *myValue)
{
	for (int i = 0; i < iNumChildren; ++i)
		if (!strcasecmp(pChildren[i]->myValue, myValue))
			return pChildren[i];
    return nullptr;
}

/**
 * Return the list of all children with the given myValue.
 */
std::vector<CConfigurator *> CConfigurator::find_children_myValue(const char *myValue)
{
	std::vector<CConfigurator *> result;
	for (int i = 0; i < iNumChildren; ++i)
		if (!strcasecmp(pChildren[i]->myValue, myValue))
			result.push_back(pChildren[i]);
    return result;
}

  /**
   * Remove all children with the given name.
   **/
void CConfigurator::remove_child(const char *name)
{
	for (int i = iNumChildren - 1; i >= 0; --i)
		if (!strcasecmp(pChildren[i]->myName, name))
			remove_child(pChildren[i]);
}

void CConfigurator::remove_child(CConfigurator *child)
{
	for (int i = 0; i < iNumChildren; ++i)
		if (pChildren[i] == child)
		{
			// ConfigDocument uses node addresses to match the original blocks.
			removed_children.emplace_back(child);
			for (int j = i; j < iNumChildren - 1; ++j)
				pChildren[j] = pChildren[j + 1];
			pChildren[--iNumChildren] = nullptr;
			return;
		}
}

  /**
   * Remove all children.
   */
void CConfigurator::remove_all_children(void)
{
	while (iNumChildren)
		remove_child(pChildren[iNumChildren - 1]);
}

  /**
   * Write the configuration to a file, indenting the levels.
   **/
void CConfigurator::write_configuration(FILE *fp, int indent)
{
	const int indent_inc = 2;
	char indent_str[80];

	if (indent == 0)
		indent_str[0] = '\0';
	else
		snprintf(indent_str, sizeof(indent_str), "%*c", indent, ' ');

	if (myName != NULL)
	{
		fprintf(fp, "%s%s = %s\n%s{\n", indent_str, myName, myValue, indent_str);
		indent += indent_inc;
	}

	for (int i = 0; i < iNumValues; ++i)
		fprintf(fp, "%s%*c%s = \"%s\";\n", indent_str, indent_inc, ' ', pValues[i].name, pValues[i].value);
	for (int i = 0; i < iNumChildren; ++i)
		pChildren[i]->write_configuration(fp, indent);
	if (myName != NULL)
		fprintf(fp, "%s}\n", indent_str);
}
#endif // CONFIGURATION_ONLY
