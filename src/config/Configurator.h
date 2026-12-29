/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by gdwnldsKSC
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
  * Contains the definitions for the configuration file interpreter.
  *
  * $Id$
  *
  * X-1.17       Camiel Vanderhoeven                             29-APR-2008
  *      Added floppy configuration.
  *
  * X-1.16       Camiel Vanderhoeven                             26-MAR-2008
  *      Fix compiler warnings.
  *
  * X-1.15       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.14       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init() start_threads() and stop_threads() functions.
  *
  * X-1.13       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.12       Pepito Grillo                                   02-MAR-2008
  *      Avoid compiler warnings.
  *
  * X-1.11       Camiel Vanderhoeven                             02-MAR-2008
  *      Natural way to specify large numeric values ("10M") in the config file.
  *
  * X-1.10       Camiel Vanderhoeven                             26-FEB-2008
  *      Moved DMA code into it's own class (CDMA)
  *
  * X-1.9        Camiel Vanderhoeven                             16-FEB-2008
  *      Added Symbios 53C810 controller.
  *
  * X-1.8        Camiel Vanderhoeven                             20-JAN-2008
  *      Added X11 GUI.
  *
  * X-1.7        Camiel Vanderhoeven                             19-JAN-2008
  *      Added win32 GUI.
  *
  * X-1.6        Camiel Vanderhoeven                             05-JAN-2008
  *      Added CDiskDevice class.
  *
  * X-1.5        Camiel Vanderhoeven                             02-JAN-2008
  *      Better handling of configuration errors.
  *
  * X-1.4        Camiel Vanderhoeven                             28-DEC-2007
  *      Keep the compiler happy.
  *
  * X-1.3        Camiel Vanderhoeven                             14-DEC-2007
  *      Add support for Symbios SCSI controller.
  *
  * X-1.2        Camiel Vanderhoeven                             12-DEC-2007
  *      Add support for file- and RAM-disk.
  *
  * X-1.1        Camiel Vanderhoeven                             10-DEC-2007
  *      Initial version in CVS.
  **/
#if !defined(__CONFIGURATOR_H__)
#define __CONFIGURATOR_H__

#include <stdio.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#define CFG_MAX_CHILDREN  25
#define CFG_MAX_VALUES    50

typedef enum
{
  c_none,

  // chipsets
  c_clipper,
  c_jensen,
  c_pelican,

  // system devices
  c_ev68cb,
  c_ev4,
  c_serial,
  c_floppy,

  // isa cards
  c_mpu401,
  c_wss,
  c_aha1742,
  c_de422,
  c_number9_gxe,

  // pci devices
  c_ali,
  c_ali_ide,
  c_ali_usb,
  c_ali_pmu,
  c_vga,
  c_s3,
  c_gloria,
  c_cirrus,
  c_radeon,
  c_powerstorm,
  c_dec21143,
  c_lsi53c1020,
  c_sym53c895,
  c_sym53c810,
  c_es1370,
  c_es1371,

  // disk devices
  c_file,
  c_device,
  c_ramdisk,

  // gui's
  c_gui_null,
  c_sdl,
  c_win32,
  c_x11,
  c_tcds,
  c_lance,
  c_sandpiper,
  c_flamingo,
  c_hx,
  c_ruby,
  c_ev6v,
  c_kdm70,
  c_count
} classid;

struct classinfo
{
  const char* name;
  classid id;
  int flags;
  const char* const* known_values;

  bool is_system() const;
  bool is_display() const;
  bool is_pci() const;
  bool is_disk() const;
};
bool is_isa_card(const classinfo& device, const char* name);

// Unknown IDs and names return c_none with null name and values.
const classinfo& registered_class(int id);
const classinfo& registered_class(const char* name);

// Fixed PCI addresses on Clipper.
inline constexpr char PCI_SLOT_ALI[] = "pci0.7";
inline constexpr char PCI_SLOT_IDE[] = "pci0.15";
inline constexpr char PCI_SLOT_PMU[] = "pci0.17";
inline constexpr char PCI_SLOT_USB[] = "pci0.19";

/**
 * Expansion slots take cards, fixed slots reserve devices and logical slots use IDs.
 **/
enum SlotKind { SLOT_EXPANSION, SLOT_FIXED, SLOT_LOGICAL };

/**
 * Inclusive slot range on one bus. Logical slots ignore the bounds.
 **/
struct ConfigSlotRange
{
  std::string_view bus_type;
  unsigned bus;
  SlotKind kind;
  unsigned first = 0, last = 0;
  classid device = c_none;
  const char* fixed_name = nullptr;
};

/**
 * Return all bus types and slot ranges for a board in menu order.
 **/
const std::vector<ConfigSlotRange>& config_slot_ranges(classid board);

/**
 * Find a slot by bus type, bus number and slot number, or return nullptr.
 **/
const ConfigSlotRange* config_slot(classid board, std::string_view type, unsigned bus, unsigned slot);

/**
 * Normalize a slot name for comparison without changing the configuration.
 **/
std::string config_slot_name(std::string name);

/**
 * One drive position and the index of its configured child, if occupied.
 **/
struct ConfigDriveSlot
{
  unsigned bus, unit;
  std::string label, details = "";
  bool host = false;
  int child = -1;

  std::string name() const { return "disk" + std::to_string(bus) + "." + std::to_string(unit); }
};

/**
 * List the controller's wired positions, including reserved SCSI IDs.
 **/
std::vector<ConfigDriveSlot> config_drive_slots(classid board, classid controller);

/**
 * Match a drive name using the controller's addressing rules.
 **/
ConfigDriveSlot* config_drive_slot(std::vector<ConfigDriveSlot>& slots, classid controller, const char* name);

struct ConfigBoardLimits
{
  classid cpu;
  int max_cpus, default_mhz;
  int min_bits, max_bits, default_bits;
  bool cxturbo;
  classid alternate_cpu = c_none;

  int memory_bits(const char* text) const;
};

constexpr ConfigBoardLimits config_board_limits(classid board)
{
  switch (board)
  {
  case c_clipper:   return {c_ev68cb, 4, 500, 22, 35, 27, false};
  case c_jensen:    return {c_ev4,    1, 500, 24, 27, 27, false};
  case c_pelican:   return {c_ev4,    1, 150, 24, 28, 25, true};
  case c_sandpiper: return {c_ev4,    1, 133, 25, 29, 25, false};
  case c_flamingo:  return {c_ev4,    1, 150, 25, 30, 25, true};
  case c_ruby:      return {c_ev4,    6, 182, 26, 31, 26, false, c_ev6v};
  default:          return {};
  }
}

class CConfigurator
{
public:
  const char* get_gui_name() const;
  static bool is_cpu_class(const char* value);
  std::string get_device_path() const
  {
    std::string path = pParent ? pParent->get_device_path() : std::string();
    const std::string name = myName ? myName : "";
    // Keep the original ES40 device paths for snapshots and display bindings.
    const std::string value = myClassId == c_clipper ? "tsunami" : (myValue ? myValue : "");
    return path + "/" + std::to_string(name.size()) + ":" + name +
      "=" + std::to_string(value.size()) + ":" + value;
  }

  // Defer root initialization to inspect startup options.
  CConfigurator(class CConfigurator* parent, char* name, char* value,
    char* text, size_t textlen, bool initialize_root = true);
  ~CConfigurator(void);

  char* strip_string(char* c);
  void    add_value(char* n, char* v);

  char* get_text_value(const char* n) { return get_text_value(n, (char*)0); };
  char* get_text_value(const char* n, const char* def);

  bool    get_bool_value(const char* n) { return get_bool_value(n, false); };
  bool    get_bool_value(const char* n, bool def);

  u64 get_num_value(const char* n, bool decimal_suffixes)
  {
    return get_num_value(n, decimal_suffixes, 0);
  };
  u64             get_num_value(const char* n, bool decimal_suffixes, u64 def);

  classid         get_class_id() { return myClassId; };
  void* get_device() { return myDevice; };
  int             get_flags() { return myFlags; };

  char* get_myName() { return myName; };
  char* get_myValue() { return myValue; };
  CConfigurator* get_myParent() { return pParent; };
  CConfigurator *find_direct_child(const char *name);

  void            initialize(bool resume = false, class CSuspendMedia* media = nullptr);
  bool            is_resuming() const { return pParent ? pParent->is_resuming() : resume_startup; }
  void            warn_deprecated_sys0(FILE* output = stdout) const;
  const char*     isa_card_config_error(const CConfigurator* card, const char* name, classid type, const char* io_port) const;
  const char*     isa_config_error() const;
  static std::optional<bool> parse_win32_workstation(const char* value);
  bool            win32_workstation_enabled() const;

#ifndef CONFIGURATION_ONLY
  bool            has_graphics_console() const;
  bool            supports_suspend() const;
#else
  CConfigurator(class CConfigurator* parent, char* name, char* value);
  CConfigurator *add_draft_child(char *name, char *value);
  CConfigurator *attach_child(std::unique_ptr<CConfigurator> child);
  bool implicit_controller = false;
  void set_myName(char *name) { myName = strdup(name); };
  void set_myValue(const char *value) { myValue = strdup(value); }
  int editor_child_count() const { return iNumChildren; }
  CConfigurator *editor_child(int i) const { return pChildren[i]; }
  int editor_value_count() const { return iNumValues; }
  const char *editor_value_name(int i) const { return pValues[i].name; }
  const char *editor_value(int i) const { return pValues[i].value; }
  /** Roll back a device form if one of its settings exceeds the block limit. **/
  template<class Edit> void edit_values(Edit edit)
  {
    char *name = myName, *value = myValue;
    const int count = iNumValues;
    SCfg_Value saved[CFG_MAX_VALUES];
    for (int i = 0; i < count; ++i) saved[i] = pValues[i];
    try { edit(); }
    catch (...)
    {
      myName = name;
      myValue = value;
      iNumValues = count;
      for (int i = 0; i < count; ++i) pValues[i] = saved[i];
      throw;
    }
  }
  void set_value(char* name, char* value);
  void remove_value(char *name);
  CConfigurator *find_child(const char *name);
  CConfigurator *find_child_myValue(const char *myValue);
  std::vector<CConfigurator *> find_children_myValue(const char *myValue);
  void remove_child(const char *name);
  void remove_child(CConfigurator *child);
  void remove_all_children(void);
  void write_configuration(FILE *fp, int indent = 0);
#endif
private:
#ifdef CONFIGURATION_ONLY
  std::vector<std::unique_ptr<CConfigurator>> removed_children;
#endif
  class CConfigurator* pParent;
  bool resume_startup = false;
  class CConfigurator* pChildren[CFG_MAX_CHILDREN];
  int                   iNumChildren;
  char* myName;
  char* myValue;
  void* myDevice;
  classid               myClassId;
  int                   myFlags;
  int                   iNumValues;
  bool                  legacy_tsunami = false;
  struct SCfg_Value
  {
    char* name;
    char* value;
  } pValues[CFG_MAX_VALUES];
};
#endif //!defined(__CONFIGURATOR_H__)
