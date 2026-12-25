/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by Cacodemon345
 * Copyright (C) 2023, 2025-2026 by gdwnldsKSC
 * Copyright (C) 2026 by GenSayer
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
 * Parts of this file are based upon Bochs, which is Copyright (C) 2002
 * MandrakeSoft S.A., originally distributed under the GNU Lesser General
 * Public License, version 2 or later.
 */

 /**
  * \file
  * Contains code for the disk base class.
  *
  * $Id$
  *
  * X-1.31       Camiel Vanderhoeven                             02-APR-2008
  *      Fixed compiler warnings.
  *
  * X-1.30       Camiel Vanderhoeven                             16-MAR-2008
  *      Always reset dati.read when setting dati.available.
  *
  * X-1.29       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.28       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.27       Brian Wheeler                                   27-FEB-2008
  *      Avoid compiler warnings.
  *
  * X-1.26       David Leonard                                   20-FEB-2008
  *      Return SYSTEM RESOURCE FAILURE sense if dato/dati buffer size is
  *      exceeded.
  *
  * X-1.25       Brian Wheeler                                   20-FEB-2008
  *      Support MSF in READ TOC scsi command.
  *
  * X-1.24       Brian Wheeler                                   18-FEB-2008
  *      Added vital product data page 0 (Required for Tru64).
  *
  * X-1.23       Camiel Vanderhoeven                             18-FEB-2008
  *      Removed support for CD-R/RW specific SCSI commands.
  *
  * X-1.22       Camiel Vanderhoeven                             18-FEB-2008
  *      READ CAPACITY returns the number of the last LBA (n-1); not the
  *      number of LBA's (n).
  *
  * X-1.20       Camiel Vanderhoeven                             17-FEB-2008
  *      Set up sense data when error occurs.
  *
  * X-1.19       Camiel Vanderhoeven                             17-FEB-2008
  *      Added REQUEST_SENSE scsi command.
  *
  * X-1.18       Camiel Vanderhoeven                             16-FEB-2008
  *      Added READ_LONG scsi command, and support for MODE_SENSE changeable
  *      parameter pages.
  *
  * X-1.17       Camiel Vanderhoeven                             21-JAN-2008
  *      OpenVMs doesn't like max 255 sectors.
  *
  * X-1.16       Camiel Vanderhoeven                             16-JAN-2008
  *      Less messages without debugging enabled.
  *
  * X-1.15       Brian Wheeler                                   14-JAN-2008
  *      Corrected output from read track info and read toc.
  *
  * X-1.14       Brian Wheeler/Camiel Vanderhoeven               14-JAN-2008
  *      Added read_track_info command, completed read_toc command.
  *
  * X-1.13       Camiel Vanderhoeven                             13-JAN-2008
  *      Determine best-fitting C/H/S lay-out.
  *
  * X-1.11       Brian Wheeler                                   13-JAN-2008
  *      More CD-ROM commands supported.
  *
  * X-1.10       Camiel Vanderhoeven                             12-JAN-2008
  *      Include SCSI engine, because this is common to both SCSI and ATAPI
  *      devices.
  *
  * X-1.9        Camiel Vanderhoeven                             09-JAN-2008
  *      Save disk state to state file.
  *
  * X-1.8        Camiel Vanderhoeven                             06-JAN-2008
  *      Set default blocksize to 2048 for cd-rom devices.
  *
  * X-1.7        Camiel Vanderhoeven                             06-JAN-2008
  *      Support changing the block size (required for SCSI, ATAPI).
  *
  * X-1.6        Camiel Vanderhoeven                             02-JAN-2008
  *      Cleanup.
  *
  * X-1.5        Camiel Vanderhoeven                             29-DEC-2007
  *      Fix memory-leak.
  *
  * X-1.4        Camiel Vanderhoeven                             28-DEC-2007
  *      Throw exceptions rather than just exiting when errors occur.
  *
  * X-1.3        Camiel Vanderhoeven                             28-DEC-2007
  *      Keep the compiler happy.
  *
  * X-1.2        Brian Wheeler                                   16-DEC-2007
  *      Fixed case of StdAfx.h.
  *
  * X-1.1        Camiel Vanderhoeven                             12-DEC-2007
  *      Initial version in CVS.
  **/
#include "StdAfx.h"
#include "Disk.h"
#include "DiskFile.h"

#include <algorithm>
#include <cstddef>
#include <memory>

static constexpr size_t cd_sector_bytes = 2048;
static constexpr u8 recovery_mask = 0x26; // TB, PER and DTE (SCSI-2, §§9.3.3.6, 14.3.3.3).

static bool valid_error_recovery(u8 value)
{
	return !(value & ~recovery_mask) && (value & 0x06) != 0x02; // DTE requires PER (SCSI-2, §9.3.3.6 and Table 274).
}

#define SCSI_MEDIA_STATE_STABLE             0
#define SCSI_MEDIA_STATE_REMOVED            1
#define SCSI_MEDIA_STATE_CHANGED           -1
#define SCSI_MEDIA_STATE_RESET              2
#define SCSI_MEDIA_STATE_RESET_REMOVED      3
#define SCSI_MEDIA_STATE_RESET_CHANGED     -2

  /**
   * \brief Constructor.
   **/
CDisk::CDisk(CConfigurator* cfg, CSystem* sys, CDiskController* ctrl,
	int idebus, int idedev) : CSystemComponent(cfg, sys)
{
	char* a;
	char* b;
	char* c;
	char* d;

	myCfg = cfg;
	myCtrl = ctrl;
	myBus = idebus;
	myDev = idedev;
	atapi_mode = false;

	a = myCfg->get_myName();
	b = myCfg->get_myValue();
	auto* controller = myCfg->get_myParent();
	c = controller->get_myName();
	d = controller->get_myValue();

	free(devid_string); // we override the default to include the controller.
	CHECK_ALLOCATION(devid_string = (char*)malloc(
		strlen(a) + strlen(b) + strlen(c) + strlen(d) + 6));
	sprintf(devid_string, "%s(%s).%s(%s)", c, d, a, b);

	// Accept both spellings: es40-cfg and the sample config have always
	// emitted the long forms, while the code historically read the short ones.
	serial_number = myCfg->get_text_value("serial_number",
		myCfg->get_text_value("serial_num", "ES40EM00000"));
	revision_number = myCfg->get_text_value("rev_number",
		myCfg->get_text_value("rev_num", "0.0"));
	is_cdrom = myCfg->get_bool_value("cdrom");
	read_only = myCfg->get_bool_value("read_only", is_cdrom);

	byte_size = 0;
	cylinders = 0;
	heads = 0;
	sectors = 0;
	// Jensen installs the RRD42 MODE jumper for 512-byte blocks (EK-A0636-TM, Table A-1; EK-RRD42-OM, p. 2-5).
	auto* board = controller->get_myParent();
	const bool jensen_rrd42 = controller->get_class_id() == c_aha1742 && board && board->get_class_id() == c_jensen;
	// The Pelican RRD42 uses the same MODE jumper (EK-RRD42-OM, p. 2-5).
	const bool mode_jumper = jensen_rrd42 || controller->get_class_id() == c_tcds;
	state.block_size = is_cdrom && !mode_jumper ? cd_sector_bytes : 512;
	state.byte_pos = 0;
	state.scsi.sense.available = false;
	state.scsi.locked = false;
	state.scsi.media_changed = SCSI_MEDIA_STATE_STABLE;
	using Kind = CDiskFaultControl::Kind;
	const auto kind = controller->get_class_id() == c_floppy ? Kind::floppy :
		(is_cdrom ? Kind::cdrom : Kind::disk);
	fault_control = std::make_shared<CDiskFaultControl>(devid_string,
		myCfg->get_bool_value("offline", false), kind);
	register_disk_fault_control(fault_control);

	myCtrl->register_disk(this, myBus, myDev);
}

/**
 * \brief Destructor.
 **/
CDisk::~CDisk(void)
{
	fault_control->deactivate();
	free(devid_string);
	devid_string = nullptr;
}

/**
 * \Calculate the number of cylinders to report.
 **/
void CDisk::calc_cylinders()
{
	cylinders = byte_size / state.block_size / sectors / heads;

	off_t_large chs_size = sectors * cylinders * heads * state.block_size;
	if (chs_size < byte_size)
		cylinders++;
}

/**
 * \brief Called when this device is selected.
 *
 * Set status fields up to begin a new SCSI command sequence
 * and set the SCSI bus phase to Message Out.
 **/
void CDisk::scsi_select_me(int bus)
{
	// Selection begins a new SCSI/ATAPI transaction.
	// That's where changing media is safe
	try
	{
		service_pending_media_actions();
	}
	catch (...)
	{
		printf("%s: Could not service a pending media action.\n",
			devid_string);
	}

	state.scsi.msgo.written = 0;
	state.scsi.msgi.available = 0;
	state.scsi.msgi.read = 0;
	state.scsi.cmd.written = 0;
	state.scsi.dati.available = 0;
	state.scsi.dati.read = 0;
	state.scsi.dato.expected = 0;
	state.scsi.dato.written = 0;
	state.scsi.stat.available = 0;
	state.scsi.stat.read = 0;
	state.scsi.lun_selected = false;

	//state.scsi.disconnect_priv = false;
	//state.scsi.will_disconnect = false;
	//state.scsi.disconnected = false;
	if (atapi_mode)
		scsi_set_phase(bus, SCSI_PHASE_COMMAND);
	else
		scsi_set_phase(bus, SCSI_PHASE_MSG_OUT);
}

/** Reset the target protocol state without changing the media. **/
void CDisk::scsi_reset()
{
	const bool media_removed = state.scsi.media_changed == SCSI_MEDIA_STATE_REMOVED ||
		state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_REMOVED;
	const bool media_changed = state.scsi.media_changed == SCSI_MEDIA_STATE_CHANGED ||
		state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_CHANGED;
	memset(&state.scsi, 0, sizeof(state.scsi));
	error_recovery = 0;
	rrd42_pages = {};
	state.scsi.media_changed = media_removed ? SCSI_MEDIA_STATE_RESET_REMOVED :
		(media_changed ? SCSI_MEDIA_STATE_RESET_CHANGED : SCSI_MEDIA_STATE_RESET);
	media_lock_changed(false);
}

static u32  disk_magic1 = 0xD15D15D1;
static u32  disk_magic2 = 0x15D15D15;

/**
 * Save state to a Virtual Machine State file.
 **/
int CDisk::SaveState(FILE* f)
{
	const u8 offline = is_offline() ? 1 : 0;
	const bool rrd42 = cdrom() && !atapi_mode;
	const size_t param_size = rrd42 ? sizeof(rrd42_pages) : sizeof(error_recovery);
	const void* params = rrd42 ? static_cast<const void*>(&rrd42_pages) : &error_recovery;
	long ss = static_cast<long>(sizeof(state) + sizeof(offline) + param_size);

	if (fwrite(&disk_magic1, sizeof(u32), 1, f) != 1 ||
		fwrite(&ss, sizeof(long), 1, f) != 1 ||
		fwrite(&state, sizeof(state), 1, f) != 1 ||
		fwrite(&offline, sizeof(offline), 1, f) != 1 ||
		fwrite(params, param_size, 1, f) != 1 ||
		fwrite(&disk_magic2, sizeof(u32), 1, f) != 1)
		return -1;
	printf("%s: %d bytes saved.\n", devid_string, (int)ss);
	return 0;
}

/**
 * Restore state from a Virtual Machine State file.
 **/
int CDisk::RestoreState(FILE* f)
{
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

	if (m1 != disk_magic1)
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

	const bool has_pages = cdrom() && !atapi_mode &&
		ss == sizeof(state) + sizeof(u8) + sizeof(rrd42_pages);
	if (!has_pages && (ss < long(sizeof(state)) || ss > long(sizeof(state) + 2 * sizeof(u8))))
	{
		printf("%s: STRUCT SIZE does not match!\n", devid_string);
		return -1;
	}

	// Do not replace the live protocol state unless the entire record is valid.
	std::unique_ptr<SDisk_state> restored_state(new SDisk_state);
	r = fread(restored_state.get(), sizeof(state), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	// Older disk records predate failure injection and restore as online.
	u8 offline = 0;
	if (ss != sizeof(state) &&
		(fread(&offline, sizeof(offline), 1, f) != 1 || offline > 1))
	{
		printf("%s: Invalid disk offline state.\n", devid_string);
		return -1;
	}
	u8 recovery = 0;
	Rrd42ModePages restored_pages;
	if (has_pages)
	{
		if (fread(&restored_pages, sizeof(restored_pages), 1, f) != 1 || !restored_pages.valid())
			return -1;
	}
	else if (ss == sizeof(state) + 2 * sizeof(u8))
	{
		if (fread(&recovery, sizeof(recovery), 1, f) != 1 || !valid_error_recovery(recovery))
			return -1;
		restored_pages.read_error[0] = recovery;
	}
	r = fread(&m2, sizeof(u32), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (m2 != disk_magic2)
	{
		printf("%s: MAGIC 2 does not match!\n", devid_string);
		return -1;
	}

	const auto& s = *restored_state;
	if (s.byte_pos < 0 || s.byte_pos > byte_size ||
		(byte_size > 0 && (!s.block_size || s.block_size > (u64)byte_size)) ||
		s.scsi.msgi.available > sizeof(s.scsi.msgi.data) ||
		s.scsi.msgi.read > s.scsi.msgi.available ||
		s.scsi.msgo.written > sizeof(s.scsi.msgo.data) ||
		s.scsi.cmd.written > sizeof(s.scsi.cmd.data) ||
		s.scsi.dati.available > sizeof(s.scsi.dati.data) ||
		s.scsi.dati.read > s.scsi.dati.available ||
		s.scsi.dato.expected > sizeof(s.scsi.dato.data) ||
		s.scsi.dato.written > s.scsi.dato.expected ||
		s.scsi.stat.available > sizeof(s.scsi.stat.data) ||
		s.scsi.stat.read > s.scsi.stat.available ||
		s.scsi.sense.available > sizeof(s.scsi.sense.data))
	{
		printf("%s: Invalid disk position or protocol buffer bounds.\n", devid_string);
		return -1;
	}
	memcpy(&state, restored_state.get(), sizeof(state));
	error_recovery = recovery;
	rrd42_pages = restored_pages;
	set_offline(offline != 0);
	//calc_cylinders(); // state.block_size may have changed.
	determine_layout();
	media_lock_changed(state.scsi.locked);

	printf("%s: %d bytes restored.\n", devid_string, (int)ss);
	return 0;
}

/**
 * \brief Return the number of bytes expected or available.
 *
 * Return the number of bytes we still expect to receive
 * from the initiator, or still have available for the
 * initiator, in the current SCSI phase.
 *
 * For an overview of data transfer during a SCSI bus phase,
 * see SCSIDevice::scsi_xfer_ptr.
 **/
size_t CDisk::scsi_expected_xfer_me(int bus)
{
	switch (scsi_get_phase(0))
	{
	case SCSI_PHASE_DATA_OUT:
		return state.scsi.dato.expected - state.scsi.dato.written;

	case SCSI_PHASE_DATA_IN:
		return state.scsi.dati.available - state.scsi.dati.read;

	case SCSI_PHASE_COMMAND:
		return 256 - state.scsi.cmd.written;

	case SCSI_PHASE_STATUS:
		return state.scsi.stat.available - state.scsi.stat.read;

	case SCSI_PHASE_MSG_OUT:
		return 256 - state.scsi.msgo.written;

	case SCSI_PHASE_MSG_IN:
		return state.scsi.msgi.available - state.scsi.msgi.read;

	default:
		FAILURE_2(IllegalState, "%s: transfer requested in phase %d\n",
			devid_string, scsi_get_phase(0));
	}
}

/**
 * \brief Return a pointer where the initiator can read or write data.
 *
 * Return a pointer to where the initiator can read or write
 * (the remainder of) our data in the current SCSI phase.
 *
 * For an overview of data transfer during a SCSI bus phase,
 * see SCSIDevice::scsi_xfer_ptr.
 **/
void* CDisk::scsi_xfer_ptr_me(int bus, size_t bytes)
{
	void* res = 0;

	switch (scsi_get_phase(0))
	{
	case SCSI_PHASE_DATA_OUT:
		res = &(state.scsi.dato.data[state.scsi.dato.written]);
		state.scsi.dato.written += bytes;
		break;

	case SCSI_PHASE_DATA_IN:
		res = &(state.scsi.dati.data[state.scsi.dati.read]);
		state.scsi.dati.read += bytes;
		break;

	case SCSI_PHASE_COMMAND:
		res = &(state.scsi.cmd.data[state.scsi.cmd.written]);
		state.scsi.cmd.written += bytes;
		break;

	case SCSI_PHASE_STATUS:
		res = &(state.scsi.stat.data[state.scsi.stat.read]);
		state.scsi.stat.read += bytes;
		break;

	case SCSI_PHASE_MSG_OUT:
		res = &(state.scsi.msgo.data[state.scsi.msgo.written]);
		state.scsi.msgo.written += bytes;
		break;

	case SCSI_PHASE_MSG_IN:

		//if (PT.reselected)
		//{
		//  retval = 0x80; // identify
		//  break;
		//}
		//if (PT.disconnected)
		//{
		//  if (!PT.dati_ptr)
		//    retval = 0x04; // disconnect
		//  else
		//  {
		//    if (state.scsi.msgi.read==0)
		//    {
		//      retval = 0x02; // save data pointer
		//      state.scsi.msgi.read=1;
		//    }
		//    else if (state.scsi.msgi.read==1)
		//    {
		//      retval = 0x04; // disconnect
		//      state.scsi.msgi.read=0;
		//    }
		//  }
		//  break;
		//}
		res = &(state.scsi.msgi.data[state.scsi.msgi.read]);
		state.scsi.msgi.read += bytes;
		break;

	default:
		FAILURE_2(IllegalState, "%s: transfer requested in phase %d\n",
			devid_string, scsi_get_phase(0));
	}

	return res;
}

/**
 * \brief Process data written or read.
 *
 * Determine what action (if any) should be taken after a
 * transfer, and what the next SCSI bus phase should be.
 *
 * For an overview of data transfer during a SCSI bus phase,
 * see SCSIDevice::scsi_xfer_ptr.
 *
 * \todo Handle disconnect/reconnect properly.
 **/
void CDisk::scsi_xfer_done_me(int bus)
{
	int res;
	int newphase = scsi_get_phase(0);

	switch (scsi_get_phase(0))
	{
	case SCSI_PHASE_DATA_OUT:
		if (state.scsi.dato.written < state.scsi.dato.expected)
			break;

		res = do_scsi_command();
		if (res == 2)
			FAILURE(IllegalState, "do_command returned 2 after DATA OUT phase");

		if (state.scsi.dati.available)
			newphase = SCSI_PHASE_DATA_IN;
		else
			newphase = SCSI_PHASE_STATUS;
		break;

	case SCSI_PHASE_DATA_IN:
		if (state.scsi.dati.read < state.scsi.dati.available)
			break;

		newphase = SCSI_PHASE_STATUS;
		break;

	case SCSI_PHASE_COMMAND:
		res = do_scsi_command();
		if (res == 2)
			newphase = SCSI_PHASE_DATA_OUT;
		else if (state.scsi.dati.available)
			newphase = SCSI_PHASE_DATA_IN;
		else
			newphase = SCSI_PHASE_STATUS;
		break;

	case SCSI_PHASE_STATUS:
		if (state.scsi.stat.read < state.scsi.stat.available)
			break;

		if (atapi_mode)
		{
			scsi_free(0);
			return;
		}

		newphase = SCSI_PHASE_MSG_IN;
		break;

	case SCSI_PHASE_MSG_OUT:
		newphase = do_scsi_message();       // command
		break;

	case SCSI_PHASE_MSG_IN:

		//if (state.scsi.reselected)
		//{
		//  state.scsi.reselected = false;
		//  newphase = state.scsi.disconnect_phase;
		//}
		//else if (state.scsi.disconnected)
		//{
		//  if (!state.scsi.msgi.read)
		//    newphase = -1;
		//}
		if (state.scsi.msgi.read < state.scsi.msgi.available)
			break;

		if (state.scsi.cmd.written)
		{
			scsi_free(0);
			return;
		}
		else
			newphase = SCSI_PHASE_COMMAND;
		break;

	default:
		FAILURE_2(IllegalState, "%s: transfer requested in phase %d\n",
			devid_string, scsi_get_phase(0));
	}

	// if data in and can disconnect...
	//if (state.phase!=7 && newphase==1 && PT.will_disconnect && !PT.disconnected)
	//{
	//  printf("%s: Disconnecting now...\n",devid_string);
	//  PT.disconnected = true;
	//  PT.disconnect_phase = newphase;
	//  newphase = 7; // msg in
	//}
	if (newphase != scsi_get_phase(0))
	{

		//    if (newphase==-1)
		//    {
		//      printf("%s: Disconnect. Timer started!\n",devid_string);
		//      // disconnect. generate interrupt?
		//      state.disconnected = 20;
		//    }
		scsi_set_phase(0, newphase);
	}

	//getchar();
}

// SCSI commands:
#define SCSICMD_TEST_UNIT_READY       0x00
#define SCSICMD_REQUEST_SENSE         0x03
#define SCSICMD_INQUIRY               0x12

#define SCSICMD_READ                  0x08
#define SCSICMD_SEEK_6                0x0b
#define SCSICMD_READ_10               0x28
#define SCSICMD_READ_12               0xA8
#define SCSICMD_READ_16               0x88
#define SCSICMD_READ_32               0x7F
#define SCSICMD_READ_LONG             0x3E
#define SCSICMD_READ_CD               0xBE

#define SCSICMD_VERIFY_10             0x2F

#define SCSICMD_WRITE                 0x0A
#define SCSICMD_WRITE_10              0x2A
#define SCSICMD_WRITE_12              0xAA
#define SCSICMD_WRITE_LONG            0x3F

#define SCSICMD_MODE_SELECT           0x15
#define SCSICMD_MODE_SENSE            0x1a
#define SCSICMD_START_STOP_UNIT       0x1b
#define SCSICMD_PREVENT_ALLOW_REMOVE  0x1e
#define SCSICMD_READ_SUBCHANNEL       0x42
#define SCSICMD_MODE_SELECT_10        0x55
#define SCSICMD_MODE_SENSE_10         0x5a
#define SCSICMD_MAINTENANCE_IN        0xA3

#define SCSICMD_SYNCHRONIZE_CACHE     0x35

#define SCSICMD_GET_CONFIGURATION     0x46
#define SCSICMD_GET_EVENT_STATUS_NOTIFICATION 0x4a

//  SCSI block device commands:
#define SCSIBLOCKCMD_READ_CAPACITY  0x25
#define SCSIBLOCKCMD_SEEK           0x2B

//  SCSI CD-ROM commands:
#define SCSICDROM_READ_TOC         0x43
#define SCSICDROM_READ_HEADER      0x44
#define SCSICDROM_MECHANISM_STATUS 0xBD

// SCSI CD-R/RW commands:
#define SCSICDRRW_FORMAT          0x04
#define SCSICDRRW_READ_DISC_INFO  0x51
#define SCSICDRRW_READ_TRACK_INFO 0x52
#define SCSICDRRW_RESERVE_TRACK   0x53
#define SCSICDRRW_SEND_OPC_INFO   0x54
#define SCSICDRRW_REPAIR_TRACK    0x58
#define SCSICDRRW_READ_MASTER_CUE 0x59
#define SCSICDRRW_CLOSE_TRACK     0x5b
#define SCSICDRRW_READ_BUFFER_CAP 0x5c
#define SCSICDRRW_SEND_CUE_SHEET  0x5d
#define SCSICDRRW_BLANK           0xa1
//  SCSI tape commands:
#define SCSICMD_REWIND            0x01
#define SCSICMD_READ_BLOCK_LIMITS 0x05
#define SCSICMD_SPACE             0x11

// SCSI mode pages:
#define SCSIMP_VENDOR               0x00
#define SCSIMP_READ_WRITE_ERRREC    0x01
#define SCSIMP_DISCONNECT_RECONNECT 0x02
#define SCSIMP_FORMAT_PARAMS        0x03
#define SCSIMP_RIGID_GEOMETRY       0x04
#define SCSIMP_FLEX_PARAMS          0x05
#define SCSIMP_CACHING              0x08
#define SCSIMP_INFO_EXCEPTIONS      0x1C
#define SCSIMP_CDROM_CAP            0x2A

// RRD42 revision 4.5d, ANSI-2 MODE SENSE builders at 3828h..3973h.
// The page order, payloads and masks differ from the early CDU-541 manual.
struct Rrd42Page
{
	u8 code;
	size_t offset;
	unsigned length;
};

static constexpr Rrd42Page rrd42_layout[] = {
	{0x01, offsetof(Rrd42ModePages, read_error),   sizeof(Rrd42ModePages::read_error)},
	{0x02, offsetof(Rrd42ModePages, disconnect),   sizeof(Rrd42ModePages::disconnect)},
	{0x07, offsetof(Rrd42ModePages, verify_error), sizeof(Rrd42ModePages::verify_error)},
	{0x0d, offsetof(Rrd42ModePages, cdrom),        sizeof(Rrd42ModePages::cdrom)},
	{0x0e, offsetof(Rrd42ModePages, audio),        sizeof(Rrd42ModePages::audio)}
};
static_assert(sizeof(Rrd42ModePages) == 46, "RRD42 state record layout");
static constexpr Rrd42ModePages rrd42_defaults{};
static constexpr Rrd42ModePages rrd42_changeable{
	{0xff, 0xff}, {0xff, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
	{0xff, 0xff}, {0, 0x0f}, {4, 0, 0, 0, 0, 0, 3, 0xff, 3, 0xff}
};

unsigned Rrd42ModePages::sense(u8* data, u8 page, u8 control) const
{
	const auto& values = control == 0 ? *this : control == 1 ? rrd42_changeable : rrd42_defaults;
	unsigned n = 0;
	for (const auto& entry : rrd42_layout)
	{
		if (page != 0x3f && page != entry.code)
			continue;
		data[n++] = entry.code;
		data[n++] = static_cast<u8>(entry.length);
		memcpy(data + n, reinterpret_cast<const u8*>(&values) + entry.offset, entry.length);
		n += entry.length;
	}
	return n;
}

bool Rrd42ModePages::select(u8 page, const u8* data, unsigned length)
{
	for (const auto& entry : rrd42_layout)
	{
		if (page != entry.code || length != entry.length)
			continue;
		const auto* defaults = reinterpret_cast<const u8*>(&rrd42_defaults) + entry.offset;
		const auto* mask = reinterpret_cast<const u8*>(&rrd42_changeable) + entry.offset;
		for (unsigned i = 0; i < length; ++i)
			if ((data[i] ^ defaults[i]) & ~mask[i])
				return false;

		// The drive checks combinations even when the mask is FFh.
		if (page == 1 || page == 7)
		{
			const u8 flags = data[0];
			if ((flags & 0xc8) || (flags & 6) == 2 || (flags & 0x30) == 0x30 ||
				flags == 0x16 || flags == 0x17)
				return false;
		}
		memcpy(reinterpret_cast<u8*>(this) + entry.offset, data, length);
		if (page == 2)
			disconnect[0] = static_cast<u8>((disconnect[0] + 7) & ~7);
		return true;
	}
	return false;
}

bool Rrd42ModePages::valid() const
{
	Rrd42ModePages checked;
	for (const auto& entry : rrd42_layout)
		if (!checked.select(entry.code, reinterpret_cast<const u8*>(this) + entry.offset, entry.length))
			return false;
	return memcmp(&checked, this, sizeof(checked)) == 0;
}


#define SCSI_OK                     0
#define SCSI_ILL_CMD                - 1 /* illegal command */
#define SCSI_LBA_RANGE              - 2 /* LBA out of range */
#define SCSI_TOO_BIG                - 3 /* Too big for buffer */
// Per SPC: for malformed RSOC CDB (e.g., wrong reporting option vs opcode type)
#define SCSI_INVALID_FIELD			- 4 /* Invalid field in CDB */
#define SCSI_MEDIA_CHANGE           - 5 /* Media changed */
#define SCSI_MEDIA_REMOVED          - 6 /* Media removed */
#define SCSI_INVALID_LUN            - 7 /* Invalid LUN */
#define SCSI_RESET                  - 8 /* Power-on or bus/device reset */
#define SCSI_MEDIA_LOCKED           - 9 /* Medium removal prevented */
#define SCSI_HARDWARE_ERROR        - 10 /* Backing-media operation failed */
#define SCSI_WRITE_PROTECTED       - 11 /* Medium is read-only */
#define SCSI_OFFLINE               - 12 /* Attached drive requires intervention */
#define SCSI_PARAM_LENGTH          - 13 /* Truncated mode parameter list */
#define SCSI_INVALID_PARAM         - 14 /* Invalid field in parameter list */
#define SCSI_SAVING_UNSUPPORTED    - 15 /* Saving parameters not supported */
#define SCSI_ILLEGAL_TRACK_MODE    - 16 /* Illegal mode for this track */

void CDisk::do_scsi_error(int errcode, int info)
{
	state.scsi.stat.available = 1;
	state.scsi.stat.data[0] = 0;
	state.scsi.stat.read = 0;
	state.scsi.msgi.available = 1;
	state.scsi.msgi.data[0] = 0;
	state.scsi.msgi.read = 0;

	if (errcode == SCSI_OK)
	{
#if defined(DEBUG_SCSI)
		printf("%s: Command returns OK status.\n", devid_string);
#endif
		return;
	}

	state.scsi.stat.data[0] = 0x02;       // check sense
	state.scsi.sense.data[0] = 0xf0;      // error code
	state.scsi.sense.data[1] = 0x00;      // segment number
	state.scsi.sense.data[3] = info >> 24;      // info
	state.scsi.sense.data[4] = info >> 16;
	state.scsi.sense.data[5] = info >> 8;
	state.scsi.sense.data[6] = info & 0xFF;
	state.scsi.sense.data[7] = 10;        // additional sense length
	state.scsi.sense.data[8] = 0x00;      // command specific
	state.scsi.sense.data[9] = 0x00;
	state.scsi.sense.data[10] = 0x00;
	state.scsi.sense.data[11] = 0x00;
	state.scsi.sense.data[14] = 0x00;     // FRU code
	state.scsi.sense.data[15] = 0x00;     // sense key specific
	state.scsi.sense.data[16] = 0x00;
	state.scsi.sense.data[17] = 0x00;
	state.scsi.sense.available = 18;

	switch (errcode)
	{
	case SCSI_ILL_CMD:
		state.scsi.sense.data[2] = 0x05;    // illegal request
		state.scsi.sense.data[12] = 0x20;   // invalid command
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Command returns check sense status (sense: ILLEGAL COMMAND).\n",
			devid_string);
#endif
		break;

	case SCSI_INVALID_FIELD:
		state.scsi.sense.data[2] = 0x05;   // ILLEGAL REQUEST
		state.scsi.sense.data[12] = 0x24;   // INVALID FIELD IN CDB
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Check sense: INVALID FIELD IN CDB.\n", devid_string);
#endif
		break;

	case SCSI_INVALID_LUN:
		state.scsi.sense.data[2] = 0x05;   // ILLEGAL REQUEST
		state.scsi.sense.data[12] = 0x25;   // INVALID LUN
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Check sense: INVALID LUN.\n", devid_string);
#endif
		break;

	case SCSI_PARAM_LENGTH:
		state.scsi.sense.data[2] = 0x05;   // ILLEGAL REQUEST
		state.scsi.sense.data[12] = 0x1a;  // PARAMETER LIST LENGTH ERROR
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_INVALID_PARAM:
		state.scsi.sense.data[2] = 0x05;   // ILLEGAL REQUEST
		state.scsi.sense.data[12] = 0x26;  // INVALID FIELD IN PARAMETER LIST
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_ILLEGAL_TRACK_MODE:
		state.scsi.sense.data[2] = 0x05;
		state.scsi.sense.data[12] = 0x64;
		state.scsi.sense.data[13] = 0;
		break;

	case SCSI_SAVING_UNSUPPORTED:
		state.scsi.sense.data[2] = 0x05;   // ILLEGAL REQUEST
		state.scsi.sense.data[12] = 0x39;  // SAVING PARAMETERS NOT SUPPORTED
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_LBA_RANGE:
		state.scsi.sense.data[2] = 0x05;    // illegal request
		state.scsi.sense.data[12] = 0x21;   // LBA out of range
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Command returns check sense status (sense: LBA OUT OF RANGE).\n",
			devid_string);
#endif
		break;

	case SCSI_MEDIA_CHANGE:
		state.scsi.sense.data[2] = 0x06;    // unit attention
		state.scsi.sense.data[12] = 0x28;   // media changed
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_MEDIA_REMOVED:
		state.scsi.sense.data[2] = 0x02;    // not ready
		state.scsi.sense.data[12] = 0x3a;   // media not present
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_OFFLINE:
		state.scsi.sense.data[2] = 0x02;    // NOT READY
		state.scsi.sense.data[12] = 0x04;   // logical unit not ready
		state.scsi.sense.data[13] = 0x03;   // manual intervention required
		break;

	case SCSI_MEDIA_LOCKED:
		state.scsi.sense.data[2] = 0x05;    // illegal request
		state.scsi.sense.data[12] = 0x53;   // media removal prevented
		state.scsi.sense.data[13] = 0x02;
		break;

	case SCSI_HARDWARE_ERROR:
		state.scsi.sense.data[2] = 0x04;    // hardware error
		state.scsi.sense.data[12] = 0x44;   // internal target failure
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_WRITE_PROTECTED:
		state.scsi.sense.data[2] = 0x07;    // data protect
		state.scsi.sense.data[12] = 0x27;   // write protected
		state.scsi.sense.data[13] = 0x00;
		break;

	case SCSI_TOO_BIG:
		state.scsi.sense.data[2] = 0x05;    // illegal request
		state.scsi.sense.data[12] = 0x55;   // system resource failure
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Command returns check sense status (sense: SYSTEM RESOURCE FAILURE).\n",
			devid_string);
#endif
		break;

	case SCSI_RESET:
		state.scsi.sense.data[2] = 0x06;   // unit attention
		state.scsi.sense.data[12] = 0x29;  // power on, reset, or bus-device reset
		state.scsi.sense.data[13] = 0x00;
#if defined(DEBUG_SCSI)
		printf("%s: Check sense: POWER ON OR RESET.\n", devid_string);
#endif
		break;
	}
}

// SCSI-2 section 14.1.5 uses binary MSF. Only absolute addresses
// include the two seconds before the first logical sector.
static u32 lba2msf(off_t_large frame, bool absolute = true)
{
	if (absolute)
		frame += 150;
	return static_cast<u32>(((frame / 4500) << 16) | (((frame / 75) % 60) << 8) | (frame % 75));
}

static inline bool opcode_has_service_actions(u8 op)
{
	// Common SA-coded opcodes (SPC/MMC/SBC families)
	switch (op) {
	case 0x7F: // VARIABLE LENGTH CDB
	case 0x9E: // SERVICE ACTION IN(16)
	case 0x9F: // SERVICE ACTION OUT(16)
	case 0xA3: // MAINTENANCE IN (this command)
	case 0xA4: // MAINTENANCE OUT
		return true;
	default:   return false;
	}
}

static inline int cdb_len_for_opcode(u8 op)
{
	// Return canonical CDB sizes for commands this emulator already handles.
	switch (op) {
		// 6-byte CDBs
	case 0x00: /* TEST UNIT READY   */ return 6;
	case 0x03: /* REQUEST SENSE     */ return 6;
	case 0x08: /* READ (6)          */ return 6;
	case 0x0A: /* WRITE (6)         */ return 6;
	case 0x12: /* INQUIRY           */ return 6;
	case 0x1A: /* MODE SENSE (6)    */ return 6;
	case 0x1B: /* START STOP UNIT   */ return 6;
	case 0x1E: /* PREVENT/ALLOW     */ return 6;
	case 0x3E: /* READ LONG         */ return 6;

		// 10-byte CDBs
	case 0x25: /* READ CAPACITY(10) */ return 10;
	case 0x28: /* READ (10)         */ return 10;
	case 0x2A: /* WRITE (10)        */ return 10;
	case 0x2F: /* VERIFY (10)       */ return 10;
	case 0x35: /* SYNCHRONIZE CACHE */ return 10;
	case 0x5A: /* MODE SENSE (10)   */ return 10;

		// 12-byte CDBs (supported by this tree)
	case 0xA8: /* READ (12)         */ return 12;
	case 0xAA: /* WRITE (12)        */ return 12;
	}
	return -1; // unknown/unsupported
}

// For a plain data image there is one Mode 1 track. For BIN/CUE the
// metadata and all physical addresses use 75 frames per second.
static u8 cd_track_flags(const CueTrack* track)
{
	return track && track->mode == TRACK_MODE_AUDIO ? 0x10 : 0x14;
}

/**
 * \brief Emit one MODE SENSE mode page at offset q, returning the offset just
 *        past it.
 *
 * Used for both single-page and page 0x3F ("return all supported pages")
 * requests. The complete page is initialized independently of allocation
 * length, which may only allow the initiator to read the mode header.
 **/
int CDisk::mode_sense_page(int page, u8 control, int q)
{
	u8* d = state.scsi.dati.data;
	int len;
	const bool changeable = control == 1;

	// Use the same device checks for individual pages and "return all".
	// SCSI-2 tables 155 and 267 reserve 1Ch. Native RRD42 pages are
	// generated separately from its ANSI-2 parameter set.
	const bool floppy = fault_control->kind == CDiskFaultControl::Kind::floppy;
	const bool mmc = cdrom() && atapi_mode;
	switch (page)
	{
	case SCSIMP_READ_WRITE_ERRREC: len = 10;                              break;
	case SCSIMP_FORMAT_PARAMS:
	case SCSIMP_RIGID_GEOMETRY:    len = !cdrom() && !floppy ? 22 : 0;    break;
	case SCSIMP_FLEX_PARAMS:       len = floppy ? 0x1e : 0;               break;
	case SCSIMP_CACHING:           len = mmc ? 0x12 : !floppy ? 0x0a : 0; break;
	case SCSIMP_INFO_EXCEPTIONS:   len = mmc ? 0x0a : 0;                  break;
	case SCSIMP_CDROM_CAP:         len = mmc ? 0x14 : 0;                  break;
	default:                       return q;
	}
	if (!len)
		return q;

	for (int i = 0; i < len + 2; i++)
		d[q + i] = 0;
	d[q + 0] = (u8)page;
	d[q + 1] = (u8)len;
	if (page == SCSIMP_READ_WRITE_ERRREC && !atapi_mode)
		d[q + 2] = changeable ? recovery_mask : control == 2 ? 0 : error_recovery;

	if (!changeable)
	{
		// Native RZ58 geometry; READ CAPACITY still reports the actual block count (DEC OSF/1 V2.0 /etc/disktab).
		const bool rz58 = !cdrom() && !atapi_mode && byte_size == 2698061LL * 512;
		switch (page)
		{
		case SCSIMP_FORMAT_PARAMS:
		{
			const auto sector_bytes = rz58 ? 512 : get_block_size();
			d[q + 11] = rz58 ? 85 : (u8)get_sectors();
			d[q + 12] = (u8)(sector_bytes >> 8);
			d[q + 13] = (u8)sector_bytes;
			d[q + 15] = 1; // 1:1 interleave (EK-D590A-OG.C01, table A-11)
			break;
		}

		case SCSIMP_RIGID_GEOMETRY:
		{
			const auto mode_cylinders = rz58 ? 2117 : get_cylinders();
			d[q + 2] = (u8)(mode_cylinders >> 16);
			d[q + 3] = (u8)(mode_cylinders >> 8);
			d[q + 4] = (u8)mode_cylinders;
			d[q + 5] = rz58 ? 15 : (u8)get_heads();
			put_be16(d + q + 20, 5400); // DEC RZ58, EK-D590A-OG.C01, table A-11
			break;
		}

		case SCSIMP_CACHING:
			// SCSI-2 table 156. No write-back or prefetch multipliers.
			d[q + 2] = mmc ? 0x0a : 0;
			break;

		case SCSIMP_FLEX_PARAMS:
			d[q + 2] = (5000 >> 8) & 255;
			d[q + 3] = 5000 & 255;
			d[q + 4] = (u8)get_heads();
			d[q + 5] = (u8)get_sectors();
			d[q + 6] = (u8)(get_block_size() >> 8) & 255;
			d[q + 7] = (u8)get_block_size();
			d[q + 8] = (u8)(get_cylinders() >> 8) & 255;
			d[q + 9] = (u8)get_cylinders();
			d[q + 28] = (7200 >> 8) & 255;
			d[q + 29] = 7200 & 255;
			break;

		case SCSIMP_CDROM_CAP:
			d[q + 2] = 0x03;
			d[q + 6] = state.scsi.locked ? 0x23 : 0x21;
			d[q + 8] = (u8)(2800 >> 8);
			d[q + 9] = (u8)(2800 >> 0);
			d[q + 12] = (u8)(64 >> 8);
			d[q + 13] = (u8)(64 >> 0);
			d[q + 14] = (u8)(2800 >> 8);
			d[q + 15] = (u8)(2800 >> 0);
			break;

		default:
			break;
		}
	}

	return q + len + 2;
}

/**
 * \brief Handle a SCSI command.
 *
 * Called when a SCSI command has been received. We parse
 * the command, and set up the state for the data in or
 * data out phases.
 *
 * If a data out phase is required, we return the value 2
 * to indicate this. In that case, do_scsi_command will be
 * called again once the data out has been received from
 * the initiator.
 **/
int CDisk::do_scsi_command()
{
	unsigned int  retlen = 0;
	int           q;
	u32           ofs = 0;

#if defined(DEBUG_SCSI)
	printf("%s: %d-byte command ", devid_string, state.scsi.cmd.written);
	for (unsigned int x = 0; x < state.scsi.cmd.written; x++)
		printf("%02x ", state.scsi.cmd.data[x]);
	printf("\n");
#endif
	if (state.scsi.cmd.written < 1)
		return 0;

	/* INQUIRY and REQUEST SENSE do not consume a pending reset notification. */
	if ((state.scsi.media_changed == SCSI_MEDIA_STATE_RESET ||
		state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_REMOVED ||
		state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_CHANGED) &&
		state.scsi.cmd.data[0] != SCSICMD_INQUIRY &&
		state.scsi.cmd.data[0] != SCSICMD_REQUEST_SENSE)
	{
		if (state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_REMOVED)
			state.scsi.media_changed = SCSI_MEDIA_STATE_REMOVED;
		else if (state.scsi.media_changed == SCSI_MEDIA_STATE_RESET_CHANGED)
			state.scsi.media_changed = SCSI_MEDIA_STATE_CHANGED;
		else
			state.scsi.media_changed = SCSI_MEDIA_STATE_STABLE;
		do_scsi_error(SCSI_RESET);
		return 0;
	}

	if (cdrom() && state.scsi.media_changed == SCSI_MEDIA_STATE_CHANGED &&
		state.scsi.cmd.data[0] != SCSICMD_INQUIRY &&
		state.scsi.cmd.data[0] != SCSICMD_REQUEST_SENSE)
	{
		state.scsi.media_changed = SCSI_MEDIA_STATE_STABLE;
		do_scsi_error(SCSI_MEDIA_CHANGE);
		return 0;
	}

	if (state.scsi.cmd.data[1] & 0xe0)
	{
#if defined(DEBUG_SCSI)
		printf("%s: LUN selected...\n", devid_string);
#endif
		state.scsi.lun_selected = true;
	}

	if (state.scsi.lun_selected && state.scsi.cmd.data[0] != SCSICMD_INQUIRY
		&& state.scsi.cmd.data[0] != SCSICMD_REQUEST_SENSE)
	{
		do_scsi_error(SCSI_INVALID_LUN);
		return 0;
	}

	// Keep discovery and diagnostics available while the drive has failed.
	// This is also checked when WRITE returns from its DATA OUT phase, so
	// injection during a transfer cannot commit that command to the image.
	if (is_offline() && state.scsi.cmd.data[0] != SCSICMD_INQUIRY &&
		state.scsi.cmd.data[0] != SCSICMD_REQUEST_SENSE)
	{
		state.scsi.dati.available = state.scsi.dati.read = 0;
		do_scsi_error(SCSI_OFFLINE);
		return 0;
	}

	const u8* cdb = state.scsi.cmd.data;
	const u8 opcode = cdb[0];
	const bool rrd42 = cdrom() && !atapi_mode;
	// The RRD42 4.5d dispatcher (0420h) has no group 5 commands.
	// SCSI-2 table 108 also excludes A3h, A8h and AAh for direct access.
	if ((!atapi_mode && (opcode == SCSICMD_MAINTENANCE_IN ||
		opcode == SCSICMD_READ_12 || opcode == SCSICMD_WRITE_12)) ||
		(rrd42 && (opcode == SCSICMD_MODE_SENSE_10 || opcode == SCSICMD_MODE_SELECT_10 ||
		opcode == SCSICMD_SYNCHRONIZE_CACHE || opcode == SCSICMD_READ_LONG ||
		opcode == SCSICMD_WRITE || opcode == SCSICMD_WRITE_10)))
	{
		do_scsi_error(SCSI_ILL_CMD);
		return 0;
	}
	if ((!atapi_mode || !cdrom()) &&
		(opcode == SCSICMD_GET_CONFIGURATION || opcode == SCSICMD_GET_EVENT_STATUS_NOTIFICATION ||
		 opcode == SCSICMD_READ_CD || opcode == SCSICDROM_MECHANISM_STATUS))
	{
		do_scsi_error(SCSI_ILL_CMD);
		return 0;
	}

	switch (opcode)
	{
	case SCSICMD_TEST_UNIT_READY:
#if defined(DEBUG_SCSI)
		printf("%s: TEST UNIT READY.\n", devid_string);
#endif

		// The offline gate above applies to fixed and removable drives.
		if (cdrom()) {
			if (!media_present()) {
				do_scsi_error(SCSI_MEDIA_REMOVED);
				break;
			}
			if (state.scsi.media_changed == SCSI_MEDIA_STATE_REMOVED) {
				do_scsi_error(SCSI_MEDIA_REMOVED);
				state.scsi.media_changed = SCSI_MEDIA_STATE_CHANGED;
				break;
			}
			else if (state.scsi.media_changed == SCSI_MEDIA_STATE_CHANGED) {
				do_scsi_error(SCSI_MEDIA_CHANGE);
				state.scsi.media_changed = SCSI_MEDIA_STATE_STABLE;
				break;
			}
		}
		do_scsi_error(SCSI_OK);
		break;
	
	case SCSICDROM_READ_HEADER:
	case SCSICMD_READ_SUBCHANNEL:
	{
		if (!cdrom())
		{
			do_scsi_error(SCSI_ILL_CMD);
			break;
		}
		if (!media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}
		const bool header = opcode == SCSICDROM_READ_HEADER;
		const bool msf = (cdb[1] & 2) != 0;
		const bool sub_q = (cdb[2] & 0x40) != 0;
		const u8 format = cdb[3];
		const u8 track_number = cdb[6];
		if ((cdb[1] & 0x1d) || (header && track_number) ||
			(!header && ((cdb[2] & ~0x40) || cdb[4] || cdb[5] || format > 3 ||
			(!format && (rrd42 || sub_q)) || ((sub_q && format == 3) != (track_number != 0)))))
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}

		const auto* file = dynamic_cast<const CDiskFile*>(this);
		const auto blocks = get_lba_size();
		const auto lba = header ? off_t_large(get_be32(cdb + 2)) :
			std::min<off_t_large>(state.byte_pos / get_block_size(), blocks - 1);
		if (lba < 0 || lba >= blocks)
		{
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}
		const auto frame = static_cast<long>(lba * get_block_size() / cd_sector_bytes);
		const CueTrack* track = file ? file->get_track_for_lba(frame) : nullptr;
		u8* data = state.scsi.dati.data;
		memset(data, 0, 24);
		if (header)
		{
			if (track && track->mode == TRACK_MODE_AUDIO)
			{
				do_scsi_error(SCSI_ILLEGAL_TRACK_MODE);
				break;
			}
			data[0] = track && (track->mode == TRACK_MODE2_2336 || track->mode == TRACK_MODE2_2352) ? 2 : 1;
			put_be32(data + 4, msf ? lba2msf(frame) : static_cast<u32>(u64(frame) * cd_sector_bytes / get_block_size()));
			retlen = 8;
		}
		else
		{
			// SCSI-2 tables 253-259. Images contain no catalogue or
			// recording code, so leave their validity bits clear.
			data[1] = 0x15; // no current audio status
			retlen = !sub_q ? 4 : format == 1 ? 16 : 24;
			data[3] = static_cast<u8>(retlen - 4);
			if (sub_q)
				data[4] = format;
			if (sub_q && format == 1)
			{
				const long start = track ? track->startLBA : 0;
				data[5] = cd_track_flags(track);
				data[6] = track ? static_cast<u8>(track->number) : 1;
				data[7] = 1;
				put_be32(data + 8, msf ? lba2msf(frame) : static_cast<u32>(lba));
				put_be32(data + 12, msf ? lba2msf(frame - start, false) :
					static_cast<u32>(lba - u64(start) * cd_sector_bytes / get_block_size()));
			}
			else if (sub_q && format == 3)
			{
				const CueTrack* requested = nullptr;
				if (file && file->get_track_count())
				{
					for (int i = 0; i < file->get_track_count(); ++i)
					{
						const auto* candidate = file->get_track(i);
						if (candidate && candidate->number == track_number)
							requested = candidate;
					}
					if (!requested)
					{
						do_scsi_error(SCSI_INVALID_FIELD);
						break;
					}
				}
				else if (track_number != 1)
				{
					do_scsi_error(SCSI_INVALID_FIELD);
					break;
				}
				data[5] = cd_track_flags(requested);
				data[6] = track_number;
			}
		}
		state.scsi.dati.available = std::min<unsigned>(retlen, get_be16(cdb + 7));
		state.scsi.dati.read = 0;
		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICMD_GET_EVENT_STATUS_NOTIFICATION:
	{
		// Straight copied out of Bochs.
		bool polled = (state.scsi.cmd.data[1] & (1 << 0)) > 0;
		int event_length, request = state.scsi.cmd.data[4];
		uint16_t alloc_length = get_be16(state.scsi.cmd.data + 7);
		bool inserted = media_present();
		if (polled) {
			// we currently only support the MEDIA event (bit 4)
			if (request == (1 << 4)) {
				state.scsi.dati.data[0] = 0;
				state.scsi.dati.data[1] = 4;  // MEDIA event is 4 bytes long
				state.scsi.dati.data[2] = (0 << 7) | 4;  // 4 = MEDIA event
				state.scsi.dati.data[3] = (1 << 4);  // we only support the MEDIA event (bit 4)
				state.scsi.dati.data[4] =
					(!state.scsi.media_changed) ? 0 : // Event code: 0 = no change
					(inserted) ? 4 : 3;      // Event code: 4 = media changed, 3 = removed
				state.scsi.dati.data[5] =
					(inserted) ? (1 << 1) : 0; // Media Status (bit 1 = Media Present)
				state.scsi.dati.data[6] = 0;
				state.scsi.dati.data[7] = 0;
				event_length = (alloc_length <= 4) ? 4 : 8;
			}
			else {
				state.scsi.dati.data[0] = 0;
				state.scsi.dati.data[1] = 0;
				state.scsi.dati.data[2] = (1 << 7) | (uint8_t)request;
				state.scsi.dati.data[3] = (1 << 4);  // we only support the MEDIA event (bit 4)
				event_length = 4;
			}
			state.scsi.dati.available = event_length;
			state.scsi.dati.read = 0;
			do_scsi_error(SCSI_OK);
		} else {
			do_scsi_error(SCSI_INVALID_FIELD);
		}
		break;
	}

	case SCSICMD_REQUEST_SENSE:
#if defined(DEBUG_SCSI)
		printf("%s: REQUEST SENSE.\n", devid_string);
#endif
		if (rrd42 && ((cdb[1] & 0x1f) || cdb[2] || cdb[3] || (cdb[5] & 0x3c)))
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}
		// DEC 4.5d returns four bytes for the old zero-allocation convention.
		retlen = rrd42 && !cdb[4] ? 4 : cdb[4];
		if (!state.scsi.sense.available)
		{
#if defined(DEBUG_SCSI)
			printf("%s: NO SENSE.\n", devid_string);
#endif
			state.scsi.sense.data[0] = 0xf0;    // error code
			state.scsi.sense.data[1] = 0x00;    // segment number
			state.scsi.sense.data[2] = 0x00;    // sense key: no sense
			state.scsi.sense.data[3] = 0x00;    // info
			state.scsi.sense.data[4] = 0x00;
			state.scsi.sense.data[5] = 0x00;
			state.scsi.sense.data[6] = 0x00;
			state.scsi.sense.data[7] = 10;      // additional sense length
			state.scsi.sense.data[8] = 0x00;    // command specific
			state.scsi.sense.data[9] = 0x00;
			state.scsi.sense.data[10] = 0x00;
			state.scsi.sense.data[11] = 0x00;
			state.scsi.sense.data[12] = 0x00;   // additional sense code: no additional sense
			state.scsi.sense.data[13] = 0x00;   // additional qualifier
			state.scsi.sense.data[14] = 0x00;   // FRU code
			state.scsi.sense.data[15] = 0x00;   // sense key specific
			state.scsi.sense.data[16] = 0x00;
			state.scsi.sense.data[17] = 0x00;
			state.scsi.sense.available = 18;
		}

#if defined(DEBUG_SCSI)
		printf("%s: Returning data: ", devid_string);
		for (unsigned int x1 = 0; x1 < state.scsi.sense.available; x1++)
			printf("%02x ", state.scsi.sense.data[x1]);
		printf("\n");
#endif
		state.scsi.dati.read = 0;
		if (rrd42)
		{
			state.scsi.sense.data[0] = 0x70;
			state.scsi.sense.data[7] = 8;
			state.scsi.sense.available = 16;
		}
		state.scsi.dati.available = std::min<unsigned>(retlen, state.scsi.sense.available);
		memcpy(state.scsi.dati.data, state.scsi.sense.data, state.scsi.dati.available);
		state.scsi.sense.available = 0;

		do_scsi_error(SCSI_OK);
		break;

	case SCSICMD_INQUIRY:
	{
#if defined(DEBUG_SCSI)
		printf("%s: INQUIRY.\n", devid_string);
#endif
		if ((cdb[1] & 0x1e) || cdb[3] || (rrd42 && (cdb[5] & 0x3c)) ||
			(!rrd42 && !(cdb[1] & 1) && cdb[2]))
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}

		u8  qual_dev = state.scsi.lun_selected ? 0x7F : (cdrom() ? 0x05 : 0x00);

		state.scsi.dati.data[0] = qual_dev; // device type
		// RRD42 revision 4.5d ignores EVPD and page code (2D64h).
		if (!rrd42 && (cdb[1] & 0x01))
		{

			// Vital Product Data
			switch (state.scsi.cmd.data[2])
			{
			case 0x00:

				// Page 0 is basically a list of page codes supported, so if
				// any others are added, make sure to insert them in the proper
				// place and increase the page length.
				state.scsi.dati.data[1] = 0x00; // page code 0
				state.scsi.dati.data[2] = 0x00; // reserved
				state.scsi.dati.data[3] = 0x02; // page length
				state.scsi.dati.data[4] = 0x00; // page 0 is supported.
				state.scsi.dati.data[5] = 0x80; // page 0x80 is supported.
				break;

			case 0x80:
				char serial_number2[20];
				sprintf(serial_number2, "SRL%04x", scsi_initiator_id[0] * 0x0101);

				// unit serial number page
				state.scsi.dati.data[1] = 0x80; // page code: 0x80
				state.scsi.dati.data[2] = 0x00; // reserved
				state.scsi.dati.data[3] = (u8)strlen(serial_number2);
				memcpy(&state.scsi.dati.data[4], serial_number2, strlen(serial_number2));
				break;

			default:
				do_scsi_error(SCSI_INVALID_FIELD);
				return 0;
			}
			retlen = 4 + state.scsi.dati.data[3];
		}
		else
		{

			// Standard INQUIRY returns the identification through the revision field (SCSI-2, §8.2.5.1).
			retlen = 36;

			state.scsi.dati.data[1] = 0;      // not removable;
			state.scsi.dati.data[2] = 0x02;   // ANSI scsi 2
			state.scsi.dati.data[3] = rrd42 ? 0x01 : 0x02; // 4.5d template at 5658h
			state.scsi.dati.data[4] = u8(retlen - 5); // additional length
			state.scsi.dati.data[5] = 0;      // reserved
			state.scsi.dati.data[6] = 0;
			state.scsi.dati.data[7] = cdrom() ? 0 : 0x10; // narrow bus, RZ58 synchronous only

			//                        vendor  model           rev.
			memcpy(&(state.scsi.dati.data[8]), "DEC     RZ58     (C) DEC2000", 28);

			//  Some data is different for CD-ROM drives:
			if (cdrom())
			{
				state.scsi.dati.data[1] = 0x80; //  0x80 = removable

				//                           vendor  model           rev.
				memcpy(&(state.scsi.dati.data[8]), "DEC     RRD42   (C) DEC 4.5d", 28);
			}
		}

		state.scsi.dati.read = 0;
		state.scsi.dati.available = std::min<unsigned>(retlen, state.scsi.cmd.data[4]);

#if defined(DEBUG_SCSI)
		printf("%s: Returning data: ", devid_string);
		for (unsigned int x1 = 0; x1 < state.scsi.dati.available; x1++)
			printf("%02x ", state.scsi.dati.data[x1]);
		printf("\n");
#endif
		do_scsi_error(SCSI_OK);
	}
	break;

	// Also from Bochs.
	case SCSICMD_GET_CONFIGURATION: // mmc4r05a.pdf, page 286
	{
		uint16_t start_feature = get_be16(state.scsi.cmd.data + 2);
		uint16_t alloc_length = get_be16(state.scsi.cmd.data + 7);
		uint8_t *feature_ptr = state.scsi.dati.data;
		bool inserted = media_present();

		// The controller buffer is guaranteed to be at least 2048 bytes.
		// The largest return for this command is guaranteed to be less than 1024 bytes.
		// Therefore, we just build the return as if requested all bytes,
		//  then only return up to 'alloc_length' bytes.

		if (alloc_length >= 8)
		{
			// create a header (page 287)
			// state.scsi.dati.data[0] = 0;  // length is calculated below
			// state.scsi.dati.data[1] = 0;
			// state.scsi.dati.data[2] = 0;
			// state.scsi.dati.data[3] = 0;
			state.scsi.dati.data[4] = 0; // reserved
			state.scsi.dati.data[5] = 0; // reserved
			state.scsi.dati.data[6] = 0;
			state.scsi.dati.data[7] = inserted ? 8 : 0; // current profile
			feature_ptr += 8;

			// page: 238
			// Profile 8 requires feature numbers, 0x0, 0x1, 0x2, 0x3, 0x10, 0x1E, 0x100, 0x105

			// profile list (feature 0x0000) (mmc4r05a.pdf, page 174)
			if (start_feature == 0x0000)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x000
				feature_ptr[1] = 0x00;
				feature_ptr[2] = (0 << 6) | (0 << 2) | (1 << 1) | (inserted << 0); // version 1, persistent = 1, current = 1 if inserted
				feature_ptr[3] = 4;												   // additional length = (1 * 4)
				feature_ptr[4] = 0x00;											   // profile 0x0008
				feature_ptr[5] = 0x08;											   //
				feature_ptr[6] = (0 << 1) | (inserted << 0);					   // reserved, Current = 1 if inserted
				feature_ptr[7] = 0;												   // reserved
				feature_ptr += 8;
			}

			// core feature (feature 0x0001) (mmc4r05a.pdf, page 174)
			if (start_feature <= 0x0001)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x001
				feature_ptr[1] = 0x01;
				feature_ptr[2] = (0 << 6) | (1 << 2) | (1 << 1) | (1 << 0); // version 1, persistent = 1, current = 1
				feature_ptr[3] = 8;											// additional length = 8
				feature_ptr[4] = 0;											// physical interface standard:
				feature_ptr[5] = 0;											//   2 = ATAPI
				feature_ptr[6] = 0;											//
				feature_ptr[7] = 2;											//
				feature_ptr[8] = (0 << 1) | (0 << 0);						// reserved, DBE = 0
				feature_ptr[9] = 0;											//
				feature_ptr[10] = 0;										//
				feature_ptr[11] = 0;										//
				feature_ptr += 12;
			}

			// morphing feature (feature 0x0002) (mmc4r05a.pdf, page 178)
			if (start_feature <= 0x0002)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x002
				feature_ptr[1] = 0x02;
				feature_ptr[2] = (0 << 6) | (1 << 2) | (1 << 1) | (1 << 0); // version 1, persistent = 1, current = 1
				feature_ptr[3] = 4;											// additional length = 4
				feature_ptr[4] = (0 << 1) | (0 << 0);						// OCEvent = 0 (see page 178), ASYNC = 0 (0 = polling of EVENT STATUS NOTIFICATION)
				feature_ptr[5] = 0;											//
				feature_ptr[6] = 0;											//
				feature_ptr[7] = 0;											//
				feature_ptr += 8;
			}

			// Removable Medium feature (feature 0x0003) (mmc4r05a.pdf, page 179)
			if (start_feature <= 0x0003)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x003
				feature_ptr[1] = 0x03;
				feature_ptr[2] = (0 << 6) | (0 << 2) | (1 << 1) | (1 << 0); // version 0, persistent = 1, current = 1
				feature_ptr[3] = 4;											// additional length = 4
				feature_ptr[4] = (1 << 5)									// Loading mechanism: tray
								 | (1 << 3)									// Eject mechanism present
								 | (1 << 2)									// No Pvnt Jumper
								 | (1 << 0);								// Locking supported
				feature_ptr[5] = 0;											//
				feature_ptr[6] = 0;											//
				feature_ptr[7] = 0;											//
				feature_ptr += 8;
			}

			// Random Readable feature (feature 0x0010) (mmc4r05a.pdf, page 182)
			if (start_feature <= 0x0010)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x010
				feature_ptr[1] = 0x10;
				feature_ptr[2] = (0 << 6) | (0 << 2) | (1 << 1) |
					(inserted << 0); // version 0, persistent = 1
				feature_ptr[3] = 8;											// additional length = 8
				put_be32(feature_ptr + 4, (u32)get_block_size()); // Logical Block Size.
				feature_ptr[8] = (16 >> 8);				// blocking
				feature_ptr[9] = (16 & 0xFF);
				feature_ptr[10] = (0 << 0); // PP = 0
				feature_ptr[11] = 0;
				feature_ptr += 12;
			}

			// CD Read feature (feature 0x001E) (mmc4r05a.pdf, page 185)
			if (start_feature <= 0x001E)
			{
				feature_ptr[0] = 0x00; // Feature Code 0x01E
				feature_ptr[1] = 0x1E;
				feature_ptr[2] = (0 << 6) | (2 << 2) | (1 << 1) |
					(inserted << 0); // version 2, persistent = 1
				feature_ptr[3] = 4;											// additional length = 4
				feature_ptr[4] = (0 << 7) | (0 << 1) | (0 << 0);			// DAP = 0, C2 Flags = 0, CD-Text = 0
				feature_ptr[5] = 0;
				feature_ptr[6] = 0;
				feature_ptr[7] = 0;
				feature_ptr += 8;
			}

			// Timeout feature (feature 0x0105) (mmc4r05a.pdf, page 222)
			if (start_feature <= 0x0105)
			{
				feature_ptr[0] = 0x01; // Feature Code 0x105
				feature_ptr[1] = 0x05;
				feature_ptr[2] = (0 << 6) | (1 << 2) | (1 << 1) | (1 << 0); // version 1, persistent = 1, current = 1
				feature_ptr[3] = 4;											// additional length = 4
				feature_ptr[4] = (0 << 0);									// Group 3 = 0
				feature_ptr[5] = 0;
				feature_ptr[6] = 0;
				feature_ptr[7] = 0;
				feature_ptr += 8;
			}

			// The header reports the full length even for a header-only probe.
			const unsigned length = static_cast<unsigned>(feature_ptr - state.scsi.dati.data);
			put_be32(state.scsi.dati.data, length - 4);
			state.scsi.dati.available = std::min<unsigned>(length, alloc_length);
			state.scsi.dati.read = 0;
			do_scsi_error(SCSI_OK);
		}
		else
		{
			do_scsi_error(SCSI_INVALID_FIELD);
		}
	}
	break;

	case SCSICMD_MODE_SENSE:
	case SCSICMD_MODE_SENSE_10:
		{
			const u8 pagecode = state.scsi.cmd.data[2] & 0x3f;
			const u8 subpage = state.scsi.cmd.data[3];
			const u8 page_control = state.scsi.cmd.data[2] >> 6;
#if defined(DEBUG_SCSI)
			printf("%s: MODE SENSE page 0x%02x subpage 0x%02x.\n", devid_string, pagecode, subpage);
#endif
			state.scsi.dati.read = 0;
			state.scsi.dati.available = 0;

			if (rrd42)
			{
				// 4.5d 3664h..37A0h. The target ignores DBD and CDB byte 3,
				// always includes a descriptor and counts only transferred bytes.
				u8* data = state.scsi.dati.data;
				const unsigned n = rrd42_pages.sense(data + 12, pagecode, page_control);
				if (!n)
				{
					do_scsi_error(SCSI_INVALID_FIELD);
					return 0;
				}
				retlen = std::min<unsigned>(cdb[4], 12 + n);
				memset(data, 0, 12);
				data[0] = retlen ? static_cast<u8>(retlen - 1) : 0;
				data[3] = retlen > 4 ? 8 : 0;
				const unsigned size = page_control == 0 ? static_cast<unsigned>(get_block_size()) :
					page_control == 1 ? 0xffffff : 512;
				put_be32(data + 8, size);
				state.scsi.dati.available = retlen;
				do_scsi_error(SCSI_OK);
				return 0;
			}
			// SCSI-2 reserves byte 3. Linux probes 0Ah/05h (I/O advice
			// hints) on the RZ58 during discovery. Do not alias it to 0Ah.
			if (subpage != 0 && !(atapi_mode && subpage == 0xff))
			{
				do_scsi_error(SCSI_INVALID_FIELD);
				return 0;
			}

			// The disk has factory defaults but no nonvolatile parameter store.
			if (page_control == 3 || (page_control == 2 && atapi_mode))
			{
				do_scsi_error(page_control == 3 ? SCSI_SAVING_UNSUPPORTED : SCSI_INVALID_FIELD);
				return 0;
			}
			const int num_blk_desc = (state.scsi.cmd.data[1] & 0x08) ? 0 : 1;

			if (state.scsi.cmd.data[0] == SCSICMD_MODE_SENSE)
			{
				q = 4;
				retlen = state.scsi.cmd.data[4];
				state.scsi.dati.data[0] = 0; // filled with the complete response length below
				state.scsi.dati.data[1] = cdrom() ? 0x01 : 0x00;  // medium type (120 mm data for CD-ROM)
				state.scsi.dati.data[2] = !cdrom() && read_only ? 0x80 : 0;
				state.scsi.dati.data[3] = 8 * num_blk_desc;       // block descriptor length: 1 page (?)
			}
			else
			{
				q = 8;
				retlen = state.scsi.cmd.data[7] * 256 + state.scsi.cmd.data[8];
				state.scsi.dati.data[0] = 0; // mode data length, filled below
				state.scsi.dati.data[1] = 0;
				state.scsi.dati.data[2] = cdrom() ? 0x01 : 0x00;  // medium type (120 mm data for CD-ROM)
				state.scsi.dati.data[3] = !cdrom() && read_only ? 0x80 : 0;
				state.scsi.dati.data[4] = 0x00; // reserved
				state.scsi.dati.data[5] = 0x00; // reserved
				state.scsi.dati.data[6] = (u8)((8 * num_blk_desc) >> 8); //  block descriptor length: 1 page (?)
				state.scsi.dati.data[7] = (u8)(8 * num_blk_desc);
			}

			//  Return data:
			if (retlen > DATI_BUFSZ)
			{
				printf("%s: read too big (%d)\n", devid_string, retlen);
				do_scsi_error(SCSI_TOO_BIG);
				break;
			}

			if (num_blk_desc)
			{
				state.scsi.dati.data[q++] = 0x00;   // density code
				state.scsi.dati.data[q++] = 0;      // all remaining blocks
				state.scsi.dati.data[q++] = 0;
				state.scsi.dati.data[q++] = 0;
				state.scsi.dati.data[q++] = 0x00;   // reserved
				const size_t bytes = page_control == 2 ? 512 : get_block_size();
				state.scsi.dati.data[q++] = (u8)(bytes >> 16);
				state.scsi.dati.data[q++] = (u8)(bytes >> 8);
				state.scsi.dati.data[q++] = (u8)bytes;
			}

			// Page 0x3F = return every mode page the device supports (SPC).
			// Concatenate the implemented pages after the header + block
			// descriptor, using the same length/transfer handling as one page.
			if (pagecode == 0x3f)
			{
				for (int page : {SCSIMP_READ_WRITE_ERRREC, SCSIMP_FORMAT_PARAMS, SCSIMP_RIGID_GEOMETRY,
					SCSIMP_FLEX_PARAMS, SCSIMP_CACHING, SCSIMP_INFO_EXCEPTIONS, SCSIMP_CDROM_CAP})
					q = mode_sense_page(page, page_control, q);
			}
			else if (pagecode != SCSIMP_VENDOR)
			{
				const int end = mode_sense_page(pagecode, page_control, q);
				if (end == q)
				{
					do_scsi_error(SCSI_INVALID_FIELD);
					return 0;
				}
				q = end;
			}

			// Mode data length describes the full response, excluding its own
			// one- or two-byte field. Allocation length only limits the transfer.
			// In particular, allocation 255 must not turn a 24-byte response
			// into length 255 (256 total), which breaks MODE SELECT(6) callers.
			if (state.scsi.cmd.data[0] == SCSICMD_MODE_SENSE)
				state.scsi.dati.data[0] = (u8)(q - 1);
			else
			{
				state.scsi.dati.data[0] = (u8)((q - 2) >> 8);
				state.scsi.dati.data[1] = (u8)(q - 2);
			}
			state.scsi.dati.available = retlen < (unsigned int)q ? retlen : (unsigned int)q;
			do_scsi_error(SCSI_OK);

#if defined(DEBUG_SCSI)
			printf("%s: Returning data: ", devid_string);
			for (unsigned int x1 = 0; x1 < state.scsi.dati.available; x1++)
				printf("%02x ", state.scsi.dati.data[x1]);
			printf("\n");
#endif
		}
		break;

		// NetBSD wants this.... who else wants it I wonder? We'll give it to 'em!
	case SCSICMD_MAINTENANCE_IN:  // REPORT SUPPORTED OPERATION CODES lives here (SA=0x0C)
	{
#if defined(DEBUG_SCSI)
		printf("%s: MAINTENANCE IN.\n", devid_string);
#endif
		const u8  sa = state.scsi.cmd.data[1];
		const u8  rctd = (state.scsi.cmd.data[2] >> 7) & 1; // request Command Timeouts Desc
		const u8  ropt = (state.scsi.cmd.data[2] & 0x07);   // reporting options
		const u8  req_op = state.scsi.cmd.data[3];          // requested opcode
		const u16 req_sa = (u16(state.scsi.cmd.data[4]) << 8) | state.scsi.cmd.data[5];
		const u32 alloc = (u32(state.scsi.cmd.data[6]) << 24) |
			(u32(state.scsi.cmd.data[7]) << 16) |
			(u32(state.scsi.cmd.data[8]) << 8) |
			(u32(state.scsi.cmd.data[9]) << 0);

		if (sa != 0x0C) {                 // Only RSOC is implemented
			do_scsi_error(SCSI_ILL_CMD);  // invalid operation code (service action)
			break;

		}

		// Convenience shorthands
		u8* p = state.scsi.dati.data;
		auto finish_ok = [&](u32 nbytes) {
			state.scsi.dati.read = 0;
			state.scsi.dati.available = (alloc < nbytes) ? alloc : nbytes;
			do_scsi_error(SCSI_OK);
			};

		// ---- Reporting options ----
		if (ropt == 0x00) {
			// ---- all_commands ----
				// Small, accurate list of commands we actually implement.
			struct Desc { u8 op; u16 cdb_len; u16 svc; };
			static const Desc kCmds[] = {
			{0x00,  6, 0}, // TEST UNIT READY
			{0x03,  6, 0}, // REQUEST SENSE
			{0x12,  6, 0}, // INQUIRY
			{0x1A,  6, 0}, // MODE SENSE(6)
			{0x1B,  6, 0}, // START STOP UNIT
			{0x1E,  6, 0}, // PREVENT ALLOW MEDIUM REMOVAL
			{0x25, 10, 0}, // READ CAPACITY(10)
			{0x28, 10, 0}, // READ(10)
			{0x2A, 10, 0}, // WRITE(10)
			{0x2F, 10, 0}, // VERIFY(10)
			{0x35, 10, 0}, // SYNCHRONIZE CACHE(10)
			{0x5A, 10, 0}, // MODE SENSE(10)
			{0xA8, 12, 0}, // READ(12)
			{0xAA, 12, 0}, // WRITE(12)
			{0x3E,  6, 0}, // READ LONG
			};
			const u32 n = (u32)(sizeof(kCmds) / sizeof(kCmds[0]));
			const u32 desc_len = rctd ? (8 + 12) : 8;   // Table 166 (+ Table 171 when RCTD=1)
			const u32 payload = n * desc_len;

			// Header: 4-byte COMMAND DATA LENGTH (size of descriptors only)
			put_be32(p, payload); p += 4;

			for (u32 i = 0; i < n; ++i) {
				const Desc& d = kCmds[i];
				p[0] = d.op;  p[1] = 0;                 // opcode, reserved
				put_be16(p + 2, d.svc);                 // service action (0 for non-SA)
				p[4] = 0;
				// flags: [5]=reserved [4]=RWCDLP [3]=MLU [2]=CDLP [1]=CTDP [0]=SERVACTV
				p[5] = rctd ? 0x02 : 0x00;              // set CTDP when including descriptor
				put_be16(p + 6, d.cdb_len);             // CDB length
				p += 8;
				if (rctd) {
					// Command Timeouts descriptor (Table 171) - all zeros is fine
					put_be16(p + 0, 0x000A); // descriptor length (10h bytes after the length)
					p[2] = 0x00;             // reserved
					p[3] = 0x00;             // command specific
					memset(p + 4, 0x00, 8);  // nominal + recommended timeouts
					p += 12;

				}

			}
			finish_ok((u32)(p - state.scsi.dati.data));
			break;
		}

		if (ropt == 0x01) {
			// ---- one_command (non-SA only) ----
			if (opcode_has_service_actions(req_op)) {
				do_scsi_error(SCSI_INVALID_FIELD);  // spec mandates INVALID FIELD IN CDB here
				break;
			}
			const int cdb_len = cdb_len_for_opcode(req_op);

			// Byte 0..1: flags (RWCDLP=0) and CTDP/MLU/CDLP/SUPPORT
			p[0] = 0x00;              // RWCDLP=0
			p[1] = 0x00;              // CTDP=0, MLU=0, CDLP=0
			p[1] |= 0x03;             // SUPPORT=011b ("supported") by default
			if (cdb_len < 0) {
				p[1] = (p[1] & ~0x07) | 0x01; // SUPPORT=001b ("not supported")
				finish_ok(2);                 // bytes after 1 are undefined when not supported
				break;

			}
			put_be16(p + 2, (u16)cdb_len);    // CDB SIZE
			// CDB USAGE DATA: set opcode, everything else 0 (conservative)
			memset(p + 4, 0x00, (size_t)cdb_len);
			p[4] = req_op;                    // first byte is the opcode
			p += 4 + cdb_len;

			// (Optional) include a zeroed timeouts descriptor when requested
			if (rctd) {
				p[-(int)0] = p[-(int)0]; // no-op to keep style
				put_be16(p + 0, 0x000A);
				p[2] = 0x00; p[3] = 0x00;
				memset(p + 4, 0x00, 8);
				p += 12;
				// Reflect presence via CTDP bit
				state.scsi.dati.data[1] |= 0x80; // CTDP=1

			}
			finish_ok((u32)(p - state.scsi.dati.data));
			break;
		}

		if (ropt == 0x02) {
			// ---- one_service_action (opcode MUST have SA) ----
			if (!opcode_has_service_actions(req_op)) {
				do_scsi_error(SCSI_INVALID_FIELD);  // opcode without SAs -> INVALID FIELD
				break;
			}
			// We don’t actually implement any SA-coded commands -> say "not supported"
			p[0] = 0x00;
			p[1] = (0x01);              // SUPPORT=001b (not supported)
			finish_ok(2);
			break;
		}

		if (ropt == 0x03) {
			// ---- either: SA if present, otherwise no-SA with SA==0 ----
			if (opcode_has_service_actions(req_op)) {
				// We don't support any SA variants -> NOT SUPPORTED (no CHECK CONDITION here)
				p[0] = 0x00; p[1] = 0x01;     // SUPPORT=001b
				finish_ok(2);
				break;
			}
			else {
				// Treat as one_command for a non-SA opcode; REQUESTED SA must be 0
				if (req_sa != 0) {
					p[0] = 0x00; p[1] = 0x01; // NOT SUPPORTED (per 3.37.3 for 011b)
					finish_ok(2);
					break;
				}
				const int cdb_len = cdb_len_for_opcode(req_op);
				p[0] = 0x00; p[1] = 0x03;    // SUPPORT=011b (supported)
				if (cdb_len < 0) {
					p[1] = 0x01;             // not supported
					finish_ok(2);
					break;
				}
				put_be16(p + 2, (u16)cdb_len);
				memset(p + 4, 0x00, (size_t)cdb_len);
				p[4] = req_op;
				p += 4 + cdb_len;
				if (rctd) {
					put_be16(p + 0, 0x000A);
					p[2] = 0x00; p[3] = 0x00;
					memset(p + 4, 0x00, 8);
					p += 12;
					state.scsi.dati.data[1] |= 0x80; // CTDP=1
				}
				finish_ok((u32)(p - state.scsi.dati.data));
				break;
			}
		}

		// All other reporting options are reserved
		do_scsi_error(SCSI_INVALID_FIELD);
		break;
	}

	case SCSICMD_PREVENT_ALLOW_REMOVE:
		if (state.scsi.cmd.data[4] & 1)
		{
			state.scsi.locked = true;
			media_lock_changed(true);
#if defined(DEBUG_SCSI)
			printf("%s: PREVENT MEDIA REMOVAL.\n", devid_string);
#endif
		}
		else
		{
			state.scsi.locked = false;
			media_lock_changed(false);
#if defined(DEBUG_SCSI)
			printf("%s: ALLOW MEDIA REMOVAL.\n", devid_string);
#endif
		}

		do_scsi_error(SCSI_OK);
		break;

	case SCSICMD_START_STOP_UNIT:
	{
		const bool load_eject = (state.scsi.cmd.data[4] & 0x02) != 0;
		const bool start = (state.scsi.cmd.data[4] & 0x01) != 0;

		if (rrd42 && cdb[4] >= 3)
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}
		if (cdrom() && load_eject && !start)
		{
			if (state.scsi.locked)
			{
				do_scsi_error(SCSI_MEDIA_LOCKED);
				break;
			}
			if (!eject_media())
			{
				do_scsi_error(SCSI_HARDWARE_ERROR);
				break;
			}
			printf("%s: CD-ROM media eject complete (guest request).\n",
				devid_string);
		}

		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICMD_MODE_SELECT:
	case SCSICMD_MODE_SELECT_10:
	{
		const bool mode_select_10 = (state.scsi.cmd.data[0] == SCSICMD_MODE_SELECT_10);
		if (!atapi_mode && (cdb[1] & 1))
		{
			do_scsi_error(rrd42 ? SCSI_INVALID_FIELD : SCSI_SAVING_UNSUPPORTED);
			break;
		}
		state.scsi.dato.expected = mode_select_10 ?
			((state.scsi.cmd.data[7] << 8) | state.scsi.cmd.data[8]) :
			state.scsi.cmd.data[4];

		if (state.scsi.dato.expected > DATO_BUFSZ)
		{
			printf("%s: mode select too big (%d)\n", devid_string, state.scsi.dato.expected);
			do_scsi_error(SCSI_TOO_BIG);
			break;
		}

		// get data out first...
		if (state.scsi.dato.written < state.scsi.dato.expected)
			return 2;

#if defined(DEBUG_SCSI)
		printf("%s: MODE SELECT%s.\n", devid_string, mode_select_10 ? " (10)" : "");
		printf("Data: ");
		for (unsigned int x = 0; x < state.scsi.dato.written; x++)
			printf("%02x ", state.scsi.dato.data[x]);
		printf("\n");
#endif

		// A zero-length parameter list is a successful no-op.
		const unsigned int length = state.scsi.dato.expected;
		if (length == 0)
		{
			do_scsi_error(SCSI_OK);
			break;
		}

		const u8* params = state.scsi.dato.data;
		const unsigned int header_size = mode_select_10 ? 8 : 4;
		if (length < header_size)
		{
			do_scsi_error(rrd42 ? SCSI_INVALID_PARAM : SCSI_PARAM_LENGTH);
			break;
		}
		const unsigned int descriptor_length = mode_select_10 ?
			((params[6] << 8) | params[7]) : params[3];
		if (descriptor_length > length - header_size)
		{
			do_scsi_error(SCSI_PARAM_LENGTH);
			break;
		}
		// Only a single short block descriptor is supported. Medium type is
		// ignored, as before; mode data length and reserved fields must be zero.
		if ((descriptor_length != 0 && descriptor_length != 8) ||
			params[0] != 0 || (rrd42 && params[1]) || params[mode_select_10 ? 3 : 2] != 0 ||
			(mode_select_10 && (params[1] != 0 || params[4] != 0 || params[5] != 0)))
		{
			do_scsi_error(SCSI_INVALID_PARAM);
			break;
		}

		// MODE SELECT may carry pages after the block descriptor (e.g. a
		// 24-byte MODE SENSE(6) page 1 response). Validate the entire list
		// before changing block size, so a truncated page cannot partly apply it.
		// 4.5d accepts its page list with either PF value.
		if (!atapi_mode && !rrd42 && !(cdb[1] & 0x10) && header_size + descriptor_length != length)
		{
			do_scsi_error(SCSI_INVALID_PARAM);
			break;
		}
		unsigned int pos = (rrd42 || (cdb[1] & 0x10)) ?
			header_size + descriptor_length : length;
		u8 recovery = error_recovery;
		auto pages = rrd42_pages;
		while (pos < length)
		{
			const unsigned int page_header = (params[pos] & 0x40) ? 4 : 2;
			if (length - pos < page_header)
				break;
			const unsigned int page_length = page_header == 4 ?
				((params[pos + 2] << 8) | params[pos + 3]) : params[pos + 1];
			if (page_length > length - pos - page_header)
				break;
			if (rrd42)
			{
				if (page_header != 2 || !pages.select(params[pos], params + pos + 2, page_length))
				{
					do_scsi_error(SCSI_INVALID_PARAM);
					return 0;
				}
			}
			else if (!atapi_mode && (params[pos] & 0x3f) == SCSIMP_READ_WRITE_ERRREC)
			{
				if (params[pos] != SCSIMP_READ_WRITE_ERRREC || page_length != 10 ||
					!valid_error_recovery(params[pos + 2]) || std::any_of(params + pos + 3,
						params + pos + 2 + page_length, [](u8 value) { return value != 0; }))
				{
					do_scsi_error(SCSI_INVALID_PARAM);
					return 0;
				}
				recovery = params[pos + 2];
			}
			else if (!atapi_mode)
			{
				// Other RZ58 pages have zero changeable masks. Allow a
				// read/modify/write of an unchanged page, never a silent edit.
				const int size = mode_sense_page(params[pos], 0, 0);
				if (!size || size != page_length + page_header ||
					memcmp(state.scsi.dati.data, params + pos, size) != 0)
				{
					do_scsi_error(SCSI_INVALID_PARAM);
					return 0;
				}
			}
			pos += page_header + page_length;
		}
		if (pos != length)
		{
			do_scsi_error(SCSI_PARAM_LENGTH);
			break;
		}

		if (descriptor_length == 8)
		{
			const u8* descriptor = params + header_size;
			const unsigned int block_size = (descriptor[5] << 16) |
				(descriptor[6] << 8) | descriptor[7];
			// The current sector reader exposes cooked data. Reject the
			// 2336/2340-byte raw modes until it can deliver those sectors.
			if ((rrd42 && block_size != 256 && block_size != 512 &&
				block_size != 1024 && block_size != 2048) ||
				descriptor[0] != 0 || descriptor[1] != 0 ||
				descriptor[2] != 0 || descriptor[3] != 0 || descriptor[4] != 0 ||
				block_size > DATI_BUFSZ || block_size > DATO_BUFSZ ||
				(byte_size > 0 && block_size > (u64)byte_size))
			{
				do_scsi_error(SCSI_INVALID_PARAM);
				break;
			}
			// A zero block length retains the current logical block size.
			if (block_size != 0 && block_size != get_block_size())
				set_block_size(block_size);
		}
		rrd42_pages = pages;
		error_recovery = recovery;
		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICMD_SEEK_6:
	case SCSIBLOCKCMD_SEEK:
	{
		if (cdrom() && !media_present()) {
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}
		ofs = opcode == SCSICMD_SEEK_6 ? ((cdb[1] & 0x1f) << 16) | get_be16(cdb + 2) :
			get_be32(cdb + 2);
		if (ofs >= get_lba_size()) {
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}
		if (!seek_block(ofs))
			do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
		else
			do_scsi_error(SCSI_OK);
		break;
	}

	case SCSIBLOCKCMD_READ_CAPACITY:
#if defined(DEBUG_SCSI)
		printf("%s: READ CAPACITY.\n", devid_string);
#endif
		if (cdrom() && !media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}
		if ((rrd42 && ((cdb[1] & 0x1e) || cdb[6] || cdb[7] || (cdb[8] & 0xfe) || (cdb[9] & 0x3c))) ||
			(!rrd42 && ((cdb[8] & 1) || get_be32(cdb + 2))))
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}

		// READ CAPACITY returns the number of the last LBA (n-1);
		// not the number of LBA's (n)
		state.scsi.dati.data[0] = (u8)((get_lba_size() - 1) >> 24) & 255;
		state.scsi.dati.data[1] = (u8)((get_lba_size() - 1) >> 16) & 255;
		state.scsi.dati.data[2] = (u8)((get_lba_size() - 1) >> 8) & 255;
		state.scsi.dati.data[3] = (u8)((get_lba_size() - 1) >> 0) & 255;

		state.scsi.dati.data[4] = (u8)(get_block_size() >> 24) & 255;
		state.scsi.dati.data[5] = (u8)(get_block_size() >> 16) & 255;
		state.scsi.dati.data[6] = (u8)(get_block_size() >> 8) & 255;
		state.scsi.dati.data[7] = (u8)(get_block_size() >> 0) & 255;

		state.scsi.dati.read = 0;
		state.scsi.dati.available = 8;

#if defined(DEBUG_SCSI)
		printf("%s: Returning data: ", devid_string);
		for (unsigned int x1 = 0; x1 < 8; x1++)
			printf("%02x ", state.scsi.dati.data[x1]);
		printf("\n");
#endif
		do_scsi_error(SCSI_OK);
		break;

	case SCSICMD_VERIFY_10:
	{
#if defined(DEBUG_SCSI)
		printf("%s: VERIFY(10).\n", devid_string);
#endif
		if (cdrom() && !media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}
		// BYTCHK requests a DATA OUT compare buffer. The emulator can verify
		// media readability, but does not implement host-data comparison.
		if (state.scsi.cmd.data[1] & 0x02)
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}

		off_t_large verify_ofs =
			((off_t_large)state.scsi.cmd.data[2] << 24) |
			((off_t_large)state.scsi.cmd.data[3] << 16) |
			((off_t_large)state.scsi.cmd.data[4] << 8) |
			((off_t_large)state.scsi.cmd.data[5] << 0);
		retlen = (state.scsi.cmd.data[7] << 8) | state.scsi.cmd.data[8];

		if ((verify_ofs + retlen) > get_lba_size())
		{
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}

		// Verify by reading the complete range without a DATA IN phase.
		// A valid address alone says nothing about backing-store errors.
		try
		{
			if (retlen && !seek_block(verify_ofs))
			{
				do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
				break;
			}
			while (retlen)
			{
				const auto count = std::min<size_t>(retlen, DATI_BUFSZ / get_block_size());
				if (!count || read_blocks(state.scsi.dati.data, count) != count)
				{
					do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
					return 0;
				}
				retlen -= static_cast<unsigned>(count);
			}
		}
		catch (const CIOException&)
		{
			do_scsi_error(SCSI_HARDWARE_ERROR);
			break;
		}
		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICMD_READ:
	case SCSICMD_READ_10:
	case SCSICMD_READ_12:
	case SCSICMD_READ_CD:
	{
#if defined(DEBUG_SCSI)
		printf("%s: READ.\n", devid_string);
#endif
		if (cdrom() && !media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}

		//if (state.scsi.disconnect_priv)
		//{
		//  //printf("%s: Will disconnect before returning read data.\n", devid_string);
		//  state.scsi.will_disconnect = true;
		//}
		if (state.scsi.cmd.data[0] == SCSICMD_READ)
		{

			//  bits 4..0 of cmd[1], and cmd[2] and cmd[3]
			//  hold the logical block address.
			//
			//  cmd[4] holds the number of logical blocks
			//  to transfer. (Special case if the value is
			//  0, actually means 256.)
			ofs = ((state.scsi.cmd.data[1] & 0x1f) << 16) + (state.scsi.cmd.data[2] << 8) + state.scsi.cmd.data[3];
			retlen = state.scsi.cmd.data[4];
			if (retlen == 0)
				retlen = 256;
		}
		else if (state.scsi.cmd.data[0] == SCSICMD_READ_10)
		{

			//  cmd[2..5] hold the logical block address.
			//  cmd[7..8] holds the number of logical
			ofs = get_be32(state.scsi.cmd.data + 2);
			retlen = (state.scsi.cmd.data[7] << 8) + state.scsi.cmd.data[8];
		}
		else if (state.scsi.cmd.data[0] == SCSICMD_READ_12)
		{

			//  cmd[2..5] hold the logical block address.
			//  cmd[6..9] holds the number of logical
			ofs = get_be32(state.scsi.cmd.data + 2);
			retlen = get_be32(state.scsi.cmd.data + 6);
		}
		else if (state.scsi.cmd.data[0] == SCSICMD_READ_CD)
		{
			// MMC READ CD (0xBE) byte 9 selects which sector subfields to return:
			//   bit 7    SYNC          (12-byte sync)
			//   bits 6:5 HEADER CODE   (00=none, 01=Hdr, 10=SubHdr, 11=both)
			//   bit 4    USER DATA     (2048 bytes of user data)
			//   bit 3    EDC/ECC       (288 bytes EDC+ECC)
			//   bits 2:1 ERROR FIELD   (C2 error info)
			//   bit 0    reserved
			// Win2K's cdrom.sys sometimes issues this with byte 9 == 0x00 (no
			// fields explicitly requested) — most real drives treat that as the
			// default data-only read. We handle 0x00 (default) and 0x10 (user
			// data only) identically: 2048 bytes per sector regardless of MODE SELECT (MMC, sec. 5.1.8). Anything
			// requesting sync/header/ECC subfields is rejected with INVALID
			// FIELD IN CDB so the driver can fall back to a basic READ.
			const u8 sub = state.scsi.cmd.data[9];
			if (sub != 0x00 && sub != 0x10)
			{
				printf("%s: READ CD subfield byte 0x%02x unsupported -> INVALID FIELD IN CDB\n",
					devid_string, sub);
				do_scsi_error(SCSI_INVALID_FIELD);
				return 0;
			}

			//  cmd[2..5] hold the logical block address.
			//  cmd[6..8] holds the number of logical blocks to transfer.
			ofs = get_be32(state.scsi.cmd.data + 2);
			retlen = (state.scsi.cmd.data[6] << 16) +
				(state.scsi.cmd.data[7] << 8) +
				state.scsi.cmd.data[8];
		}

		const size_t block_bytes = cdrom() && state.scsi.cmd.data[0] == SCSICMD_READ_CD ? cd_sector_bytes : get_block_size();
		// Within bounds?
		if ((u64(ofs) + retlen) > u64(byte_size) / block_bytes)
		{
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}

		// Would exceed buffer?
		if (retlen > DATI_BUFSZ / block_bytes)
		{
			printf("%s: read too big (%d)\n", devid_string, retlen);
			do_scsi_error(SCSI_TOO_BIG);
			break;
		}

		//  Return data:
		const unsigned int bytes = (unsigned int)(retlen * block_bytes);
		state.scsi.dati.read = 0;
		state.scsi.dati.available = 0;
		try
		{
			if (bytes && (!seek_byte(off_t_large(ofs) * block_bytes) ||
				read_bytes(state.scsi.dati.data, bytes) != bytes))
			{
				do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
				break;
			}
		}
		catch (const CIOException& error)
		{
			printf("%s: Read failed: %s\n", devid_string, error.message().c_str());
			do_scsi_error(SCSI_HARDWARE_ERROR);
			break;
		}
		state.scsi.dati.available = bytes;

#if defined(DEBUG_SCSI)
		printf("%s: READ  ofs=%d size=%d\n", devid_string, ofs, retlen);
#endif
		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICMD_READ_LONG:
#if defined(DEBUG_SCSI)
		printf("%s: READ_LONG.\n", devid_string);
#endif
		if (cdrom() && !media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}

		// The read long command is used to read one block of disk data, including
		// ECC data. OpenVMS uses read long / write long to do host-based shadowing.
		// During driver initialization, OpenVMS will check each disk to see if it
		// supports host-based shadowing, by trying to find the right size for read
		// long commands. The emulated scsi disk sets the size for read long / write
		// long commands to 514 bytes (the first value OpenVMS tries).
		//  cmd[2..5] hold the logical block address.
		//  cmd[7..8] holds the number of bytes to transfer
		ofs = get_be32(state.scsi.cmd.data + 2);
		retlen = (state.scsi.cmd.data[7] << 8) + state.scsi.cmd.data[8];

		state.scsi.stat.available = 1;
		state.scsi.stat.data[0] = 0;
		state.scsi.stat.read = 0;
		state.scsi.msgi.available = 1;
		state.scsi.msgi.data[0] = 0;
		state.scsi.msgi.read = 0;

		// If the requested size is not 514 bytes, don't accept it.
		if (retlen != 514)
		{
			do_scsi_error(SCSI_ILL_CMD);
			break;
		}

		// Within bounds?
		if ((u64(ofs) + 1) > u64(get_lba_size()))
		{
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}

		// Would exceed buffer?
		if (retlen > DATI_BUFSZ || get_block_size() > DATI_BUFSZ)
		{
			printf("%s: read too big (%d)\n", devid_string, retlen);
			do_scsi_error(SCSI_TOO_BIG);
			break;
		}

		//  Return data:
		state.scsi.dati.read = 0;
		state.scsi.dati.available = 0;
		try
		{
			if (!seek_block(ofs) || read_blocks(state.scsi.dati.data, 1) != 1)
			{
				do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
				break;
			}
		}
		catch (const CIOException& error)
		{
			printf("%s: Read failed: %s\n", devid_string, error.message().c_str());
			do_scsi_error(SCSI_HARDWARE_ERROR);
			break;
		}
		for (unsigned int x1 = get_block_size(); x1 < retlen; x1++)
			state.scsi.dati.data[x1] = 0;             // set ECC bytes to 0.
		state.scsi.dati.read = 0;
		state.scsi.dati.available = retlen;
		do_scsi_error(SCSI_OK);
		break;

	case SCSICMD_WRITE:
	case SCSICMD_WRITE_10:
	case SCSICMD_WRITE_12:
#if defined(DEBUG_SCSI)
		printf("%s: WRITE.\n", devid_string);
#endif
		if (cdrom() && !media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}
		if (read_only || cdrom())
		{
			do_scsi_error(SCSI_WRITE_PROTECTED);
			break;
		}
		if (state.scsi.cmd.data[0] == SCSICMD_WRITE)
		{

			//  bits 4..0 of cmd[1], and cmd[2] and cmd[3]
			//  hold the logical block address.
			//
			//  cmd[4] holds the number of logical blocks
			//  to transfer. (Special case if the value is
			//  0, actually means 256.)
			ofs = ((state.scsi.cmd.data[1] & 0x1f) << 16) + (state.scsi.cmd.data[2] << 8) + state.scsi.cmd.data[3];
			retlen = state.scsi.cmd.data[4];
			if (retlen == 0)
				retlen = 256;
		}
		else if (state.scsi.cmd.data[0] == SCSICMD_WRITE_10)
		{

			//  cmd[2..5] hold the logical block address.
			//  cmd[7..8] holds the number of logical blocks
			//  to transfer.
			ofs = get_be32(state.scsi.cmd.data + 2);
			retlen = (state.scsi.cmd.data[7] << 8) + state.scsi.cmd.data[8];
		}
		else
		{
			//  WRITE_12:
			//  cmd[2..5] hold the logical block address.
			//  cmd[6..9] holds the number of logical blocks
			//  to transfer.
			ofs = get_be32(state.scsi.cmd.data + 2);
			retlen = get_be32(state.scsi.cmd.data + 6);
		}

		// Within bounds?
		if ((u64(ofs) + retlen) > u64(get_lba_size()))
		{
			do_scsi_error(SCSI_LBA_RANGE);
			break;
		}

		// Would exceed buffer?
		if (retlen > DATO_BUFSZ / get_block_size())
		{
			printf("%s: write too big (%u blocks)\n", devid_string, retlen);
			do_scsi_error(SCSI_TOO_BIG);
			break;
		}

		state.scsi.dato.expected = retlen * get_block_size();

		if (state.scsi.dato.written < state.scsi.dato.expected)
			return 2;

		//  Write data
		try
		{
			if (retlen && (!seek_block(ofs) ||
				write_blocks(state.scsi.dato.data, retlen) != retlen))
			{
				do_scsi_error(is_offline() ? SCSI_OFFLINE : SCSI_HARDWARE_ERROR);
				break;
			}
		}
		catch (const CIOException& error)
		{
			printf("%s: Write failed: %s\n", devid_string, error.message().c_str());
			do_scsi_error(SCSI_HARDWARE_ERROR);
			break;
		}

#if defined(DEBUG_SCSI)
		printf("%s: WRITE  ofs=%d size=%d\n", devid_string, ofs, retlen);
#endif
		do_scsi_error(SCSI_OK);
		break;

	case SCSICMD_SYNCHRONIZE_CACHE:
#if defined(DEBUG_SCSI)
		printf("%s: SYNCHRONIZE CACHE.\n", devid_string);
#endif
		flush();
		do_scsi_error(SCSI_OK);
		break;

	case SCSICDROM_READ_TOC:
	{
		if (!cdrom())
		{
			do_scsi_error(SCSI_ILL_CMD);
			break;
		}
		if (!media_present())
		{
			do_scsi_error(SCSI_MEDIA_REMOVED);
			break;
		}

		// Standard TOC only (RRD42 4.5d 4CDFh, SCSI-2 tables 260-262).
		const auto* file = dynamic_cast<const CDiskFile*>(this);
		const int tracks = file ? file->get_track_count() : 0;
		const auto* first = tracks ? file->get_track(0) : nullptr;
		const auto* last = tracks ? file->get_track(tracks - 1) : nullptr;
		const u8 start = cdb[6];
		const bool msf = (cdb[1] & 2) != 0;
		if ((cdb[1] & 0x1d) || get_be32(cdb + 2) || (cdb[9] & 0xc0))
		{
			do_scsi_error(SCSI_INVALID_FIELD);
			break;
		}
		if (tracks && (!first || !last || tracks > 99))
		{
			do_scsi_error(SCSI_HARDWARE_ERROR);
			break;
		}

		u8* data = state.scsi.dati.data;
		data[2] = first ? static_cast<u8>(first->number) : 1;
		data[3] = last ? static_cast<u8>(last->number) : 1;
		unsigned n = 4;
		auto append_track = [&](u8 number, u8 flags, off_t_large frame) {
			data[n] = 0;
			data[n + 1] = flags;
			data[n + 2] = number;
			data[n + 3] = 0;
			put_be32(data + n + 4, msf ? lba2msf(frame) :
				static_cast<u32>(u64(frame) * cd_sector_bytes / get_block_size()));
			n += 8;
		};
		if (start != 0xaa)
		{
			// An ISO has one data track beginning at physical sector zero.
			if (!tracks && start <= 1)
				append_track(1, 0x14, 0);
			for (int i = 0; i < tracks; ++i)
			{
				const auto* track = file->get_track(i);
				if (track && (!start || n != 4 || track->number == start))
					append_track(static_cast<u8>(track->number), cd_track_flags(track), track->startLBA);
			}
			if (n == 4)
			{
				do_scsi_error(SCSI_INVALID_FIELD);
				break;
			}
		}
		append_track(0xaa, 0x16, last ? last->endLBA : byte_size / cd_sector_bytes);
		put_be16(data, static_cast<u16>(n - 2));
		state.scsi.dati.available = std::min<unsigned>(n, get_be16(cdb + 7));
		state.scsi.dati.read = 0;
		do_scsi_error(SCSI_OK);
		break;
	}

	case SCSICDROM_MECHANISM_STATUS:
	{
#if defined(DEBUG_SCSI)
		printf("%s: CDROM MECHANISM STATUS.\n", devid_string);
#endif
		const u16 alloc = (u16(state.scsi.cmd.data[8]) << 8) | state.scsi.cmd.data[9];
		const u16 payload_len = 8;

		// Report a simple non-changer drive, matching the QEMU ATAPI reply.
		put_be16(state.scsi.dati.data + 0, 0);
		state.scsi.dati.data[2] = 0;  // no current LBA / mechanism state info
		state.scsi.dati.data[3] = 0;
		state.scsi.dati.data[4] = 0;
		state.scsi.dati.data[5] = 1;  // one slot present
		put_be16(state.scsi.dati.data + 6, 0);

		state.scsi.dati.read = 0;
		state.scsi.dati.available = (alloc < payload_len) ? alloc : payload_len;
		do_scsi_error(SCSI_OK);
	}
	break;

	case SCSICDRRW_FORMAT:
	case SCSICDRRW_READ_DISC_INFO:
	case SCSICDRRW_READ_TRACK_INFO:
	case SCSICDRRW_RESERVE_TRACK:
	case SCSICDRRW_SEND_OPC_INFO:
	case SCSICDRRW_REPAIR_TRACK:
	case SCSICDRRW_READ_MASTER_CUE:
	case SCSICDRRW_CLOSE_TRACK:
	case SCSICDRRW_READ_BUFFER_CAP:
	case SCSICDRRW_SEND_CUE_SHEET:
	case SCSICDRRW_BLANK:

		// These are CD-R/RW specific commands; we pretend to be a simple
		// CD-ROM player, so no support for these commands.
#if defined(DEBUG_SCSI)
		printf("%s: CD-R/RW specific.\n", devid_string);
#endif
		do_scsi_error(SCSI_ILL_CMD);
		break;

	default:
		do_scsi_error(SCSI_ILL_CMD);
		break;
	}

	return 0;
}

/**
 * \brief Handle a (series of) SCSI message(s).
 *
 * Called when one or more SCSI messages have been received.
 * We parse the message(s) and return what the next SCSI bus
 * phase should be.
 **/
int CDisk::do_scsi_message()
{
	const auto& out = state.scsi.msgo;
	auto& in = state.scsi.msgi;
	auto reject = [&]() {
		in.read = 0;
		in.available = 1;
		in.data[0] = 0x07; // MESSAGE REJECT
		return SCSI_PHASE_MSG_IN;
	};
	unsigned pos = 0;
	while (pos < out.written)
	{
		const u8 code = out.data[pos++];
		if (code & 0x80) // IDENTIFY
		{
			if (code & 7)
				state.scsi.lun_selected = true;
			continue;
		}
		if (code != 0x01 || pos == out.written)
			return reject();

		const unsigned length = out.data[pos++];
		if (!length || length > out.written - pos)
			return reject();
		const u8* message = out.data + pos;
		if (message[0] == 0x01 && length == 3) // SDTR
		{
			// RZ58 supports 5 MB/s narrow (200 ns in units of 4 ns).
			// Limit outstanding REQs to the 53C810 FIFO (table 5-6).
			// The RRD42 operates asynchronously.
			in.data[3] = std::max<u8>(message[1], 50);
			in.data[4] = cdrom() ? 0 : std::min<u8>(message[2], 8);
		}
		else if (message[0] == 0x03 && length == 2) // WDTR
			in.data[3] = 0; // Both targets have an 8-bit bus.
		else
			return reject();
		in.data[0] = code;
		in.data[1] = static_cast<u8>(length);
		in.data[2] = message[0];
		in.read = 0;
		in.available = length + 2;
		pos += length;
	}
	return in.available ? SCSI_PHASE_MSG_IN : SCSI_PHASE_COMMAND;
}

static int  primes_54[54] = { 2,  3,    5,   7,  11,  13,  17,  19,  23,  29,
  31,  37,  41,  43,  47,  53,  59,  61,  67,  71,
  73,  79,  83,  89,  97, 101, 103, 107, 109, 113,
  127, 131, 137, 139, 149, 151, 157, 163, 167, 173,
  179, 181, 191, 193, 197, 199, 211, 223, 227, 229,
  233, 239, 241, 251 };

//  2 3 5 7 11 13
static int  pri16[16][6] = { {4,0,0,0, 0, 0}, //16
  {0,1,1,0, 0, 0},  //15
  {1,0,0,1, 0, 0},  //14
  {0,0,0,0, 0, 1},  //13
  {2,1,0,0, 0, 0},  //12
  {0,0,0,0, 1, 0},  //11
  {1,0,1,0, 0, 0},  //10
  {0,2,0,0, 0, 0},  //9
  {3,0,0,0, 0, 0},  //8
  {0,0,0,1, 0, 0},  //7
  {1,1,0,0, 0, 0},  //6
  {0,0,1,0, 0, 0},  //5
  {2,0,0,0, 0, 0},  //4
  {0,1,0,0, 0, 0},  //3
  {1,0,0,0, 0, 0},  //2
  {0,0,0,0, 0, 0} }; //1
static off_t_large get_primes(off_t_large value, int pri[54])
{
	int i;
	// Zero is divisible by every prime and would never leave the loop below.
	if (value == 0)
	{
		memset(pri, 0, 54 * sizeof(int));
		return 0;
	}

	for (i = 0; i < 54; i++)
	{
		pri[i] = 0;
		while (!(value % primes_54[i]))
		{
			pri[i]++;
			value /= primes_54[i];
		}
	}

	return value;
}

/**
 * Calculate optimal disk layout...
 **/
#define MAX_HD  16
#define MAX_SEC 50

void CDisk::determine_layout()
{
	int   disk_primes[54];
	int   compare_primes[54];

	long  heads_sectors = 0;
	long  c_heads = 0;
	bool  b;
	int   prime;

	// Empty removable media (including a restored empty drive) has no CHS
	// geometry. Avoid both division by zero and trying to factor zero sectors.
	if (state.block_size == 0 || get_lba_size() == 0)
	{
		cylinders = heads = sectors = 0;
		return;
	}

	get_primes(get_lba_size(), disk_primes);

	for (heads_sectors = MAX_SEC * MAX_HD; heads_sectors > 0; heads_sectors--)
	{
		if (get_primes(heads_sectors, compare_primes) > 1)
			continue;

		for (c_heads = MAX_HD; c_heads > 0; c_heads--)
		{
			b = true;
			for (prime = 0; prime < 6; prime++)
			{
				if (pri16[16 - c_heads][prime] > compare_primes[prime])
				{
					b = false;
					break;
				}
			}

			if (b)
				break;
		}

		if (heads_sectors / c_heads > MAX_SEC)
			continue;

		b = true;
		for (prime = 0; prime < 54; prime++)
		{
			if (compare_primes[prime] > disk_primes[prime])
			{
				b = false;
				break;
			}
		}

		if (b)
			break;
	}

	heads = c_heads;
	sectors = heads_sectors / c_heads;

	//  sectors = 32;
	//  heads = 8;
	cylinders = get_lba_size() / heads / sectors;
}
