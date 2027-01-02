/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by Martin Vorländer
 * Copyright (C) 2026 by gdwnldsKSC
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

// Shared configuration editor: option definitions, validation and workflows.
#include "StdAfx.h"
#include "ConfigEditor.h"
#include "ConfigDocument.h"
#include "ISASlot.h"
#include <initializer_list>
#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#endif
#include "Configurator.h"
#include "gui/win32_hotkey.h"
#include "io/SerialListenAddress.h"
#include "network/DecStationRom.h"
#include "network/NetworkBackend.h"
#include "system/FlashImage.h"
#include <cmath>
#include <regex>
#ifdef HAVE_PCAP
#include <pcap/pcap.h>
#ifdef _WIN32
#include "network/Npcap.h"
#endif
#endif
using namespace std;

static constexpr auto clipper_limits = config_board_limits(c_clipper);
static constexpr auto pelican_limits = config_board_limits(c_pelican);
static constexpr int MAX_CPUS = clipper_limits.max_cpus;
static constexpr int LOW_MEM_BITS = clipper_limits.min_bits, HI_MEM_BITS = clipper_limits.max_bits;

// Forms: Strings for negative and affirmative answer
#define STR_NO "no"   // "no" , "false", "0"
#define STR_YES "yes" // "yes", "true" , "1"

// Preferred terminal positions (ignored by graphical frontends)
#define MENU_1ST_LEVEL 1, 4
#define MENU_2ND_LEVEL 4, 7
#define MENU_3RD_LEVEL 7, 10
#define MENU_4TH_LEVEL 10, 13

static EditorUI *editor_ui;
static std::unique_ptr<ConfigDocument> configuration_document;
static std::filesystem::path configuration_directory;
static std::vector<bool> changed_fields;
static std::set<CConfigurator *> existing_form_nodes;

static void remember_form_nodes(CConfigurator *node)
{
    existing_form_nodes.insert(node);
    for (int i = 0; i < node->editor_child_count(); ++i) remember_form_nodes(node->editor_child(i));
}
static void set_form_value(CConfigurator *node, size_t field, const char *name,
                           const char *value, bool force = false)
{
    if (force || !existing_form_nodes.count(node) || changed_fields.at(field))
        node->set_value(strdup(name), strdup(value));
}
CConfigurator *theConfig = nullptr, *sys0 = nullptr;

void show_text(const char *title, const char *text)
{ if (text) editor_ui->text(title, text); }
size_t show_menu(const char *title, MenuEntry_t entry[], size_t count, int y, int x)
{ return editor_ui->menu(title, entry, count, y, x); }

static void editor_choices(EditorField *field, const char *const *choices)
{
    field->type = EditorField::Type::Choice;
    for (size_t i = 0; choices[i]; ++i) field->choices.emplace_back(choices[i]);
}
static void editor_pattern(EditorField *field, const char *pattern)
{ field->type = EditorField::Type::Pattern; field->pattern = pattern; }
static void editor_number(EditorField *field, EditorField::Type type, int precision, double low, double high)
{ field->type = type; field->precision = precision; field->minimum = low; field->maximum = high; }

EditorField prepare_editor_field(const FormEntry_t& entry, const char *preset)
{
    EditorField field;
    field.value = preset ? preset : (entry.preset ? entry.preset : "");
    if (entry.choices)
    {
        field.type = EditorField::Type::Choice;
        field.choices = *entry.choices;
    }
    if (entry.validation_callback) entry.validation_callback(&field);
    if (field.type == EditorField::Type::Choice && field.choices == vector<string>{STR_NO, STR_YES})
    {
        // Unify boolean values read from config file
        if (!strcasecmp(field.value.c_str(), "no") || !strcasecmp(field.value.c_str(), "false") || field.value == "0")
            field.value = STR_NO;
        if (!strcasecmp(field.value.c_str(), "yes") || !strcasecmp(field.value.c_str(), "true") || field.value == "1")
            field.value = STR_YES;
    }
    return field;
}

/** Accept the common key names without requiring a running GUI. **/
static bool valid_shortcut(string key)
{
    key = trim_win32_hotkey(key);
    if (win32_hotkey_text_equals(key, "none")) return true;
    unsigned modifiers = 0;
    for (;;)
    {
        const size_t plus = key.find('+');
        if (plus == string::npos) break;
        const auto bit = parse_win32_hotkey_modifier(trim_win32_hotkey(key.substr(0, plus)));
        if (!bit) break;
        if (modifiers & bit) return false;
        modifiers |= bit;
        key = trim_win32_hotkey(key.substr(plus + 1));
    }
    static const regex names(
        "[!-~]|F([1-9]|1[0-9]|2[0-4])|PageUp|PageDown|PgUp|PgDn|PageDn|Insert|Ins|Delete|Del|Escape|Esc|"
        "Home|End|Return|Backspace|Tab|Space|CapsLock|PrintScreen|ScrollLock|Pause|Left|Right|Up|Down|"
        "NumLock|Keypad ([0-9+*/.-]|Enter)|(Keypad|Kp)(Plus|Minus)", regex::extended | regex::icase);
    return regex_match(key, names);
}

bool validate_editor_field(EditorField& field, const EditorField *initial)
{
    const string& value = field.value;
    // Preserve untouched legacy values, but normalize known choices.
    const bool unchanged = initial && initial->value == value;
    if (unchanged && field.type != EditorField::Type::Choice) return true;
    switch (field.type)
    {
    case EditorField::Type::Choice:
        for (const auto& choice : field.choices)
            if (!strcasecmp(value.c_str(), choice.c_str())) { field.value = choice; return true; }
        return unchanged;
    case EditorField::Type::Integer:
    case EditorField::Type::Number:
    {
        if (value.empty()) return false;
        char *end;
        errno = 0;
        double number = strtod(value.c_str(), &end);
        if (end == value.c_str() || *end || errno || !isfinite(number)) return false;
        if (field.type == EditorField::Type::Integer && value.find_first_not_of("+-0123456789") != string::npos) return false;
        return number >= field.minimum && number <= field.maximum;
    }
    case EditorField::Type::Shortcut:
        return valid_shortcut(value);
    case EditorField::Type::Pattern:
        return regex_match(value, regex(field.pattern, regex::extended));
    default: return true;
    }
}

static bool same_form_value(const EditorField& initial, const char *value)
{
    if (initial.value == value) return true;
    if (initial.type == EditorField::Type::Choice) return !strcasecmp(initial.value.c_str(), value);
    if (initial.type != EditorField::Type::Integer && initial.type != EditorField::Type::Number) return false;
    auto before = initial;
    return validate_editor_field(before) && strtod(before.value.c_str(), nullptr) == strtod(value, nullptr);
}

FormValues_t show_form(const char *title, FormEntry_t entry[], FormValues_t preset,
                       size_t count, FormCheckFuncPtr check)
{
    existing_form_nodes.clear(); remember_form_nodes(theConfig);
    vector<EditorField> fields;
    for (size_t i = 0; i < count; ++i) fields.push_back(prepare_editor_field(entry[i], preset ? preset[i] : nullptr));
    const auto initial = fields;
    while (editor_ui->form(title, entry, fields))
    {
        bool valid = true;
        for (size_t i = 0; i < count; ++i)
            if (!validate_editor_field(fields[i], &initial[i]))
            {
                string error = string("Invalid value for ") + entry[i].label + ".";
                show_text("Error", error.c_str()); valid = false; break;
            }
        if (!valid) continue;
        auto values = (FormValues_t)calloc(count, sizeof(char *));
        for (size_t i = 0; i < count; ++i) values[i] = strdup(fields[i].value.c_str());
        changed_fields.resize(count);
        for (size_t i = 0; i < count; ++i)
            changed_fields[i] = !same_form_value(initial[i], values[i]);
        try
        {
            if (!check || check(entry, count, values))
            {
                return values;
            }
        }
        catch (...) { for (size_t i = 0; i < count; ++i) free(values[i]); free(values); throw; }
        for (size_t i = 0; i < count; ++i) free(values[i]);
        free(values);
    }
    return nullptr;
}

/**
 * Convert an integer to a string.
 **/
inline string i2s(int x)
{
    // From src/NumberQuestion.h
    ostringstream o;
    o << x;
    return o.str();
}

/**
 * Convert a string to an integer.
 *
 * Throws a CLogicException when the input is not numeric.
 **/
inline int s2i(const string x)
{
    // From src/NumberQuestion.h
    istringstream i(x);
    int x1;
    char c;
    if (!(i >> x1) || i.get(c))
        FAILURE_1(Logic, "invalid integer conversion of '%s'", x.c_str());
    return x1;
}

/**
 * Convert memory size to memory bits
 * (assumes mem_size is a power of 2)
 *
 * Throws a CLogicException when 'mem_size' does not end in 'M', 'm', 'G', or 'g'.
 **/
int memory_size2bits(char *mem_size)
{
    char unit = mem_size[strlen(mem_size) - 1];
    u64 amount = atoi(mem_size);
    int mem_bits = 0;
    switch (unit)
    {
    case 'm':
    case 'M':
        amount *= 1024 * 1024;
        break;
    case 'g':
    case 'G':
        amount *= 1024 * 1024 * 1024;
        break;
    default:
        FAILURE_1(Logic, "Unrecognized memory size: '%s'", mem_size);
        break;
    }
    while ((amount & 1) == 0 && amount != 0)
    {
        ++mem_bits;
        amount >>= 1;
    }
    return mem_bits;
}

/**
 * Convert memory bits to memory size.
 *
 * Throws a CLogicException when 'mem_bits' is not in the range LOW_MEM_BITS .. HI_MEM_BITS.
 **/
string memory_bits2size(int mem_bits)
{
    if (mem_bits < LOW_MEM_BITS || mem_bits > HI_MEM_BITS)
        FAILURE_1(Logic, "Memory bits out of range: '%d'", mem_bits);

    // from es40-cfg.cpp
    string unit = "";
    int j = mem_bits;
    if (mem_bits < 30)
    {
        // Megabyte-range.
        j -= 20;
        unit = "M";
    }
    else
    {
        // Gigabyte range.
        j -= 30;
        unit = "G";
    }
    return (i2s(1 << j) + unit);
}

static void initialize_configuration(const ConfigFileSnapshot& input)
{
    if (input.exists)
    {
        configuration_document.reset(new ConfigDocument(input.text));
        theConfig = configuration_document->configuration();
        return;
    }

    char minimal_config[] = "sys0 = clipper { cpu0 = ev68cb {} }";
    theConfig = new CConfigurator(nullptr, NULL, NULL, minimal_config, strlen(minimal_config));
    configuration_document.reset(new ConfigDocument(""));
    configuration_document->bind(theConfig);
}

static bool same_file(const filesystem::path& first, const filesystem::path& second)
{
    std::error_code ignored;
    if (first == second || filesystem::equivalent(first, second, ignored)) return true;
    return first.filename() == second.filename() &&
           filesystem::equivalent(first.parent_path(), second.parent_path(), ignored);
}

// A null destination selects stdout.
static void write_configuration(const ConfigFileSnapshot& input, const ConfigFileSnapshot *destination,
                                const string& text)
{
    if (!destination)
    {
#ifdef _WIN32
        const int mode = _setmode(_fileno(stdout), _O_BINARY);
#endif
        bool failed = fwrite(text.data(), 1, text.size(), stdout) != text.size();
        failed = fflush(stdout) != 0 || failed;
#ifdef _WIN32
        _setmode(_fileno(stdout), mode);
#endif
        if (failed) FAILURE(Configuration, "failed to write configuration to stdout");
        return;
    }
    if (input.exists && destination->exists && text != destination->text)
    {
        auto backup = destination->path;
        backup += ".bak";
        if (same_file(backup, input.path) || same_file(backup, input.requested_path))
            throw runtime_error("The backup would replace the input configuration. Choose another output file.");
    }
    save_config_file(*destination, text);
}

/** Build new devices outside the live child list until all fields have been checked. **/
static unique_ptr<CConfigurator> new_device(CConfigurator *parent, const string& name, const char *type)
{
    return make_unique<CConfigurator>(parent, strdup(name.c_str()), strdup(type), nullptr, 0);
}

// Keep extra attributes and nested blocks when editing an existing device.
static CConfigurator *edit_node(CConfigurator *parent, CConfigurator *node,
                                const std::string& name, const char *type)
{
    if (!node) return new CConfigurator(parent, (char *)name.c_str(), (char *)type);
    if (strcasecmp(node->get_myName(), name.c_str())) node->set_myName((char *)name.c_str());
    if (strcasecmp(node->get_myValue(), type)) node->set_myValue(type);
    return node;
}

/**
 * List expansion slots of one bus type in the current board's menu order.
 **/
vector<pair<unsigned, unsigned>> expansion_slots(string_view type)
{
    vector<pair<unsigned, unsigned>> slots;
    for (const auto& range : config_slot_ranges(registered_class(sys0->get_myValue()).id))
    {
        if (range.bus_type != type || range.kind != SLOT_EXPANSION) continue;
        for (unsigned slot = range.first; slot <= range.last; ++slot)
            slots.emplace_back(range.bus, slot);
    }
    return slots;
}

/**
 * Combine bus, slot to a PCI slot string
 */
inline string pcislot_str(int bus, int slot)
{
    return i2s(bus) + "." + i2s(slot);
}

/**
 * Return the device at a canonical PCI address such as pci0.1, or nullptr if vacant.
 **/
CConfigurator *get_pcislot(const string& name)
{
    for (int i = 0; i < sys0->editor_child_count(); ++i)
    {
        CConfigurator *child = sys0->editor_child(i);
        if (config_slot_name(child->get_myName()) == name) return child;
    }
    return nullptr;
}

/**
 * Return the config object in PCI slot "<bus>.<slot>",
 * or nullptr if there's no object in that slot.
 **/
CConfigurator *get_pcislot(int bus, int slot)
{
    return get_pcislot("pci" + pcislot_str(bus, slot));
}

/**
 * Test whether there's a config object in PCI slot "<bus>.<slot>".
 */
bool is_pcislot_free(int bus, int slot)
{
    return (get_pcislot(bus, slot) == nullptr);
}

/** First vacant PCI add-in position in board order. **/
static string find_first_free_pcislot()
{
    for (const auto& [bus, slot] : expansion_slots("pci"))
        if (is_pcislot_free(bus, slot)) return pcislot_str(bus, slot);
    return {};
}

/**
 * Return the name of the config object in PCI slot "<bus>.<slot>",
 * or "-" if there's no object in that slot.
 */
static string device_in_pcislot(int bus, int slot)
{
    CConfigurator *c = get_pcislot(bus, slot);
    return c ? config_device_model(c->get_myValue(), c->get_text_value("model")) : "-";
}

/**
 * General validation routines
 **/

void validation_yes(EditorField *field)
{
    const char *choices[] = {
        STR_YES,
        NULL};
    editor_choices(field, choices);
}

void validation_yes_no(EditorField *field)
{
    const char *choices[] = {
        STR_NO,
        STR_YES,
        NULL};
    editor_choices(field, choices);
}

void validation_optional_datetime(EditorField *field)
{
    // Preceeding and trailing optional blanks added for trimming the field,
    // see form_field_validation(3X) manpage
    editor_pattern(field,
                   "^ *"
                   "([0-9]{4}-[0-9]{2}-[0-9]{2})?"
                   "( [0-9]{2}:[0-9]{2}:[0-9]{2})?"
                   " *$");
}

void validation_file(EditorField *field)
{
    field->file = EditorField::File::Input;
}

static void validation_output_file(EditorField *field)
{
    field->file = EditorField::File::Output;
}

static void validation_program_file(EditorField *field)
{
    field->file = EditorField::File::Program;
}

std::filesystem::path editor_file_location(const std::filesystem::path& draft)
{
    namespace fs = std::filesystem;
    const auto path = configuration_directory / draft;
    std::error_code error;
    if (fs::is_directory(path, error)) return path / "";
    if (!draft.empty() && fs::is_directory(path.parent_path(), error)) return path;
    return configuration_directory / "";
}

std::filesystem::path editor_file_selection(const std::filesystem::path& path, EditorField::File file)
{
    namespace fs = std::filesystem;
    if (path.empty()) return {};
    const auto absolute = fs::absolute(path);
    // The manager runs each machine in its configuration directory. Standalone
    // launches can use another working directory, and programs use the host search path.
    if (file != EditorField::File::Program && fs::current_path() == configuration_directory)
    {
        const auto relative = absolute.lexically_relative(configuration_directory);
        if (!relative.empty() && *relative.begin() != "..") return relative;
    }
    return absolute;
}

void validation_pcislot(EditorField *field)
{
    const auto current = config_slot_name("pci" + field->value);
    field->type = EditorField::Type::Choice;
    for (const auto& [bus, slot] : expansion_slots("pci"))
    {
        const auto location = pcislot_str(bus, slot);
        if (current == "pci" + location) field->choices.push_back(field->value);
        else if (is_pcislot_free(bus, slot)) field->choices.push_back(location);
    }
}

/**
 * General helper routines
 **/

size_t fentry_index(FormEntry_t *entry, size_t num_entries, const char *name)
{
    for (size_t i = 0; i < num_entries; ++i)
        if (!strcmp(entry[i].label, name))
            return i;

    FAILURE_1(Logic, "Form entry '%s' not found", name);
}

/**
 * Routine for adding disks
 **/

void validation_disk_type(EditorField *field)
{
    const char *choices[] = {
        "file",
        "device",
        "ramdisk",
        NULL};
    editor_choices(field, choices);
}

void validation_disk_file(EditorField *field)
{
    field->file = EditorField::File::Disk;
}

void validation_disk_hd_cd(EditorField *field)
{
    const char *choices[] = {
        "disk",
        "cd-rom",
        NULL};
    editor_choices(field, choices);
}

void validation_disk_autocreate_size(EditorField *field)
{
    // Preceeding and trailing optional blanks added for trimming the field,
    // see form_field_validation(3X) manpage
    // (..)? to allow leaving field empty
    editor_pattern(field, "^ *([0-9]+[KkMmGg]?)? *$");
}

static void validation_floppy_media(EditorField *field)
{
    const char *choices[] = {"Empty drive", "Use an existing image", "Create a new image", NULL};
    editor_choices(field, choices);
}

static void validation_floppy_capacity(EditorField *field)
{
    const char *choices[] = {"360K", "720K", "1200K", "1440K", "2880K", NULL};
    if (field->value.empty()) field->value = "1440K";
    editor_choices(field, choices);
    // Keep an existing custom capacity available without rewriting its spelling.
    if (find(field->choices.begin(), field->choices.end(), field->value) == field->choices.end())
        field->choices.push_back(field->value);
}

void validation_disk_format(EditorField *field)
{
    const char *choices[] = {"auto", "raw", "qcow2", NULL};
    editor_choices(field, choices);
}

void validation_disk_autocreate_format(EditorField *field)
{
    const char *choices[] = {"raw", "qcow2", NULL};
    editor_choices(field, choices);
}

bool editor_file_can_create(EditorField::File file, const FormEntry_t entries[], size_t count,
                            const std::function<std::string(size_t)>& value)
{
    if (file != EditorField::File::Disk) return file == EditorField::File::Output;

    // Use the current form values, including changes that have not been applied yet.
    bool create = false;
    for (size_t i = 0; i < count; ++i)
    {
        const auto rule = entries[i].validation_callback;
        if (rule == validation_disk_type && strcasecmp(value(i).c_str(), "file")) return false;
        if (rule == validation_disk_hd_cd && !strcasecmp(value(i).c_str(), "cd-rom")) return false;
        if (rule == validation_floppy_media) create = value(i) == "Create a new image";
        if (rule == validation_disk_autocreate_size) create = !value(i).empty();
    }
    return create;
}

/** Disk-only controllers omit the CD-ROM selector. **/
static size_t disk_kind_field(const FormEntry_t entry[], size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (entry[i].validation_callback == validation_disk_hd_cd) return i;
    return count;
}

static bool check_disk_values(FormEntry_t entry[], size_t num_entries, FormValues_t values, bool is_floppy)
{
    const char *disk_type = values[fentry_index(entry, num_entries, "Type")];
    const bool file = !strcasecmp(disk_type, "file");
    const bool floppy_file = is_floppy && file;
    const char *floppy_media = is_floppy ? values[fentry_index(entry, num_entries, "Media")] : "";
    const size_t kind = disk_kind_field(entry, num_entries);
    // Only the explicit empty-drive choice leaves a floppy without media.
    const bool removable_file = file &&
        (is_floppy ? !strcmp(floppy_media, "Empty drive") :
         kind < num_entries && !strcmp(values[kind], "cd-rom"));
    const char *path = values[fentry_index(entry, num_entries, "File / Device name")];
    if ((file || !strcasecmp(disk_type, "device")) && !path[0] && !removable_file)
    {
        string msg = string("No ") + disk_type + " name has been specified.";
        show_text("Error", msg.c_str());
        return false;
    }

    const bool file_disk = file && !is_floppy && !removable_file;
    if (!is_floppy)
    {
        const size_t overlay = fentry_index(entry, num_entries, "QCOW2 overlay file");
        // Converting a disk drops its old overlay. Reject a newly supplied incompatible path.
        if (values[overlay][0] && !file_disk && changed_fields[overlay])
        {
            show_text("Error", "A QCOW2 overlay requires a file-backed hard disk.");
            return false;
        }
        if (file_disk && !strcmp(values[overlay], path))
        {
            show_text("Error", "The QCOW2 overlay and base image must be different files.");
            return false;
        }
    }

    const size_t idx = fentry_index(entry, num_entries, "Autocreate size");
    if (floppy_file && !strcmp(floppy_media, "Create a new image") && !values[idx][0])
    {
        show_text("Error", "Choose a capacity for the new floppy image.");
        return false;
    }
    if (!strcasecmp(disk_type, "ramdisk") && !strcmp(values[idx], ""))
    {
        show_text("Error", "Autocreate size can't be empty for type 'ramdisk'.");
        return false;
    }

    const char *format = values[fentry_index(entry, num_entries, "Image format (auto, raw, qcow2)")];
    const char *create_format = values[fentry_index(entry, num_entries, "Autocreate format (raw, qcow2)")];
    const bool non_raw = (strcmp(format, "auto") && strcmp(format, "raw")) || strcmp(create_format, "raw");
    if (non_raw && !file_disk)
    {
        show_text("Error", "Non-raw image formats require a file-backed hard disk.");
        return false;
    }

    return true;
}

bool check_add_disks(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return check_disk_values(entry, num_entries, values, false);
}

static bool check_add_floppy_disks(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return check_disk_values(entry, num_entries, values, true);
}

/**
 * Match configured drives before offering empty positions or removals.
 **/
static vector<ConfigDriveSlot> disk_menu_slots(CConfigurator *controller, classid type, bool vacant_only = false)
{
    auto slots = config_drive_slots(registered_class(sys0->get_myValue()).id, type);
    if (slots.empty()) return {};
    if (controller)
    {
        for (int i = 0; i < controller->editor_child_count(); ++i)
        {
            auto *drive = controller->editor_child(i);
            const char *name = drive->get_myName();
            if (type == c_aha1742 && !strcasecmp(name, "fdc0") &&
                registered_class(drive->get_myValue()).id == c_floppy) continue;
            auto *slot = config_drive_slot(slots, type, name);
            const char *error = nullptr;
            if (!slot) error = "Invalid drive position";
            else if (slot->child >= 0) error = "Duplicate drive position";
            else if (!registered_class(drive->get_myValue()).is_disk()) error = "This position requires a drive";
            else if (slot->host && (type == c_tcds || vacant_only)) error = "SCSI ID 7 is reserved for the host";
            if (error)
            {
                if (!vacant_only) show_text("Drive conflict", (string(name) + ": " + error).c_str());
                return {};
            }
            slot->child = i;
            if (slot->host) slot->label += " (host ID, move drive)";
        }
    }
    slots.erase(remove_if(slots.begin(), slots.end(), [vacant_only](const ConfigDriveSlot& slot) {
        return slot.child < 0 ? slot.host : vacant_only;
    }), slots.end());
    return slots;
}

static CConfigurator *disk_in_slot(CConfigurator *controller, const ConfigDriveSlot& slot)
{
    return slot.child < 0 ? nullptr : controller->editor_child(slot.child);
}

static void edit_disk(const char *title, CConfigurator *parent, const vector<ConfigDriveSlot>& slots,
                      size_t sel, bool cdrom = false)
{
    const ConfigDriveSlot& current = slots[sel];
    CConfigurator *c = disk_in_slot(parent, current);
    const auto controller = registered_class(parent->get_myValue()).id;
    const bool is_floppy = controller == c_floppy;
    vector<FormEntry_t> entries = {
        {"Media", "Empty drive", NULL,
         "Empty drive: keep the drive attached with no disk inserted.\n"
         "Use an existing image: use the named file without creating it.\n"
         "Create a new image: create a missing file on first emulator startup; existing files are unchanged.\n"
         "New images are blank and must be formatted by the guest operating system.\n"
         "This choice applies only to type 'file'.",
         validation_floppy_media},
        {"Type", "file", NULL, // no name - config entry myValue
         "Disks can be emulated in several ways.",
         validation_disk_type},
        {"File / Device name", "", NULL, // "file" | "device",
         "Enter the path to the file or device to use for this disk.\n"
         "For floppies, choose Empty drive to leave it empty; otherwise enter an image filename.\n"
         "Leave blank for an empty file-backed CD-ROM drive.\n"
         "This parameter is ignored for type 'ramdisk'.",
         validation_disk_file},
        {"Image format (auto, raw, qcow2)", "auto", "format",
         "Use Tab or Left/Right to select a format.\n"
         "Auto detects an existing image by its header; unrecognized files are raw.\n"
         "Non-raw image formats require a fixed hard disk. Auto is the default.",
         validation_disk_format},
        {"Autocreate format (raw, qcow2)", "raw", "autocreate_format",
         "Format to create when a file is missing and Autocreate size is set.\n"
         "Use Tab or Left/Right to select a format.\n"
         "Choose a supported disk image format; raw is the default. Existing files are unchanged.\n"
         "For a missing file this must match any explicit Image format override.",
         validation_disk_autocreate_format},
        {"Harddisk or CD-ROM", cdrom ? "cd-rom" : "disk", "cdrom",
         "Do you want the OS to see this as a hard-disk, or as a cd-rom?\n"
         "This parameter is ignored for type 'ramdisk' and floppy drives, as they always are disks.",
         validation_disk_hd_cd},
        {"Autocreate size", is_floppy ? "1440K" : "", NULL, // "autocreate_size" | "size"
         is_floppy ?
         "For Create a new image, choose the floppy capacity: 360K, 720K, 1200K (1.2 MB),\n"
         "1440K (1.44 MB), or 2880K (2.88 MB). K means 1024 bytes.\n"
         "The raw image is created on first emulator startup, only if the file is missing.\n"
         "For type 'ramdisk', this is its size. Otherwise this field is ignored." :
         "For type 'file': Do you want the program to create it? And in what size?\n"
         "Leave blank to not autocreate the file.\n"
         "For type 'ramdisk': Required to be non-empty.\n"
         "For type 'device': Ignored.\n"
         "The file/ramdisk will be created the first time the emulator runs.\n"
         "Format: bytes, or a number followed by K (KiB), M (MiB), or G (GiB).",
         is_floppy ? validation_floppy_capacity : validation_disk_autocreate_size},
        {"Read-only?", cdrom ? STR_YES : STR_NO, "read_only",
         "Should the disk be set to read-only?\n"
         "This parameter is ignored for CD-ROMs (always true),\n"
         "and for ramdisks (always false)",
         validation_yes_no},
        {"Offline (failed disk)?", STR_NO, "offline",
         "Inject a disk failure at startup. The drive stays attached and identifiable,\n"
         "but reports not ready and rejects disk I/O until brought online.",
         validation_yes_no},
        {"Disk model number", "", "model_number",
         "Would you like to set a disk model number?",
         NULL},
        {"Revision number", "", "rev_number",
         "Would you like to set a revision number?",
         NULL},
        {"Serial number", "", "serial_number",
         "Would you like to set a serial number?",
         NULL},
        {"QCOW2 overlay file", "", "overlay_file",
         "Optional for file-backed hard disks. Leave blank to use the image directly.\n"
         "Guest writes go to the overlay and leave the raw or QCOW2 base unchanged.\n"
         "A missing overlay is created at the base image's size on first use.\n"
         "An existing overlay must already refer to this base image.",
         validation_output_file}};
    // Floppies use the first field (media), other drives the last (overlay).
    if (is_floppy) entries.pop_back();
    else entries.erase(entries.begin());

    // Keep a legacy CD-ROM setting visible until the user changes it.
    if (controller == c_kdm70 && !(c && c->get_bool_value("cdrom")))
    {
        entries.erase(entries.begin() + disk_kind_field(entries.data(), entries.size()));
        entries[fentry_index(entries.data(), entries.size(), "File / Device name")].description =
            "Enter a hard disk image or device path. RAM disks ignore this field.";
        entries[fentry_index(entries.data(), entries.size(), "Read-only?")].description =
            "Write-protect this disk. RAM disks are always writable.";
    }

    vector<string> positions;
    if (c)
        for (const auto& slot : slots)
            if (&slot == &current || !disk_in_slot(parent, slot))
                positions.push_back(slot.label);
    if (current.host && positions.size() < 2)
    {
        show_text("Drive conflict", "No free target for the drive on host ID 7.");
        return;
    }
    if (positions.size() > 1)
        entries.insert(entries.begin(), {"Position", current.label.c_str(), NULL,
            "Move this drive to a free position on the same controller.\n"
            "The drive settings and image files are kept.", NULL, &positions});

    FormEntry_t *entry = entries.data();
    const size_t num_entries = entries.size();
    const size_t position = positions.size() > 1 ? fentry_index(entry, num_entries, "Position") : num_entries;
    FormValues_t values, preset;
    size_t idx;
    char *disk_type;

    preset = (FormValues_t)calloc(num_entries, sizeof(char *));

    idx = fentry_index(entry, num_entries, "Type");
    preset[idx] = disk_type = (char *)((c != nullptr) ? c->get_myValue() : entry[idx].preset);

    for (size_t i = 0; i < num_entries; ++i)
    {
        if (i == idx || i == position)
            continue;

        if (is_floppy && !strcmp(entry[i].label, "Media"))
        {
            const char *path = c ? c->get_text_value("file", "") : "";
            const char *size = c ? c->get_text_value("autocreate_size", "") : "";
            preset[i] = (char *)(!path[0] ? "Empty drive" :
                size[0] ? "Create a new image" : "Use an existing image");
            continue;
        }

        if (!strcmp(entry[i].label, "Harddisk or CD-ROM") && c != nullptr)
        {
            bool is_cdrom = c->get_bool_value(entry[i].name);
            preset[i] = (char *)(is_cdrom ? "cd-rom" : "disk");
            continue;
        }

        if (entry[i].name != NULL)
        {
            char *p;
            if (c != nullptr && (p = c->get_text_value(entry[i].name)) != NULL)
                preset[i] = p;
            else
                preset[i] = (char *)entry[i].preset;
            continue;
        }

        if (c != nullptr)
        {
            if (!strcmp(entry[i].label, "File / Device name"))
            {
                if (!strcasecmp(disk_type, "file") || !strcasecmp(disk_type, "device"))
                    preset[i] = c->get_text_value(disk_type, !strcasecmp(disk_type, "file") ? "" : "?");
                else
                    preset[i] = (char *)entry[i].preset;
                continue;
            }
            if (!strcmp(entry[i].label, "Autocreate size"))
            {
                if (!strcasecmp(disk_type, "ramdisk"))
                    preset[i] = c->get_text_value("size", "512M");
                else if (!strcasecmp(disk_type, "file"))
                    preset[i] = c->get_text_value("autocreate_size", "");
                else
                    preset[i] = (char *)entry[i].preset;
                continue;
            }

            FAILURE_1(Logic, "No handling of preset '%s'", entry[i].label);
        }

        preset[i] = (char *)entry[i].preset;
    }

    const string subtitle = string(title) + ": " + current.label;
    FormCheckFuncPtr check = is_floppy ? check_add_floppy_disks : check_add_disks;
    if (current.host)
        check = [](FormEntry_t fields[], size_t count, FormValues_t values) {
            if (changed_fields[fentry_index(fields, count, "Position")]) return check_add_disks(fields, count, values);
            show_text("Drive conflict", "Move the drive off host ID 7 before saving.");
            return false;
        };
    values = show_form(subtitle.c_str(), entry, preset, num_entries, check);

    free(preset);
    if (!values) return;

    // Rename the existing block in place. A move alone must leave all settings intact.
    string disk_name = c ? c->get_myName() : current.name();
    bool move_only = false;
    if (position < num_entries && changed_fields[position])
    {
        for (const auto& slot : slots)
            if (slot.label == values[position]) disk_name = slot.name();
        move_only = count(changed_fields.begin(), changed_fields.end(), true) == 1;
    }
    disk_type = values[fentry_index(entry, num_entries, "Type")];
    const bool type_changed = c && strcasecmp(c->get_myValue(), disk_type);
    auto added = c ? nullptr : new_device(parent, disk_name, disk_type);
    c = added ? added.get() : edit_node(parent, c, disk_name, disk_type);
    if (!move_only)
    {
        bool is_ramdisk = !strcasecmp(disk_type, "ramdisk");
        const bool floppy_file = is_floppy && !strcasecmp(disk_type, "file");
        const size_t media_idx = is_floppy ? fentry_index(entry, num_entries, "Media") : num_entries;
        const bool media_changed = floppy_file && changed_fields[media_idx];
        const bool empty_floppy = floppy_file && !strcmp(values[media_idx], "Empty drive");
        const bool create_floppy = floppy_file && !strcmp(values[media_idx], "Create a new image");

        const size_t kind = disk_kind_field(entry, num_entries);
        bool is_cdrom = kind < num_entries && !strcmp(values[kind], "cd-rom");
        if (is_cdrom && (is_ramdisk || is_floppy))
        {
            free(values[kind]);
            values[kind] = strdup("disk");
            is_cdrom = false;
        }

        idx = fentry_index(entry, num_entries, "Read-only?");
        if (is_ramdisk)
        {
            free(values[idx]);
            values[idx] = strdup(STR_NO);
        }
        else if (is_cdrom)
        {
            free(values[idx]);
            values[idx] = strdup(STR_YES);
        }

        if (type_changed)
            for (const char *key : {"file", "device", "size", "autocreate_size", "format", "autocreate_format"})
                c->remove_value((char *)key);
        if (is_floppy) c->remove_value((char *)"overlay_file");

        for (size_t i = 0; i < num_entries; ++i)
        {
            if (!strcmp(entry[i].label, "Harddisk or CD-ROM"))
            {
                if (!strcmp(values[i], "cd-rom"))
                    set_form_value(c, i, entry[i].name, STR_YES, type_changed);
                else
                    set_form_value(c, i, entry[i].name, STR_NO, type_changed);
                continue;
            }

            if (entry[i].name != NULL)
            {
                if (!strcmp(entry[i].name, "overlay_file"))
                {
                    if (is_cdrom || strcasecmp(disk_type, "file") || (changed_fields[i] && !values[i][0]))
                        c->remove_value((char *)entry[i].name);
                    else if (values[i][0])
                        set_form_value(c, i, entry[i].name, values[i], type_changed);
                    continue;
                }
                if ((!strcmp(entry[i].name, "format") ||
                     !strcmp(entry[i].name, "autocreate_format")) &&
                    strcasecmp(disk_type, "file"))
                    continue;
                set_form_value(c, i, entry[i].name, values[i], type_changed ||
                    (!strcmp(entry[i].name, "read_only") && kind < num_entries && changed_fields[kind]));
                continue;
            }

            if (!strcmp(entry[i].label, "File / Device name") &&
                (!strcasecmp(disk_type, "file") || !strcasecmp(disk_type, "device")))
            {
                if (values[i][0] && !empty_floppy)
                    set_form_value(c, i, disk_type, values[i], type_changed || media_changed);
                else if (type_changed || media_changed || changed_fields[i])
                    c->remove_value((char *)disk_type);
            }

            if (!strcmp(entry[i].label, "Autocreate size"))
            {
                const size_t length = strlen(values[i]);
                if (length) values[i][length - 1] = (char)toupper((unsigned char)values[i][length - 1]);
                if (is_ramdisk)
                    set_form_value(c, i, "size", values[i], type_changed);
                if (!strcasecmp(disk_type, "file"))
                {
                    if (values[i][0] && (!floppy_file || create_floppy))
                        set_form_value(c, i, "autocreate_size", values[i], type_changed || media_changed);
                    else if (type_changed || media_changed || changed_fields[i])
                        c->remove_value((char *)"autocreate_size");
                }
            }
        }
    }

    for (size_t i = 0; i < num_entries; ++i)
        free(values[i]);
    free(values);
    if (added) parent->attach_child(std::move(added));
}

/** Attach a new onboard controller only after accepting its first drive. **/
static void attach_drive_controller(unique_ptr<CConfigurator> controller, classid type)
{
    if (!controller->editor_child_count()) return;
    controller->implicit_controller = type == c_floppy || type == c_tcds || type == c_kdm70;
    sys0->attach_child(std::move(controller));
}

static void edit_onboard_drive(const char *title, CConfigurator *controller, const char *name, classid type,
                               const vector<ConfigDriveSlot>& slots, size_t sel, bool cdrom = false)
{
    if (controller) return edit_disk(title, controller, slots, sel, cdrom);
    auto added = new_device(sys0, name, registered_class(type).name);
    edit_disk(title, added.get(), slots, sel, cdrom);
    attach_drive_controller(std::move(added), type);
}

static string short_menu_text(string text, size_t limit)
{
    for (char& c : text)
        if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    if (text.size() <= limit) return text;
    size_t end = limit > 3 ? limit - 3 : 0;
    // Do not cut a UTF-8 character in the middle.
    while (end && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return text.substr(0, end) + "...";
}

static bool confirm_removal(const string& target, bool has_children = false)
{
    const string title = "Remove " + short_menu_text(target, 42) +
                         (has_children ? " and its devices?" : "?");
    MenuEntry_t entry[] = {
        {"Cancel", "Keep the current configuration.", NULL},
        {"Remove", "Remove from the configuration when you save.\n"
                   "Image and overlay files are kept.", NULL}};
    return show_menu(title.c_str(), entry, std::size(entry), MENU_2ND_LEVEL) == 1;
}

/** Remove an empty controller only if this draft added it for a drive. **/
static void remove_device(CConfigurator *node)
{
    auto *parent = node->get_myParent();
    parent->remove_child(node);
    if (parent->implicit_controller && !parent->editor_child_count() && !parent->editor_value_count())
        sys0->remove_child(parent);
}

static bool remove_drives(CConfigurator *controller, const vector<ConfigDriveSlot>& slots, const char *target)
{
    vector<CConfigurator *> drives;
    for (const auto& slot : slots)
        if (auto *disk = disk_in_slot(controller, slot)) drives.push_back(disk);
    if (drives.empty()) return true;
    if (!confirm_removal(target)) return false;
    for (auto *disk : drives) remove_device(disk);
    return true;
}

static string disk_menu_summary(CConfigurator *disk, bool floppy, size_t limit = 0)
{
    if (!disk) return "No drive configured";
    const char *type = disk->get_myValue();
    string summary;
    if (!strcasecmp(type, "ramdisk"))
        summary = string("RAM disk - ") + disk->get_text_value("size", "size not configured");
    else if (!strcasecmp(type, "file") || !strcasecmp(type, "device"))
    {
        const bool file = !strcasecmp(type, "file");
        const bool cdrom = !floppy && disk->get_bool_value("cdrom");
        string kind = floppy ? "Floppy" : cdrom ? "CD-ROM" : "Hard disk";
        if (!file) kind += " (host device)";
        if (!cdrom && disk->get_bool_value("read_only")) kind += " [RO]";
        if (file && !floppy && !cdrom && *disk->get_text_value("overlay_file", "")) kind += " [overlay]";
        const string path = disk->get_text_value(file ? "file" : "device", "");
        if (path.empty())
            summary = kind + (file && (floppy || cdrom) ? " - no media" :
                              file ? " - no image configured" : " - no device configured");
        else
        {
            string suffix;
            const char *size = disk->get_text_value("autocreate_size", "");
            if (file && strtoull(size, nullptr, 10) > 0)
                suffix = string(" (create if missing, ") + (limit ? short_menu_text(size, 12) : size) + ")";
            string shown_path = path;
            if (limit)
            {
                // Recognize Unix, Windows and OpenVMS directory syntax.
                const size_t separator = shown_path.find_last_of("/\\]>");
                if (separator != string::npos) shown_path.erase(0, separator + 1);
                const size_t fixed = kind.size() + 3 + suffix.size();
                shown_path = short_menu_text(shown_path, limit > fixed + 3 ? limit - fixed : 3);
            }
            summary = kind + " - " + shown_path + suffix;
        }
    }
    else
        summary = string("Drive type: ") + type;
    return limit ? short_menu_text(summary, limit) : summary;
}

static size_t show_disk_menu(const char *title, CConfigurator *controller,
                             const vector<ConfigDriveSlot>& slots, bool floppy,
                             const char *action, const char *action_help, int y, int x)
{
    vector<string> labels, descriptions;
    for (const auto& slot : slots)
    {
        CConfigurator *disk = disk_in_slot(controller, slot);
        const string prefix = slot.label + ": ";
        labels.push_back(prefix + disk_menu_summary(disk, floppy, 68 - prefix.size()));
        string help = slot.label + " (" + slot.name() + ")\n" + disk_menu_summary(disk, floppy);
        if (!slot.details.empty()) help += "\n" + slot.details;
        if (disk && !strcasecmp(disk->get_myValue(), "file"))
        {
            help += string("\nImage format: ") + disk->get_text_value("format", "auto");
            if (*disk->get_text_value("autocreate_size", ""))
                help += string("\nCreate format: ") + disk->get_text_value("autocreate_format", "raw");
            const char *overlay = disk->get_text_value("overlay_file", "");
            if (*overlay) help += string("\nQCOW2 overlay: ") + overlay;
        }
        descriptions.push_back(help);
    }
    vector<MenuEntry_t> entry;
    for (size_t i = 0; i < slots.size(); ++i)
        entry.push_back({labels[i].c_str(), descriptions[i].c_str(), NULL});
    if (action) entry.push_back({action, action_help, NULL});
    return show_menu(title, entry.data(), entry.size(), y, x);
}

/**
 * Configure drives on the selected SCSI controller.
 **/
void add_scsi_disks(CConfigurator *parent)
{
    const auto type = registered_class(parent->get_myValue()).id;
    while (true)
    {
        const auto slots = disk_menu_slots(parent, type);
        if (slots.empty()) return;
        const size_t sel = show_disk_menu("Configure drives", parent, slots, false,
            "Done", "Finish configuring drives.", MENU_4TH_LEVEL);
        if (sel >= slots.size()) break;
        edit_disk("Configure drives", parent, slots, sel);
    }
}

/**
 * GUI configuration
 **/

bool host_field(const FormEntry_t& entry, const char *backend)
{
    return backend && strcasecmp(backend, "null") && (!entry.backend || !strcasecmp(backend, entry.backend));
}

static const char *gui_error(const FormEntry_t& entry, const char *value, bool mapping)
{
    if (!strcmp(entry.name, "keyboard.map") && mapping && !*value)
        return "No keyboard map has been specified.";
    unsigned modifiers;
    if (!strcmp(entry.name, "hotkey.release_input") && !parse_win32_release_chord(value, modifiers))
        return "Use two or more different modifiers, such as Ctrl+Alt, or none.";
    return nullptr;
}

#if defined(HAVE_SDL) || defined(_WIN32) || defined(HAVE_X11)
void validation_hotkey(EditorField *field)
{
    field->type = EditorField::Type::Shortcut;
}

#define HOTKEY_HELP                                                                       \
    "Values are case-insensitive combinations such as \"Ctrl+F11\" or \"GUI+Shift+M\".\n" \
    "Modifiers, if any, precede exactly one non-modifier key.\n"                          \
    "Supported modifiers are Ctrl, Alt, Shift and GUI; Control, Option, Command,\n"       \
    "Cmd, Super, Win, Windows and Meta are accepted aliases. The key name uses\n"         \
    "SDL's names, including F1-F24, PageUp, PageDown, Home, End, Insert, Delete,\n"       \
    "Escape, letters and digits; PgUp, PgDn, Esc, Del and Ins are also accepted.\n"       \
    "Only the listed modifiers may be held.\n"                                            \
    "Set a binding to \"none\" to disable that keyboard binding.\n"                       \
    "Invalid or duplicate bindings are reported at runtime and\n"                         \
    "the affected actions are disabled."

static bool check_gui(FormEntry_t entry[], size_t count, FormValues_t values)
{
    bool mapping = false;
    for (size_t i = 0; i < count; ++i)
    {
        if (!strcmp(entry[i].name, "keyboard.use_mapping")) mapping = !strcmp(values[i], STR_YES);
        if (changed_fields[i] || mapping)
            if (auto error = gui_error(entry[i], values[i], mapping))
            {
                show_text("Error", error);
                return false;
            }
    }
    return true;
}

static vector<FormEntry_t> gui_keyboard()
{
    return {
        {"keyboard use mapping?", STR_NO, "keyboard.use_mapping",
         "Use a keymap file to translate host keys to guest scancodes.\n"
         "Enable this if you use a non-US keyboard layout.\n"
         "If set to 'yes', keyboard.map must be filled out.",
         validation_yes_no},
        {"keyboard map", "keys.map", "keyboard.map",
         "The keymap file to use when keyboard.use_mapping is enabled.",
         validation_file},
        {"hotkey.media", "Ctrl+F11", "hotkey.media",
         "Host key combination used to bring up disk failure and removable media controls.\n" HOTKEY_HELP,
         validation_hotkey},
        {"hotkey.ctrl_alt_delete", "Ctrl+Alt+End", "hotkey.ctrl_alt_delete",
         "Host key combination used to send Ctrl+Alt+Delete to the guest.\n" HOTKEY_HELP,
         validation_hotkey}};
}

void validation_gui_mousespeed(EditorField *field)
{
    editor_number(field, EditorField::Type::Number, 1, 0.1, 10.0);
}

static vector<FormEntry_t> gui_mouse()
{
    return {
        {"mouse speed factor", "1.0", "mouse.speed",
         "Multiplier applied to host mouse motion before it is passed to the guest.\n"
         "Use a value below 1.0 to slow the guest pointer down (e.g. 0.5 for half speed),\n"
         "or above 1.0 (up to 10.0) to speed it up.",
         validation_gui_mousespeed},
        {"mouse invert x?", STR_NO, "mouse.invert_x",
         "Reverse the direction of host mouse motion on the horizontal axis.",
         validation_yes_no},
        {"mouse invert y?", STR_NO, "mouse.invert_y",
         "Reverse the direction of host mouse motion on the vertical axis.",
         validation_yes_no},
        {"absolute pointer input? (normal desktop: no)", STR_NO, "mouse.absolute",
         "Choose no for normal desktop operation (recommended default).\n"
         "Choose yes if your input source supplies absolute pointer coordinates.\n"
         "This uses successive host window coordinates while captured.\n"
         "The guest still receives relative PS/2 movement; its pointer is not\n"
         "guaranteed to match an exact host pixel. Speed and inversion still apply.",
         validation_yes_no},
        {"hotkey.mouse_capture", "Ctrl+F10", "hotkey.mouse_capture",
         "Host key combination used to toggle mouse capture.\n" HOTKEY_HELP,
         validation_hotkey},
        {"capture input on click?", STR_YES, "mouse.capture_on_click",
         "Click the console to capture the keyboard and mouse.\n"
         "If disabled, use the capture hotkey or Machine > Capture input.",
         validation_yes_no, nullptr, "win32"},
        {"hotkey.release_input", "Ctrl+Alt", "hotkey.release_input",
         "Press and release these keys together to release captured input.\n"
         "Use two or more different modifiers (Ctrl, Alt, Shift, GUI).\n"
         "Set to \"none\" to disable this shortcut.", nullptr, nullptr, "win32"}};
}

void validation_gui_scaleratio(EditorField *field)
{
    editor_number(field, EditorField::Type::Integer, 1, 0, 10);
}

static void validation_gui_workstation(EditorField *field)
{
    if (const auto enabled = CConfigurator::parse_win32_workstation(field->value.c_str()))
        field->value = *enabled ? "enable" : "disable";
    static const char *const choices[] = {"disable", "enable", nullptr};
    editor_choices(field, choices);
}

static vector<FormEntry_t> gui_video()
{
    static const vector<string> fit_modes = {"aspect", "fill", "actual"};
    static const vector<string> renderers = {"auto", "hardware", "warp", "gdi"};
    return {
        {"video linear", STR_YES, "video.linear",
         "Filtering used when the guest display is scaled to the window size:\n"
         "true = linear (smooth), false = nearest neighbor (sharp pixels).",
         validation_yes_no},
        {"video scale ratio", "0", "video.scale_ratio",
         "Integer scale factor for the emulator window (1 - 10). For example, "
         "2 renders the guest's 640x480 display in a 1280x960 window. The default\n"
         "is 0, which selects the backend's default scale.",
         validation_gui_scaleratio},
        {"video scale change enable?", STR_NO, "video.scale_change_enable",
         "If enabled, the display scale ratio can be adjusted on the fly\n"
         "while the emulator is running, without restarting.\n"
         "The change is not persisted back to the config file.\n"
         "The hotkey bindings take effect only\n"
         "when runtime display scale changes are enabled.",
         validation_yes_no},
        {"hotkey.scale_up", "Ctrl+PageUp", "hotkey.scale_up",
         "Host key combination used to increase runtime window scale by 1 (clamped at 8x).\n" HOTKEY_HELP,
         validation_hotkey},
        {"hotkey.scale_down", "Ctrl+PageDown", "hotkey.scale_down",
         "Host key combination used to decrease runtime window scale by 1 (clamped at 1x).\n" HOTKEY_HELP,
         validation_hotkey},
        {"hotkey.reset_window", "Ctrl+Alt+Home", "hotkey.reset_window",
         "Host key combination used to reset window size.\n" HOTKEY_HELP,
         validation_hotkey},
        {"video fit", "aspect", "video.fit",
         "aspect keeps the guest's proportions and adds black bars when needed.\n"
         "fill stretches the picture to cover the entire window.\n"
         "actual shows guest pixels at 1:1 with scroll bars when needed.", nullptr, &fit_modes, "win32"},
        {"video renderer", "auto", "video.renderer",
         "auto tries Direct3D 11 hardware, then WARP (software), then GDI.\n"
         "hardware or warp tries only that driver before GDI.\n"
         "gdi skips Direct3D. Each display falls back independently.", nullptr, &renderers, "win32"},
        {"manager on startup", "disable", "workstation",
         "enable opens ES40 Alpha Virtualization Platform before emulation starts.\n"
         "disable keeps the traditional Win32 window. --run bypasses this setting.\n"
         "This applies to standard Windows emulator builds.", validation_gui_workstation, nullptr, "win32"},
        {"private colormap?", STR_YES, "private_colormap",
         "Use a private X11 colormap.", validation_yes_no, nullptr, "X11"}};
}

static void edit_gui_section(const char *title, vector<FormEntry_t> entries, FormCheckFuncPtr check = nullptr)
{
    auto *gui = theConfig->find_direct_child("gui");
    entries.erase(remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
        return !host_field(entry, gui->get_myValue());
    }), entries.end());
    vector<char *> preset;
    for (const auto& entry : entries) preset.push_back(gui->get_text_value(entry.name));
    if (auto values = show_form(title, entries.data(), preset.data(), entries.size(), check))
    {
        for (size_t i = 0; i < entries.size(); ++i)
        {
            set_form_value(gui, i, entries[i].name, values[i]);
            free(values[i]);
        }
        free(values);
    }
}

static MenuEntry_t gui_sections[] = {
    {"Keyboard", "Edit the keyboard map and general shortcuts.",
        [](const char *title) { edit_gui_section(title, gui_keyboard(), check_gui); }},
    {"Mouse", "Edit pointer movement and input capture.",
        [](const char *title) { edit_gui_section(title, gui_mouse(), check_gui); }},
    {"Video", "Edit window scaling and display settings.",
        [](const char *title) { edit_gui_section(title, gui_video()); }}
};
#endif

static const struct { const char *backend, *label, *description; } gui_choices[] = {
    {"null", "Headless graphics (null)", "Headless graphics output without a window."},
#ifdef HAVE_SDL
    {"sdl", "SDL", "Simple Directmedia Layer graphics window."},
#endif
#ifdef HAVE_X11
    {"X11", "X11", "Unix X-Windows graphics window."},
#endif
#ifdef _WIN32
    {"win32", "Native Windows", "Native Windows graphics window."},
#endif
};

const char *EditorMachine::window_system(const string& label) const
{
    for (const auto& choice : gui_choices)
        if (label == choice.label) return choice.backend;
    return nullptr;
}

void edit_gui(const char *title)
{
    const auto& choices = gui_choices;
    const size_t num_entries = std::size(choices);
    while (true)
    {
        CConfigurator *current = theConfig->find_direct_child("gui");
        const char *backend = current ? current->get_myValue() : NULL;
        bool available = false;
        vector<string> labels(num_entries);
        vector<MenuEntry_t> entry(num_entries);
        for (size_t i = 0; i < num_entries; ++i)
        {
            const bool selected = backend && !strcasecmp(backend, choices[i].backend);
            available = available || selected;
            labels[i] = choices[i].label;
            if (selected) labels[i] += " [current]";
            // Dispatch below so the current marker refreshes after settings close.
            entry[i] = {labels[i].c_str(), choices[i].description, NULL};
        }
        string menu_title = title;
        if (!current) menu_title += " - Not configured";
        else if (!available) menu_title += string(" - Current: ") + (backend ? backend : "") + " (unavailable)";

        const size_t sel = show_menu(menu_title.c_str(), entry.data(), num_entries, MENU_2ND_LEVEL);
        if (sel >= num_entries) return;
        if (!current && theConfig->editor_child_count() >= CFG_MAX_CHILDREN)
            return show_text("Host", "No room for a new gui block.");
        edit_node(theConfig, current, "gui", choices[sel].backend);
#if defined(HAVE_SDL) || defined(_WIN32) || defined(HAVE_X11)
        if (strcmp(choices[sel].backend, "null"))
            show_menu(choices[sel].label, gui_sections, std::size(gui_sections), MENU_3RD_LEVEL);
#endif
    }
}

/**
 * Clipper system settings configuration
 **/

static void validation_clipper_memory(EditorField *field)
{
    const int bits = clipper_limits.memory_bits(sys0->get_text_value("memory.bits"));
    field->value = bits ? memory_bits2size(bits) : "Invalid memory.bits";
    field->type = EditorField::Type::Choice;
    for (int i = LOW_MEM_BITS; i <= HI_MEM_BITS; ++i)
        field->choices.push_back(memory_bits2size(i));
}

struct SystemChanges
{
    vector<bool> changed;
    vector<const char *> remove;
    vector<pair<const char *, string>> write;
};

struct SystemForm
{
    vector<FormEntry_t> entries;
    bool (*prepare)(const vector<FormEntry_t>&, FormValues_t, SystemChanges&) = nullptr;
};

static bool check_clipper(const char *srm, const char *flash, bool changed)
{
    if (*srm) return true;
    if (!*flash)
    {
        show_text("Error", "Specify an SRM file or a programmed ES40 flash image.");
        return false;
    }

    // Check a new flash-only selection, but allow unrelated edits while the image is offline.
    if (changed)
    {
        try { es40_flash::read_programmed_image(configuration_directory / flash); }
        catch (const std::exception& e)
        {
            show_text("Error", e.what());
            return false;
        }
    }
    return true;
}

static SystemForm clipper_form()
{
    enum { srm, flash, dpr, toy, memory, date };
    vector<FormEntry_t> entry = {
        {"rom.srm file",
#if defined(_WIN32)
         "rom\\cl67srmrom.exe",
#elif defined(__VMS)
         "[.ROM]CL67SRMROM.EXE",
#else
         "rom/cl67srmrom.exe",
#endif
         "rom.srm",
         "SRM firmware file (cl67srmrom.exe).\n"
         "Leave blank to boot from programmed flash.",
         validation_file},
        {"rom.flash file",
#if defined(_WIN32)
         "rom\\flash.rom",
#elif defined(__VMS)
         "[.ROM]FLASH.ROM",
#else
         "rom/flash.rom",
#endif
         "rom.flash",
         "Writable 2 MiB ES40 flash image.\n"
         "A new blank image requires a separate SRM file.",
         validation_output_file},
        {"rom.dpr file",
#if defined(_WIN32)
         "rom\\dpr.rom",
#elif defined(__VMS)
         "[.ROM]DPR.ROM",
#else
         "rom/dpr.rom",
#endif
         "rom.dpr",
         "Location of the DPR EEPROM image.",
         validation_output_file},
        {"rom.toy file",
#if defined(_WIN32)
         "rom\\toy.rom",
#elif defined(__VMS)
         "[.ROM]TOY.ROM",
#else
         "rom/toy.rom",
#endif
         "rom.toy",
         "Location of the CMOS/TOY NVRAM image.\n"
         "Preserves SRM CMOS settings (such as heap_expand)\n"
         "across emulator restarts, like the battery-backed\n"
         "CMOS on real hardware.",
         validation_output_file},
        {"memory size", "", "memory.bits",
         "Amount of RAM memory.\n"
         "Your system should have enough free memory\n"
         "to emulate the amount you choose here.",
         validation_clipper_memory},
        {"fixed date", "", "time",
         "Set a fixed date and time when the VM starts.\n"
         "By default (empty value), the VM's date and time is initialized\n"
         "to the current host date and time at startup.\n"
         "You can set a fixed date and time instead,\n"
         "Format: 'YYYY-MM-DD' or 'YYYY-MM-DD HH:MM:SS'",
         validation_optional_datetime},
        {"arc_year_compat?", STR_NO, "arc_year_compat",
         "Should the reported year be compatible with Windows?\n"
         "This only affects the year reported to the guest.\n"
         "Select 'yes' if you are planning to run Windows OSes.",
         validation_yes_no},
        {"Multihead graphics?", STR_NO, "graphics.multihead",
         "Allow multiple display outputs (experimental).\n"
         "SDL and native Win32 can show multiple displays.\n"
         "X11 and null support only one display.\n"
         "This setting does not select the firmware console.",
         validation_yes_no},
        {"Exit on PAL_halt?", STR_NO, "exit_on_pal_halt",
         "Should the VM power off on the guest's request?",
         validation_yes_no}};
    if (*sys0->get_text_value("rom.flash", "")) entry[srm].preset = "";
    if (!sys0->get_text_value("memory.bits"))
        entry[memory].description = "Using the board default. Only a size change adds memory.bits.";
    auto prepare = [](const vector<FormEntry_t>& fields, FormValues_t values, SystemChanges& edits) {
        if (!check_clipper(values[srm], values[flash], edits.changed[srm] || edits.changed[flash])) return false;
        if (edits.changed[srm] && !*values[srm] && !sys0->get_text_value("rom.flash"))
            edits.changed[flash] = true;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (!edits.changed[i]) continue;
            if ((i == srm || i == date) && !*values[i])
                edits.remove.push_back(fields[i].name);
            else
                edits.write.emplace_back(fields[i].name, i == memory ? i2s(memory_size2bits(values[i])) : values[i]);
        }
        return true;
    };
    return {std::move(entry), prepare};
}

static void validation_cpu_speed(EditorField *field)
{
    // Preceeding and trailing optional blanks added for trimming the field,
    // see form_field_validation(3X) manpage
    // (..)? to allow leaving field empty
    editor_number(field, EditorField::Type::Integer, 2, 10, 1250);
}

static void validation_pelican_pairs(EditorField *field)
{
    // Populate up to four SIMM pairs, largest first (EK-PELCN-OG, p. 2-34).
    const char *choices[] = {
        "16", "16,16", "16,16,16", "16,16,16,16",
        "64", "64,16", "64,16,16", "64,16,16,16",
        "64,64", "64,64,16", "64,64,16,16",
        "64,64,64", "64,64,64,16", "64,64,64,64", nullptr};
    editor_choices(field, choices);
    if (!sys0->get_text_value("memory.pairs"))
    {
        const char *layouts[] = {"16", "16,16", "64", "64,64", "64,64,64,64"};
        static_assert(std::size(layouts) == pelican_limits.max_bits - pelican_limits.min_bits + 1);
        const int bits = pelican_limits.memory_bits(sys0->get_text_value("memory.bits"));
        field->value = bits ? layouts[bits - pelican_limits.min_bits] : "Invalid memory.bits";
    }
    else if (sys0->get_text_value("memory.bits"))
        field->value = "Conflicting memory.pairs and memory.bits";
    else
        field->value = regex_replace(field->value, regex("[[:space:]]+"), "");
}

static void validation_pelican_w2(EditorField *field)
{
    const char *choices[] = {"graphics", "serial", "srom", nullptr};
    editor_choices(field, choices);
}

static SystemForm pelican_form()
{
    enum { direct, srom, flash0, flash1, flash2, flash3, toy, pairs };
    vector<FormEntry_t> entry = {
        {"Direct SRM boot?", STR_NO, "boot.direct_srm",
         "Bypass the M300 SROM for V7.0 I21F/S889 only.\n"
         "Selecting yes removes rom.srom.", validation_yes_no},
        {"CPU SROM", "", "rom.srom", "Raw 8 KiB M300 SROM dump for cold boot.", validation_file},
        {"I/O flash 0", "", "rom.flash0", "Raw 256 KiB PELI_IO image (I21F for direct SRM).", validation_file},
        {"Flash 1", "", "rom.flash1", "Optional 256 KiB flash image. Fit at most three chips.", validation_file},
        {"System flash 2", "", "rom.flash2", "Raw 256 KiB PELI_SYS image (S889 for direct SRM).", validation_file},
        {"Flash 3", "", "rom.flash3", "Optional 256 KiB flash image. Fit at most three chips.", validation_file},
        {"RTC battery", "pelican-toy.rom", "rom.toy",
         "DS1287A clock and NVRAM image. Leave blank to disable persistence.", validation_output_file},
        {"SIMM pairs (MiB)", "", "memory.pairs",
         "Capacity of each fitted pair, largest first. For example, 64,16 gives 80 MiB.", validation_pelican_pairs},
        {"W2 console", "graphics", "jumper.w2",
         "Select graphics, SCC0 channel B (serial), or the SROM mini-console (input not emulated).",
         validation_pelican_w2},
        {"Multihead graphics?", STR_NO, "graphics.multihead",
         "Allow additional displays alongside the onboard CXTurbo. W2 selects the console.", validation_yes_no}};

    if (!sys0->get_text_value("memory.pairs"))
        entry[pairs].description = sys0->get_text_value("memory.bits")
            ? "Layout from memory.bits. Changing the pairs replaces it with memory.pairs."
            : "Using the board default. Only a layout change adds memory.pairs.";

    auto prepare = [](const vector<FormEntry_t>& fields, FormValues_t values, SystemChanges& edits) {
        const bool bypass = !strcmp(values[direct], STR_YES);
        if (!bypass && !*values[srom])
        {
            show_text("Error", "Cold boot requires the M300 CPU SROM.");
            return false;
        }
        if (bypass && *values[srom] && (!edits.changed[direct] || edits.changed[srom]))
        {
            show_text("Error", "Disable direct SRM boot to use the CPU SROM.");
            return false;
        }
        if (bypass && (!*values[flash0] || !*values[flash2]))
        {
            show_text("Error", "Direct SRM boot requires I/O flash 0 and system flash 2.");
            return false;
        }
        if (*values[flash0] && *values[flash1] && *values[flash2] && *values[flash3])
        {
            show_text("Error", "The DEC 3000-300 accepts at most three flash devices.");
            return false;
        }
        // Allow unrelated edits while the machine's firmware files are offline.
        for (int index = srom; index <= flash3; ++index)
        {
            const bool boot_flash = bypass && (index == flash0 || index == flash2);
            if (!*values[index] || (bypass && index == srom)) continue;
            if (!edits.changed[index] && !(boot_flash && edits.changed[direct])) continue;
            ifstream image(configuration_directory / values[index], ios::binary | ios::ate);
            const size_t size = index == srom ? 8192 : es40_flash::Dec3000Firmware::chip_size;
            vector<u8> bytes(size);
            if (!image || image.tellg() != streamoff(size) ||
                !image.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size))
            {
                string error = string(fields[index].label) + " requires a readable raw " +
                    (index == srom ? "8 KiB" : "256 KiB") + " image.";
                show_text("Error", error.c_str());
                return false;
            }
            if (boot_flash)
            {
                try { es40_flash::pelican.body_length(index - flash0, bytes); }
                catch (const runtime_error& error)
                {
                    show_text("Error", error.what());
                    return false;
                }
            }
        }

        if (edits.changed[pairs]) edits.remove.push_back("memory.bits");
        else if (sys0->get_text_value("memory.pairs") && sys0->get_text_value("memory.bits"))
        {
            show_text("Error", "Choose a SIMM layout to resolve the conflicting memory settings.");
            return false;
        }
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (i == srom && bypass)
                edits.remove.push_back(fields[i].name);
            else if (!edits.changed[i]) continue;
            else if (i >= flash0 && i <= flash3 && !*values[i])
                edits.remove.push_back(fields[i].name);
            else
                edits.write.emplace_back(fields[i].name, values[i]);
        }
        return true;
    };

    return {std::move(entry), prepare};
}

static void edit_pelican_cpu(const char *title)
{
    const auto cpus = sys0->find_children_myValue(registered_class(pelican_limits.cpu).name);
    if (cpus.size() != 1)
    {
        show_text("Error", "Pelican requires exactly one EV4 CPU.");
        return;
    }
    CConfigurator *cpu = cpus.front();
    string speed = to_string(cpu->get_num_value("speed", true, pelican_limits.default_mhz * 1000000) / 1000000);
    FormEntry_t entry[] = {
        {"EV4 speed (MHz)", speed.c_str(), "speed",
         "DEC 3000-300 CPU frequency in MHz. The M300 defaults to 150 MHz.", validation_cpu_speed}};
    FormValues_t values = show_form(title, entry, nullptr, std::size(entry), nullptr);
    if (!values) return;
    speed = to_string(atoi(values[0])) + "M";
    set_form_value(cpu, 0, "speed", speed.c_str());
    free(values[0]);
    free(values);
}

static void edit_pelican_scsi(const char *title)
{
    CConfigurator *controller = sys0->find_direct_child("scsi0");
    if ((controller && strcasecmp(controller->get_myValue(), "tcds")) ||
        sys0->find_children_myValue("tcds").size() != (controller ? 1U : 0U))
    {
        show_text("Error", "Pelican accepts one onboard SCSI controller named scsi0 = tcds.");
        return;
    }

    while (true)
    {
        const auto slots = disk_menu_slots(controller, c_tcds);
        if (slots.empty()) break;
        vector<ConfigDriveSlot> attached;
        for (const auto& slot : slots)
            if (slot.child >= 0) attached.push_back(slot);

        const size_t sel = show_disk_menu(title, controller, slots, false,
            attached.empty() ? "Done" : "Remove a drive...",
            attached.empty() ? "Finish configuring drives." : "Detach a SCSI drive. Image and overlay files are kept.",
            MENU_2ND_LEVEL);
        if (sel > slots.size()) break;
        if (sel == slots.size())
        {
            if (attached.empty()) break;
            const size_t drive = show_disk_menu("Remove a SCSI drive", controller, attached, false,
                "Cancel", "Keep all drives.", MENU_3RD_LEVEL);
            if (drive < attached.size())
                remove_drives(controller, {attached[drive]}, attached[drive].label.c_str());
        }
        else edit_onboard_drive(title, controller, "scsi0", c_tcds, slots, sel);
        controller = sys0->find_direct_child("scsi0");
    }
}

/**
 * EV68 CPU configuration
 **/

void validation_ev68cb_max_ticks(EditorField *field)
{
    editor_number(field, EditorField::Type::Integer, 1, 1, INT_MAX);
}

// Form for EV68CB
void edit_ev68cb(const char *title)
{
    CConfigurator *original_cpus[MAX_CPUS];
    for (int i = 0; i < MAX_CPUS; ++i)
    {
        auto *cpu = sys0->find_direct_child(("cpu" + i2s(i)).c_str());
        if (cpu && registered_class(cpu->get_myValue()).id != clipper_limits.cpu)
        {
            show_text("Error", "Clipper CPU slots require EV68CB processors.");
            return;
        }
        original_cpus[i] = cpu;
    }
    const string default_speed = to_string(clipper_limits.default_mhz);
    vector<FormEntry_t> entry;

    for (int i = 0; i < MAX_CPUS; ++i)
    {
        const string cpu = "cpu" + i2s(i);
        const string enabled = cpu + " enabled?";
        if (i == 0)
            entry.push_back({strdup(enabled.c_str()), STR_YES, NULL,
                             "CPU 0 is always enabled.",
                             validation_yes});
        else
            entry.push_back({strdup(enabled.c_str()), STR_NO, NULL,
                             "Enable CPU?\n"
                             "If not enabled, all parameters refering to this CPU will be ignored.",
                             validation_yes_no});

        const string speed = cpu + ".speed";
        entry.push_back({strdup(speed.c_str()), default_speed.c_str(), "speed",
                         "The CPU speed reported to the guest platform (in MHz, ranging from 10 to 1250).\n"
                         "This does not affect the speed of the emulation.",
                         validation_cpu_speed});
#ifndef ES40_JIT
        const string nohle = cpu + ".palcode.vms.nohle?";
        entry.push_back({strdup(nohle.c_str()), STR_NO, "palcode.vms.nohle",
                         "Disable the high-level emulation (HLE) of the OpenVMS PALcode\n"
                         "and run the real SRM PALcode instead.",
                         validation_yes_no});
#endif
        const string max_ticks = cpu + ".timer.max_instr_per_tick";
        entry.push_back({strdup(max_ticks.c_str()), "1250000", "timer.max_instr_per_tick",
                         "Upper bound on guest instructions retired between 1024 Hz interval-timer\n"
                         "ticks. Real Alpha silicon topped out at 1.25 GHz (EV68).\n"
                         "A CPU that reaches this bound before the next wall-clock tick is due is\n"
                         "held (slept) until the tick lands, so the guest never sees more than this\n"
                         "many instructions per tick and its tick-counted clock stays wall-clock accurate.",
                         validation_ev68cb_max_ticks});
    }
    const size_t num_entries = entry.size();
    const size_t entries_per_cpu = num_entries / MAX_CPUS;
    CConfigurator *c;
    FormValues_t preset;
    size_t idx;
    char speed[5+1];

    preset = (FormValues_t)calloc(num_entries, sizeof(char *));

    for (int i = 0; i < MAX_CPUS; ++i)
    {
        const string cpu = "cpu" + i2s(i);
        const string enabled = cpu + " enabled?";
        idx = fentry_index(entry.data(), num_entries, enabled.c_str());
        c = original_cpus[i];
        for (size_t k = i * entries_per_cpu; k < (i + 1) * entries_per_cpu; ++k)
            if (entry[k].name != NULL)
            {
                char *p;
                if (c != nullptr && (p = c->get_text_value(entry[k].name)) != NULL)
                {
                    if (!strcmp(entry[k].name, "speed"))
                    {
                        // Cut off the trailing "M"
                        size_t len = strlen(p) - 1;
                        if (len >= sizeof(speed))
                            len = sizeof(speed) - 1;
                        strncpy(speed, p, len);
                        speed[len] = '\0';
                        preset[k] = strdup(speed);
                    }
                    else
                        preset[k] = p;
                }
                else
                    preset[k] = (char *)entry[k].preset;
            }
            else
            {
                // Just a safeguard...
                if (k != idx)
                    FAILURE_1(Logic, "Field is not '%s'", enabled.c_str());
                if (c != nullptr)
                    preset[k] = (char *)STR_YES;
                else
                    /* Always use entry presets for CPUs not enabled.
                     * We can't decide by looking at sys0's children
                     * whether the missing of their entries is intentional or not yet configured.
                     */
                    preset[k] = (char *)entry[k].preset;
            }
    }

    // Confirm before applying any edits or renumbering the remaining CPUs.
    auto check = [](FormEntry_t[], size_t count, FormValues_t values) {
        string disabled;
        for (int i = 1; i < MAX_CPUS; ++i)
        {
            const size_t enabled = i * (count / MAX_CPUS);
            if (changed_fields[enabled] && !strcmp(values[enabled], STR_NO))
            {
                if (!disabled.empty()) disabled += ", ";
                disabled += "cpu" + i2s(i);
            }
        }
        return disabled.empty() || confirm_removal(disabled);
    };
    FormValues_t values = show_form(title, entry.data(), preset, num_entries, check);

    if (values != NULL)
    {
        for (int i = 0, j = 0; i < MAX_CPUS; ++i)
        {
            const string enabled = "cpu" + i2s(i) + " enabled?";
            idx = fentry_index(entry.data(), num_entries, enabled.c_str());
            if (!strcmp(values[idx], STR_YES))
            {
                const string cpu = "cpu" + i2s(j++);
                c = edit_node(sys0, original_cpus[i], cpu, registered_class(clipper_limits.cpu).name);
                for (size_t k = i * entries_per_cpu; k < (i + 1) * entries_per_cpu; ++k)
                    if (entry[k].name != NULL)
                    {
                        if (!strcmp(entry[k].name, "speed"))
                        {
                            // Add the trailing "M"
                            snprintf(speed, sizeof(speed), "%sM", values[k]);
                            set_form_value(c, k, entry[k].name, speed);
                        }
                        else
                            set_form_value(c, k, entry[k].name, values[k]);
                    }
            }
            else
            {
                c = original_cpus[i];
                if (c != nullptr)
                    sys0->remove_child(c);
            }
        }

        // Clean up
        for (size_t i = 0; i < num_entries; ++i)
            free(values[i]);
        free(values);
    }

    for (size_t i = 0; i < num_entries; ++i)
        free((void *)entry[i].label);
    free(preset);
}

/**
 * ALI 1543 configuration
 **/

void validation_ali_console(EditorField *field)
{
    const char *choices[] = {
        "serial",
        "graphics",
        NULL};
    editor_choices(field, choices);
}

static bool check_pci_slots(initializer_list<pair<const char *, classid>> fixed = {})
{
    const auto info = inspect_editor_board(sys0);
    for (const auto& device : info.system.children)
    {
        if (!device.slot_error) continue;
        const auto name = config_slot_name(device.name);
        const auto& type = registered_class(device.class_name.c_str());
        bool affected = fixed.size() == 0 && name.compare(0, 3, "pci") == 0;
        for (const auto& [address, id] : fixed)
            if (type.id == id || name == address) affected = true;
        if (!affected) continue;
        show_text("PCI slot conflict", (device.name + ": " + device.slot_error).c_str());
        return false;
    }
    return true;
}

// Form for ALI 1543
void edit_ali(const char *title)
{
    FormEntry_t entry[] = {
        {"Console Output", "serial", "vga_console",
         "Where would you like console output to go?\n"
         "This is the SRM 'console' variable.\n"
         "WARNING: for the 'graphics' option to work,\n"
         "you need to configure a VGA card and a GUI.",
         validation_ali_console},
        {"LPT Output", "", "lpt.outfile",
         "Where would you like printer output to go?\n"
         "Output from the printer port will be saved to this file.\n"
         "Leave blank if not wanted.",
         validation_output_file},
        {"M7101 PMU enabled?", STR_YES, NULL,
         "Enable the M7101 power-management / ACPI device at PCI 0:17?",
         validation_yes_no},
        {"USB controller enabled?", STR_YES, NULL,
         "Enable the USB OHCI controller at PCI 0:19?",
         validation_yes_no}};
    const size_t num_entries = std::size(entry);
    CConfigurator *c;
    FormValues_t preset;
    size_t idx;

    if (!check_pci_slots({{PCI_SLOT_ALI, c_ali}, {PCI_SLOT_PMU, c_ali_pmu}, {PCI_SLOT_USB, c_ali_usb}})) return;
    c = get_pcislot(PCI_SLOT_ALI);
    preset = (FormValues_t)calloc(num_entries, sizeof(char *));

    char *p;
    idx = fentry_index(entry, num_entries, "Console Output"); // name == "vga_console"
    if (c != nullptr && (p = c->get_text_value(entry[idx].name)) != NULL)
        preset[idx] = (char *)(c->get_bool_value(entry[idx].name) ? "graphics" : "serial");
    else
        preset[idx] = (char *)entry[idx].preset;

    idx = fentry_index(entry, num_entries, "LPT Output");
    if (c != nullptr && (p = c->get_text_value(entry[idx].name)) != NULL)
        preset[idx] = p;
    else
        preset[idx] = (char *)entry[idx].preset;

    // Existing machines can deliberately omit either companion.
    idx = fentry_index(entry, num_entries, "M7101 PMU enabled?");
    preset[idx] = (char *)(c ? (get_pcislot(PCI_SLOT_PMU) ? STR_YES : STR_NO) : entry[idx].preset);
    idx = fentry_index(entry, num_entries, "USB controller enabled?");
    preset[idx] = (char *)(c ? (get_pcislot(PCI_SLOT_USB) ? STR_YES : STR_NO) : entry[idx].preset);

    auto check = [](FormEntry_t fields[], size_t count, FormValues_t values) {
        const bool pmu = !strcmp(values[fentry_index(fields, count, "M7101 PMU enabled?")], STR_YES);
        const bool usb = !strcmp(values[fentry_index(fields, count, "USB controller enabled?")], STR_YES);
        const bool old_pmu = get_pcislot(PCI_SLOT_PMU) != nullptr;
        const bool old_usb = get_pcislot(PCI_SLOT_USB) != nullptr;
        const int other = sys0->editor_child_count() - old_pmu - old_usb;
        if (other + !get_pcislot(PCI_SLOT_ALI) + pmu + usb > CFG_MAX_CHILDREN)
        {
            show_text("ALi", "No room for the selected controllers.");
            return false;
        }
        if (!pmu && old_pmu && !usb && old_usb) return confirm_removal("M7101 PMU and USB controller");
        if (!pmu && old_pmu) return confirm_removal("M7101 PMU");
        if (!usb && old_usb) return confirm_removal("USB controller");
        return true;
    };
    FormValues_t values = show_form(title, entry, preset, num_entries, check);

    if (values != NULL)
    {
        const bool pmu = !strcmp(values[fentry_index(entry, num_entries, "M7101 PMU enabled?")], STR_YES);
        const bool usb = !strcmp(values[fentry_index(entry, num_entries, "USB controller enabled?")], STR_YES);
        auto added = c ? nullptr : new_device(sys0, PCI_SLOT_ALI, "ali");
        if (added) c = added.get();

        idx = fentry_index(entry, num_entries, "Console Output");
        set_form_value(c, idx, entry[idx].name, !strcmp(values[idx], "graphics") ? STR_YES : STR_NO);

        idx = fentry_index(entry, num_entries, "LPT Output");
        if (strcmp(values[idx], "")) set_form_value(c, idx, entry[idx].name, values[idx]);
        else if (changed_fields[idx]) c->remove_value((char *)entry[idx].name);

        if (!pmu) sys0->remove_child(get_pcislot(PCI_SLOT_PMU));
        if (!usb) sys0->remove_child(get_pcislot(PCI_SLOT_USB));
        if (added) sys0->attach_child(std::move(added));
        if (pmu && !get_pcislot(PCI_SLOT_PMU))
            new CConfigurator(sys0, (char *)PCI_SLOT_PMU, (char *)"ali_pmu");
        if (usb && !get_pcislot(PCI_SLOT_USB))
            new CConfigurator(sys0, (char *)PCI_SLOT_USB, (char *)"ali_usb");

        // Clean up
        for (size_t i = 0; i < num_entries; ++i)
            free(values[i]);
        free(values);
    }
    free(preset);
}

/**
 * PCI bus configuration
 **/

void set_pcicard_values_default(CConfigurator *c, FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    size_t idx = fentry_index(entry, num_entries, "PCI slot");
    string name = string("pci") + values[idx];
    if (strcasecmp(c->get_myName(), name.c_str())) c->set_myName((char*)name.c_str());

    for (size_t i = 0; i < num_entries; ++i)
        if (i != idx && entry[i].name && (values[i][0] || changed_fields[i]))
            set_form_value(c, i, entry[i].name, values[i]);
}

static void check_display_rom(CConfigurator *node);

void edit_pcicard(
    const char *title,
    CConfigurator *c,
    const char *type,
    FormEntry_t entry[],
    size_t num_entries,
    FormCheckFuncPtr check_values = NULL,
    void (*set_values)(CConfigurator*, FormEntry_t[], size_t, FormValues_t) = set_pcicard_values_default,
    void (*add_children)(CConfigurator*) = NULL
)
{
    const bool is_new_card = (c == nullptr);
    size_t idx = fentry_index(entry, num_entries, "PCI slot");
    string slot;
    if (is_new_card)
    {
        slot = find_first_free_pcislot();
        if (slot.empty())
        {
            show_text(title, "No free PCI slots");
            return;
        }
    }
    else
        slot = c->get_myName() + strlen("pci");

    FormValues_t preset = (FormValues_t)calloc(num_entries, sizeof(char *));
    for (size_t i = 0; i < num_entries; ++i)
    {
        if (i == idx)
            preset[i] = (char *)slot.c_str();
        else
        {
            char *p = !is_new_card && entry[i].name ? c->get_text_value(entry[i].name) : NULL;
            preset[i] = p ? p : (char *)entry[i].preset;
        }
    }

    FormValues_t values = show_form(title, entry, preset, num_entries, check_values);
    free(preset);
    if (!values) return;

    auto added = c ? nullptr : new_device(sys0, string("pci") + values[idx], type);
    if (added) c = added.get();
    set_values(c, entry, num_entries, values);
    for (size_t i = 0; i < num_entries; ++i) free(values[i]);
    free(values);

    if (added)
    {
        if (editor_ui->machine && registered_class(type).is_display()) check_display_rom(c);
        sys0->attach_child(std::move(added));
        if (add_children && !editor_ui->machine) add_children(c);
    }
}

void show_pcislots(const char *title)
{
    string lines;
    for (const auto& [bus, slot] : expansion_slots("pci"))
    {
        if (!lines.empty()) lines += "\n";
        lines += "pci" + pcislot_str(bus, slot) + ": " + device_in_pcislot(bus, slot);
    }

    show_text(title, lines.c_str());
}

bool check_pci_vga_generic(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

void edit_pci_vga_generic(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the generic VGA card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", "vgabios.bin", "rom",
         "Path to the standard VGABIOS image, such as\n"
         "VGABIOS-lgpl-latest.bin. The debug image also logs BIOS calls.",
         validation_file}
    };

    edit_pcicard(title, c, "vga", entry, std::size(entry), check_pci_vga_generic);
}

bool check_pci_vga_s3(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

// Form for S3 VGA PCI card
void edit_pci_vga_s3(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the S3 Trio64 card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", c ? "vgabios.bin" :
#if defined(_WIN32)
         "rom\\VGABIOSFILE.bin",
#elif defined(__VMS)
         "[.ROM]VGABIOSFILE.bin",
#else
         "rom/VGABIOSFILE.bin",
#endif
         "rom",
         "Where can the VGA BIOS ROM image be found?\n"
         "Real S3 Trio64 VGA BIOS images work, GNU vgabios project also works,\n"
         "but may not enable or support all S3 features.\n"
         "This file is required.",
         validation_file}
    };

    edit_pcicard(title, c, "s3", entry, std::size(entry), check_pci_vga_s3);
}

bool check_pci_vga_gloria(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    // The PCI slot field already allows only this card's slot or a free slot.
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

void validation_gloria_rom_layout(EditorField *field)
{
    const char *choices[] = {"exact", "mirror32", "pad_ff", NULL};
    editor_choices(field, choices);
}

// Preserve advanced board settings when editing the basic display/ROM options.
void edit_pci_vga_gloria(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Gloria Synergy card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", c ? "" : "rom/SYN80700.PAN", "rom",
         "Path to the PCI GLoria option ROM.\n"
         "AGP GLoria images are not supported by this PCI card model.",
         validation_file},
        {"ROM layout", "exact", "rom_layout",
         "exact requires a complete 64 KiB ROM dump.\n"
         "mirror32 repeats a 32 KiB image in the upper half.\n"
         "pad_ff maps a 32 KiB image with the upper half filled with 0xFF.",
         validation_gloria_rom_layout},
        {"subsystem IDs from ROM?", STR_NO, "subsystem_from_rom",
         "Use the subsystem IDs at the end of the decoded ROM aperture.\n"
         "Do not combine this with explicit subsystem IDs or a pad_ff image.",
         validation_yes_no},
        {"allow DMA?", STR_YES, "allow_dma",
         "Allow the graphics card to read commands and data from guest memory\n"
         "and transfer output data back to guest memory.\n"
         "Transfers run when the guest enables PCI bus mastering.",
         validation_yes_no}
    };

    edit_pcicard(title, c, "gloria", entry, std::size(entry), c ? nullptr : check_pci_vga_gloria);
}

bool check_pci_vga_radeon(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

void validation_radeon_rom_layout(EditorField *field)
{
    const char *choices[] = {"exact", "pad_ff", NULL};
    editor_choices(field, choices);
}

// Preserve advanced board settings when editing the basic display/ROM options.
void edit_pci_vga_radeon(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Radeon 7500 card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", c ? "" : "rom/r7500pci.rom", "rom",
         "Path to the PCI Radeon 7500 (1002:5157) option ROM.\n"
         "AGP images are not supported by this PCI card model.",
         validation_file},
        {"ROM layout", c ? "exact" : "pad_ff", "rom_layout",
         "exact requires a power-of-two ROM dump.\n"
         "pad_ff pads a smaller image, such as a 48 KiB PCI ROM, with 0xFF.",
         validation_radeon_rom_layout}
    };

    edit_pcicard(title, c, "radeon", entry, std::size(entry), c ? nullptr : check_pci_vga_radeon);
}

bool check_pci_vga_powerstorm(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

void validation_powerstorm_rom_layout(EditorField *field)
{
    const char *choices[] = {"exact", "pad_ff", NULL};
    editor_choices(field, choices);
}

void validation_powerstorm_model(EditorField *field)
{
    const char *choices[] = {"300", "350", NULL};
    editor_choices(field, choices);
}

// Preserve advanced board settings when editing the basic display/ROM options.
void edit_pci_vga_powerstorm(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the PowerStorm card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", c ? "" : "rom/BIOS.BIN", "rom",
         "Path to the PowerStorm 300/350 (10BA:0304) option ROM.\n"
         "Standard VGA and native 24-bit 2D are supported.",
         validation_file},
        {"ROM layout", "exact", "rom_layout",
         "exact requires a power-of-two ROM dump, such as the 64 KiB BIOS.\n"
         "pad_ff pads a smaller image with 0xFF.",
         validation_powerstorm_rom_layout},
        {"model", "300", "model",
         "300: subsystem 0E11:4D31, 15 MiB framebuffer, 16 MiB texture.\n"
         "350: subsystem 1011:4D35, 30 MiB framebuffer, 32 MiB texture.\n"
         "Memory population and board straps follow the selected model.",
         validation_powerstorm_model}
    };

    edit_pcicard(title, c, "powerstorm", entry, std::size(entry), c ? nullptr : check_pci_vga_powerstorm);
}

bool check_pci_vga_cirrus(FormEntry_t entry[], size_t num_entries, FormValues_t values)
{
    return strcmp(values[fentry_index(entry, num_entries, "rom file")], "");
}

void validation_cirrus_model(EditorField *field)
{
    const char *choices[] = {"GD5401", "GD5428", "GD5430", "GD5446", "AVGA1", NULL};
    editor_choices(field, choices);
}

void edit_pci_vga_cirrus(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Cirrus card be on?\n"
         "Use bus 0 for a firmware graphics console.",
         validation_pcislot},
        {"rom file", "vgabios.bin", "rom",
         "Path to the VGA BIOS image for the selected Cirrus model.",
         validation_file},
        {"model", "GD5430", "model",
         "Select GD5401, GD5428, GD5430, GD5446, or AVGA1.\n"
         "AVGA1 uses the GD5401 implementation.",
         validation_cirrus_model}
    };

    edit_pcicard(title, c, "cirrus", entry, std::size(entry), check_pci_vga_cirrus);
}

static vector<string> network_types(string& error)
{
    vector<string> choices;
#if defined(HAVE_PCAP) && defined(_WIN32)
    if (load_npcap(error)) choices.push_back("pcap");
#elif defined(HAVE_PCAP)
    choices.push_back("pcap");
#endif
#ifdef HAVE_TAP_NET
    choices.push_back("tap");
#endif
#ifdef HAVE_VMNET
    choices.push_back("vmnet");
#endif
#ifdef HAVE_SLIRP
    choices.push_back("slirp");
#endif
    choices.push_back("disconnect");
    return choices;
}

#ifdef HAVE_PCAP
static void network_adapters(EditorField *field)
{
    field->type = EditorField::Type::EditableChoice;
    field->choices.emplace_back("list");
    pcap_if_t *alldevs = nullptr;
    char errbuf[PCAP_ERRBUF_SIZE];

    if (pcap_findalldevs(&alldevs, errbuf) == -1)
        return show_text("Cannot list network adapters", errbuf);

    // Npcap descriptions can repeat. Store the interface ID.
    for (auto *d = alldevs; d; d = d->next)
        field->choices.emplace_back(d->name);
    if (alldevs) pcap_freealldevs(alldevs);
}
#endif

static bool valid_network_mac(const char *mac)
{
    DecStationRom rom;
    if (build_dec_station_rom(rom, {}, mac)) return true;
    show_text("Invalid MAC address", "Enter six hexadecimal pairs separated by dashes, colons or dots.");
    return false;
}

static bool check_network_mac(FormEntry_t entry[], size_t count, FormValues_t values)
{
    const auto index = fentry_index(entry, count, "mac");
    return !changed_fields[index] || valid_network_mac(values[index]);
}

void validation_pci_dec21143_queue(EditorField *field)
{
    editor_number(field, EditorField::Type::Integer, 1, 1, INT_MAX);
}

/** Share the backend fields with Jensen EISA and onboard LANCE Ethernet. **/
static void edit_network(const char *title, CConfigurator *c)
{
    string error;
    auto types = network_types(error);
    const char *backend = error.empty() ? CNetworkBackend::default_type : "disconnect";
    if (c) backend = c->get_text_value("type", CNetworkBackend::default_type);
    const bool unavailable = none_of(types.begin(), types.end(), [backend](const string& type) {
        return !strcasecmp(backend, type.c_str());
    });
    string help;
    if (unavailable)
    {
        types.emplace_back(backend);
        help = "The configured backend is unavailable here. Keep it or choose another.\n";
    }
    if (!error.empty()) help += error + "\n";
    help +=
         "How should this NIC connect to the host network?"
         "\n'disconnect' keeps the NIC installed without a host connection."
#ifdef HAVE_PCAP
         "\n"
         "'pcap' captures/injects packets on an existing host adapter\n"
         "(works everywhere, but usually requires a bridge/promiscuous\n"
         "setup on the host to reach a wired LAN)."
#endif
#ifdef HAVE_TAP_NET
         "\n"
         "'tap' uses a TAP virtual network device (Linux/FreeBSD/NetBSD only),\n"
         "which plays more nicely with host firewalling and bridging."
#endif
#ifdef HAVE_VMNET
         "\n"
         "'vmnet' (MacOS only) uses the MacOS vmnet framework which uses\n"
         "a host's network interface as a bridge to effectively place\n"
         "the Alpha system on the same subnet as the host."
#endif
#ifdef HAVE_SLIRP
         "\n"
         "'slirp' gives the guest a private user-space network with NAT,\n"
         "DHCP and DNS. Needs no host privileges and no pre-created\n"
         "interface, but the guest is not reachable from the host LAN."
#endif
         ;

    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the NIC be on?\n"
         "The card's current slot and free PCI slots are listed.",
         validation_pcislot},
        {unavailable ? "type (unavailable)" : "type", backend, "type",
         help.c_str(), nullptr, &types},
        {"adapter", !strcasecmp(backend, "pcap") ? "list" : "", "adapter",
         "Enter a host interface ID. For pcap, use 'list' to choose at startup."
#ifdef HAVE_TAP_NET
         "\nFor TAP, enter an interface name on Linux or a device path on BSD."
#endif
         ,
#ifdef HAVE_PCAP
         error.empty() ? network_adapters : nullptr},
#else
         nullptr},
#endif
        {"mac", "", "mac",
         "A blank default uses the card address. To override it, enter a unique MAC such as 08-00-2B-E5-40-00.",
         nullptr},
        {"queue", "1024", "queue",
         "The number of frames the receive queue can hold between the host\n"
         "capture interface and the emulated NIC. Frames that arrive while the\n"
         "queue is full are dropped (and reported on the console).",
         validation_pci_dec21143_queue},
        {"crc?", STR_NO, "crc",
         "Calculate a real ethernet CRC (FCS) for frames delivered to the\n"
         "guest. When false, a zeroed placeholder CRC is appended instead,\n"
         "which saves host CPU; guests normally never check it",
         validation_yes_no},
        {"trace packets?", STR_NO, "trace_packets",
         "Dump every transmitted and received packet to the console,\n"
         "for network debugging. Very noisy.",
         validation_yes_no}
#ifdef HAVE_SLIRP
        ,
        {"network", "10.0.2.0/24", "network",
         "For type 'slirp': the private IPv4 subnet the guest lives on\n"
         "(address/prefix, e.g. 10.0.2.0/24).",
         NULL},
        {"gateway", "10.0.2.2", "gateway",
         "For type 'slirp': the address the guest uses as its gateway.\n"
         "Must be inside the network above.",
         NULL},
        {"dhcp start", "10.0.2.15", "dhcp_start",
         "For type 'slirp': first address handed out by the built-in\n"
         "DHCP server.",
         NULL},
        {"dhcp end", "10.0.2.30", "dhcp_end",
         "For type 'slirp': last address handed out by the built-in\n"
         "DHCP server.",
         NULL},
        {"dns", "", "dns",
         "For type 'slirp': comma-separated DNS servers handed to the\n"
         "guest. Leave empty to use the host's own resolvers.",
         NULL},
        {"dhcp lease", "3600", "dhcp_lease",
         "For type 'slirp': DHCP lease length, in seconds.",
         NULL}
#endif
        /*
        ,
        {"autonegotiate_delay?", STR_NO, "autonegotiate_delay",
        "Hidden option: defer SIA autonegotiation completion ~50ms.",
        validation_yes_no}
        */
#if 0 && defined(HAVE_VMNET)
        ,
        {"drop_privileges?", STR_YES, "drop_privileges",
         "For vmnet interfaces, controls whether privileges are dropped after the\n"
         "interface is initialized. (ES40 starts with privileges enabled but\n"
         "doesn't need privileges once the network interfaces are initialized.)\n"
         "If you configure multiple network interfaces with vmnet, set this\n"
         "variable to false on all but the interface in the highest PCI slot.",
         validation_yes_no}
#endif
    };

    const auto& nic = registered_class(c ? c->get_myValue() : "dec21143");
    if (nic.id == c_dec21143)
        return edit_pcicard(title, c, "dec21143", entry, std::size(entry), check_network_mac);

    // Keep the onboard and EISA cards in place and omit PCI-only settings.
    vector<FormEntry_t> fields;
    for (auto& field : entry)
    {
        if (!field.name) continue;
        for (auto key = nic.known_values; *key; ++key)
            if (!strcmp(field.name, *key))
            {
                field.preset = c->get_text_value(field.name, field.preset);
                fields.push_back(field);
                break;
            }
    }
    // Clearing a single override restores the default MAC. Keep repeated keys intact.
    int matches = 0;
    for (int i = 0; i < c->editor_value_count(); ++i)
        if (!strcasecmp(c->editor_value_name(i), "mac")) ++matches;
    auto check = check_network_mac;
    if (matches <= 1)
        check = [](FormEntry_t entry[], size_t count, FormValues_t values) {
            return !*values[fentry_index(entry, count, "mac")] || check_network_mac(entry, count, values);
        };
    if (auto values = show_form(title, fields.data(), nullptr, fields.size(), check))
    {
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (!strcmp(fields[i].name, "mac") && changed_fields[i] && !*values[i])
                c->remove_value((char *)"mac");
            else
                set_form_value(c, i, fields[i].name, values[i]);
            free(values[i]);
        }
        free(values);
    }
}

// Menu for Symbios 53C810 SCSI PCI card
void edit_pci_sym53c810(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Symbios 53C810 narrow SCSI controller be on?\n"
         "The card's current slot and free PCI slots are listed.",
         validation_pcislot}
    };

    edit_pcicard(title, c, "sym53c810", entry, std::size(entry), NULL, set_pcicard_values_default, add_scsi_disks);
}

// Form for LSI 53c1020 SCSI PCI card settings
void edit_pci_lsi53c1020(const char *title, CConfigurator *c)
{
    enum { slot, persist, flash, images, rom, firmware };
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the LSI 53C1020 Fusion-MPT Ultra320 SCSI controller be on?\n"
         "The card's current slot and free PCI slots are listed.",
         validation_pcislot},
        {"persistent flash?", STR_NO, NULL,
         "Do you want the LSI card flash to persist between emulator runs?\n"
         "The optional backing file is a raw 512 KiB image of the card's flash.\n"
         "If it does not exist, ES40 creates it when possible. Without a flash backing\n"
         "file, BIOS and IOC firmware changes remain volatile.",
         validation_yes_no},
        {"flash file",
#if defined(_WIN32)
         "rom\\lsi53c1020.flash",
#elif defined(__VMS)
         "[.ROM]LSI53C1020.FLASH",
#else
         "rom/lsi53c1020.flash",
#endif
         "flash",
         "Where should the LSI card flash image be stored?\n"
         "Use a different 512 KiB backing file for each emulated controller.\n"
         "An existing image always takes precedence over seed files.",
         validation_output_file},
        {"initial BIOS or IOC firmware?", STR_NO, NULL,
         "Use a BIOS ROM, IOC firmware, or both when no flash image has been loaded.\n"
         "Leave either filename blank to use only the other image.",
         validation_yes_no},
        {"rom file",
#if defined(_WIN32)
         "rom\\mptps.rom",
#elif defined(__VMS)
         "[.ROM]MPTPS.ROM",
#else
         "rom/mptps.rom",
#endif
         "rom",
         "Where can the LSI PCI BIOS image be found?\n"
         "Use the unmodified mptps.rom file from a compatible LSI firmware package.\n"
         "It is used only when initializing card flash. AlphaBIOS can execute this\n"
         "x86 ROM and expose attached disks through SCSIBIOS; SRM does not use it.",
         validation_file},
        {"firmware file",
#if defined(_WIN32)
         "rom\\it_1030.fw",
#elif defined(__VMS)
         "[.ROM]IT_1030.FW",
#else
         "rom/it_1030.fw",
#endif
         "firmware",
         "Where can the LSI IOC firmware image be found?\n"
         "Use the supplied it_1030.fw compatibility image for the plain 53C1020;\n"
         "the T image is for 53C1020A/1030T controllers. The image is used only\n"
         "when initializing flash, and does not change the emulated card's 53C1020 identity.",
         validation_file}
    };

    if (c && *c->get_text_value("flash", ""))
        entry[persist].preset = STR_YES;
    if (c && (*c->get_text_value("rom", "") || *c->get_text_value("firmware", "")))
    {
        entry[images].preset = STR_YES;
        // Use only the configured images when either path is present.
        entry[rom].preset = entry[firmware].preset = "";
    }

    auto check = [](FormEntry_t[], size_t, FormValues_t values) {
        const bool persistent = !strcmp(values[persist], STR_YES);
        const bool initial = !strcmp(values[images], STR_YES);
        if (persistent && !*values[flash])
        {
            show_text("Error", "No flash filename has been specified.");
            return false;
        }
        if (!persistent && changed_fields[flash] && *values[flash])
        {
            show_text("Error", "Turn on persistent flash to use this flash file.");
            return false;
        }
        if (initial && !*values[rom] && !*values[firmware])
        {
            show_text("Error", "Specify a BIOS ROM, IOC firmware, or both.");
            return false;
        }
        if (!initial && ((changed_fields[rom] && *values[rom]) || (changed_fields[firmware] && *values[firmware])))
        {
            show_text("Error", "Turn on initial images to use the BIOS ROM or IOC firmware.");
            return false;
        }
        return true;
    };

    auto apply = [](CConfigurator *card, FormEntry_t fields[], size_t, FormValues_t values) {
        const string name = string("pci") + values[slot];
        if (strcasecmp(card->get_myName(), name.c_str())) card->set_myName((char *)name.c_str());

        const struct { size_t file, enabled; } paths[] = {
            {flash, persist}, {rom, images}, {firmware, images}
        };
        // Free space before adding paths to a full controller block.
        for (const auto& [file, enabled] : paths)
            if ((changed_fields[enabled] && !strcmp(values[enabled], STR_NO)) ||
                (changed_fields[file] && !*values[file]))
                card->remove_value((char *)fields[file].name);
        for (const auto& [file, enabled] : paths)
            if (!strcmp(values[enabled], STR_YES) && *values[file])
                set_form_value(card, file, fields[file].name, values[file], changed_fields[enabled]);
    };

    edit_pcicard(title, c, "lsi53c1020", entry, std::size(entry), check, apply, add_scsi_disks);
}

static const FormEntry_t audio_latency = {
    "Audio latency (ms)", "40", "latency_ms",
    "How much playback audio should be queued on the host?\n"
    "Use 10 to 500 milliseconds. The default is 40.",
    [](EditorField *field) { editor_number(field, EditorField::Type::Integer, 1, 10, 500); }
};

// Form for Ensoniq ES1370 PCI card
void edit_pci_es1370(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Ensoniq AudioPCI ES1370 sound card be on?\n"
         "The card's current slot and free PCI slots are listed.",
         validation_pcislot},
        audio_latency
    };

    edit_pcicard(title, c, "es1370", entry, std::size(entry));
}

// Form for Ensoniq ES1371 PCI card
void edit_pci_es1371(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"PCI slot", NULL, NULL,
         "Which PCI slot should the Ensoniq AudioPCI ES1371 sound card be on?\n"
         "The card's current slot and free PCI slots are listed.",
         validation_pcislot},
        audio_latency
    };

    edit_pcicard(title, c, "es1371", entry, std::size(entry));
}

struct PciCardEditor
{
    classid id;
    const char *description;
    void (*settings)(const char *, CConfigurator *);
    void (*drives)(CConfigurator *) = nullptr;
};

static const PciCardEditor pci_card_editors[] = {
    {c_s3, "S3 Trio64 graphics card.", edit_pci_vga_s3},
    {c_vga, "Standard VGA with firmware from the VGABIOS project.", edit_pci_vga_generic},
    {c_gloria, "ELSA GLoria Synergy (Permedia 2) graphics card.", edit_pci_vga_gloria},
    {c_radeon, "ATI Radeon 7500 (RV200) graphics card.", edit_pci_vga_radeon},
    {c_powerstorm, "Digital PowerStorm 300/350 (REALimage 2100) graphics card.", edit_pci_vga_powerstorm},
    {c_cirrus, "Cirrus Logic / Acumos graphics card.", edit_pci_vga_cirrus},
    {c_dec21143, "DEC 21143 network interface card.", edit_network},
    {c_sym53c810, "Symbios 53C810 narrow SCSI controller (most tested/proven for OS boot/install).",
     edit_pci_sym53c810, add_scsi_disks},
    {c_lsi53c1020, "LSI 53C1020 Fusion-MPT Ultra320 SCSI controller (NOT SRM BOOT CAPABLE!).",
     edit_pci_lsi53c1020, add_scsi_disks},
    {c_es1370, "Ensoniq AudioPCI ES1370 sound card (works only with Windows NT 4.0 guest).", edit_pci_es1370},
    {c_es1371, "Ensoniq AudioPCI ES1371 sound card with an AC'97 codec (requires an ES1371 guest driver).", edit_pci_es1371}
};

static const PciCardEditor *pci_card_editor(CConfigurator *card)
{
    const auto id = registered_class(card->get_myValue()).id;
    for (const auto& editor : pci_card_editors)
        if (editor.id == id) return &editor;
    return nullptr;
}

static string pci_card_menu_label(CConfigurator *card)
{
    const PciCardEditor *editor = pci_card_editor(card);
    string model = config_device_model(card->get_myValue(), card->get_text_value("model"));
    const string suffix = editor ? "" : " (no editor)";
    return short_menu_text(string(card->get_myName()) + ": " + model, 68 - suffix.size()) + suffix;
}

static void edit_existing_pci_card(CConfigurator *card)
{
    const PciCardEditor *editor = pci_card_editor(card);
    if (!editor)
    {
        show_text(pci_card_menu_label(card).c_str(), "This card is not supported by the configuration editor.");
        return;
    }
    if (!editor->drives)
    {
        editor->settings(pci_card_menu_label(card).c_str(), card);
        return;
    }

    MenuEntry_t entry[] = {
        {"Controller settings", "Edit this controller's PCI slot and settings.", NULL},
        {"Configure drives", "Add or edit drives attached to this controller.", NULL}
    };
    while (true)
    {
        const string title = pci_card_menu_label(card);
        const size_t sel = show_menu(title.c_str(), entry, std::size(entry), MENU_3RD_LEVEL);
        if (sel >= std::size(entry)) return;
        if (sel == 0) editor->settings(title.c_str(), card);
        else if (sel == 1) editor->drives(card);
    }
}

static void add_pci_card()
{
    vector<MenuEntry_t> entry;
    for (const auto& editor : pci_card_editors)
        entry.push_back({config_class_label(editor.id).model, editor.description, NULL});
    const size_t sel = show_menu("Add card", entry.data(), entry.size(), MENU_3RD_LEVEL);
    if (sel >= entry.size()) return;
    const auto& editor = pci_card_editors[sel];
    const string title = string("Add ") + entry[sel].text;
    editor.settings(title.c_str(), nullptr);
}

// List each add-in card directly; onboard devices have their own main-menu editors.
void edit_pci(const char *title)
{
    if (!check_pci_slots()) return;
    const auto board = registered_class(sys0->get_myValue()).id;
    while (true)
    {
        vector<CConfigurator *> cards;
        vector<string> labels;
        for (int i = 0; i < sys0->editor_child_count(); ++i)
        {
            CConfigurator *card = sys0->editor_child(i);
            const char *name = card->get_myName();
            if (strncasecmp(name, "pci", 3)) continue;
            unsigned bus, slot;
            if (parse_bus_slot(name + 3, bus, slot))
            {
                const auto *position = config_slot(board, "pci", bus, slot);
                if (position && position->kind == SLOT_FIXED) continue;
            }
            cards.push_back(card);
            labels.push_back(pci_card_menu_label(card));
        }

        vector<MenuEntry_t> entry;
        for (size_t i = 0; i < cards.size(); ++i)
        {
            const PciCardEditor *editor = pci_card_editor(cards[i]);
            const char *help = !editor ? "This card has no settings editor." :
                editor->drives ? "Edit controller settings or configure attached drives." : editor->description;
            entry.push_back({labels[i].c_str(), help, NULL});
        }
        entry.push_back({"Add card", "Add a new PCI card to a free slot.", NULL});
        entry.push_back({"List PCI bus", "Show all add-in slots, including empty slots.", NULL});
        const size_t sel = show_menu(title, entry.data(), entry.size(), MENU_2ND_LEVEL);
        if (sel < cards.size()) edit_existing_pci_card(cards[sel]);
        else if (sel == cards.size()) add_pci_card();
        else if (sel == cards.size() + 1) show_pcislots("List PCI bus");
        else return;
    }
}

struct IsaCardEditor
{
    classid id;
    const char *type, *label, *default_port;
};

static const IsaCardEditor isa_card_editors[] = {
    {c_wss, "wss", "Windows Sound System", "0x530"},
#ifdef _WIN32
    {c_mpu401, "mpu401", "MPU-401", "0x330"},
#endif
};

static set<unsigned> used_isa_slots(unsigned isa_bus)
{
    set<unsigned> used_slots;
    for (int i = 0; i < sys0->editor_child_count(); ++i)
    {
        unsigned bus, slot;
        if (parse_isa_slot(sys0->editor_child(i)->get_myName(), bus, slot) && bus == isa_bus)
            used_slots.insert(slot);
    }
    return used_slots;
}

static void edit_isa_card(CConfigurator *card, const IsaCardEditor& editor)
{
    const bool is_mpu = editor.id == c_mpu401;
    FormEntry_t entry[] = {
        {"ISA slot", nullptr, nullptr, "ISA bus and logical slot, for example 0.1.", nullptr},
        {"I/O port", editor.default_port, "io_port", "Base I/O port in decimal or 0x-prefixed hexadecimal.", nullptr},
        {"MIDI output", "0", "midi_out", "Host MIDI output device number (default 0).",
         [](EditorField *field) { editor_number(field, EditorField::Type::Integer, 1, 0, SHRT_MAX); }}
    };
    const size_t count = is_mpu ? 3 : 2;
    const auto& ranges = config_slot_ranges(registered_class(sys0->get_myValue()).id);
    const auto isa = find_if(ranges.begin(), ranges.end(), [](const ConfigSlotRange& range) {
        return range.bus_type == "isa" && range.kind == SLOT_LOGICAL;
    });
    if (isa == ranges.end()) return;
    const auto used_slots = used_isa_slots(isa->bus);
    unsigned next_slot = 1;
    while (used_slots.count(next_slot)) ++next_slot;
    unsigned bus, slot;
    if (card && !parse_isa_slot(card->get_myName(), bus, slot))
    {
        show_text("Invalid ISA slot", card->get_myName());
        return;
    }
    string location = card ? card->get_myName() + 3 : to_string(isa->bus) + "." + to_string(next_slot);
    const string original_port = card ? card->get_text_value("io_port", editor.default_port) : editor.default_port;
    const string original_midi = is_mpu && card ? card->get_text_value("midi_out", "0") : "0";
    string port = original_port;
    string midi = original_midi;

    for (;;)
    {
        char *preset[] = {(char *)location.c_str(), (char *)port.c_str(), (char *)midi.c_str()};
        FormValues_t values = show_form(editor.label, entry, preset, count, nullptr);
        if (!values) return;
        location = values[0];
        port = values[1];
        if (is_mpu) midi = values[2];
        for (size_t i = 0; i < count; ++i) free(values[i]);
        free(values);

        const string name = "isa" + location;
        if (const char *error = sys0->isa_card_config_error(card, name.c_str(), editor.id, port.c_str()))
        {
            show_text("Error", error);
            continue;
        }
        const bool write_port = !card || port != original_port;
        const bool write_midi = is_mpu && (!card || midi != original_midi);
        auto added = card ? nullptr : new_device(sys0, name, editor.type);
        card = added ? added.get() : edit_node(sys0, card, name, editor.type);
        if (write_port) card->set_value((char *)"io_port", strdup(port.c_str()));
        if (write_midi) card->set_value((char *)"midi_out", strdup(midi.c_str()));
        if (added) sys0->attach_child(std::move(added));
        return;
    }
}

static void edit_isa(const char *title)
{
    struct Choice { CConfigurator *card; const IsaCardEditor *editor; string label; };
    for (;;)
    {
        vector<Choice> choices;
        for (const auto& editor : isa_card_editors)
            for (auto *card : sys0->find_children_myValue(editor.type))
                choices.push_back({card, &editor, string(card->get_myName()) + ": " + editor.label +
                    " at " + card->get_text_value("io_port", editor.default_port)});
        for (const auto& editor : isa_card_editors)
            choices.push_back({nullptr, &editor, string("Add ") + editor.label + " card"});
        vector<MenuEntry_t> menu;
        for (const auto& choice : choices)
            menu.push_back({choice.label.c_str(), choice.card ? "Edit the ISA card." : "Attach the card to an ISA slot.", nullptr});
        const size_t sel = show_menu(title, menu.data(), menu.size(), MENU_2ND_LEVEL);
        if (sel >= choices.size()) return;
        edit_isa_card(choices[sel].card, *choices[sel].editor);
    }
}

/**
 * Serial lines configuration
 **/

void validation_serial_port(EditorField *field)
{
    editor_number(field, EditorField::Type::Integer, 1, 1, USHRT_MAX);
}

SerialForm::SerialForm(CConfigurator& board) : board(board)
{
    // Clipper uses the numeric suffix, so serial00 and serial0 share a UART.
    for (int j = 0; j < board.editor_child_count(); ++j)
    {
        auto *child = board.editor_child(j);
        const char *name = child->get_myName();
        const bool serial = registered_class(child->get_myValue()).id == c_serial;
        if (!serial && strcasecmp(name, "serial0") && strcasecmp(name, "serial1")) continue;
        const int port = strncasecmp(name, "serial", 6) ? 0 : atoi(name + 6);
        if (port < 0 || port >= (int)ports.size()) continue;
        if (!serial || ports[port])
            throw runtime_error("Expected one serial device at serial" + to_string(port) + ".");
        ports[port] = child;
        children[port] = j;
    }

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const string name = "serial" + to_string(i);
        auto *node = ports[i];

        const string port = to_string(21264 + i);
        string program, arguments;
        if (!node)
        {
#ifdef _WIN32
            program = "C:\\Program Files\\Putty\\Putty.exe";
#else
            program = "putty";
#endif
            arguments = "telnet://localhost:" + port;
        }
        else
        {
            const string action = node->get_text_value("action", "");
            const bool quoted = !action.empty() && action.front() == '"';
            const auto end = quoted ? action.find('"', 1) : action.find(' ');
            if (quoted && end == string::npos) throw runtime_error(name + ".action has an unclosed program path.");
            program = quoted ? action.substr(1, end - 1) : action.substr(0, end);
            if (end != string::npos)
            {
                size_t start = quoted ? end + 1 : end;
                if (start < action.size() && action[start] == ' ') ++start;
                arguments = action.substr(start);
            }
        }

        auto add = [&](Field id, const char *key, const string& fallback, const char *help, ValidationFuncPtr rule)
        {
            auto& row = rows[i][id];
            row.key = id == Program ? "action" : key;
            row.label = name + "." + key;
            row.help = help;
            const char *value = node && id != Program && id != Arguments ? node->get_text_value(key) : nullptr;
            row.field = prepare_editor_field({key, fallback.c_str(), key, help, rule}, value);
        };
        add(Disabled, "disabled", STR_NO,
            "Make the guest see no UART at this address at all, so drivers skip\n"
            "the port completely. No Telnet port is opened. Unlike null_attach,\n"
            "the UART appears absent rather than present-but-idle.\n"
            "If enabled, all other parameters refering to this serial port will be ignored.",
            validation_yes_no);
        add(NullAttach, "null_attach", STR_NO,
            "If 'yes' is selected, the UART exists on the bus and presents itself\n"
            "to the guest as a healthy idle 16550 (THRE/TSRE, CTS/DSR), but no telnet listener\n"
            "is opened and any bytes the guest transmits are silently discarded.\n"
            "Useful since two are required by the platform firmwares in case you don't need them.\n"
            "If enabled, all other parameters refering to this serial port will be ignored.",
            validation_yes_no);
        add(Port, "port", port,
            "The telnet port the serial device will listen on (in the range 1..65535).",
            validation_serial_port);
        add(ListenAddress, "listen_address", "",
            "Comma-separated numeric IPv4/IPv6 addresses.\n"
            "Blank: all IPv4 and IPv6 interfaces.\n"
            "Use 0.0.0.0 for IPv4 only, :: for IPv6 only, or 127.0.0.1, ::1 for local access.\n"
            "IPv6 scopes: fe80::1%3. No hostnames or ports.\n"
            "Update client arguments; IPv6 URL hosts need brackets.",
            NULL);
        add(RawMode, "raw_mode", STR_NO,
            "Pass the byte stream through unmodified: no Telnet protocol (IAC)\n"
            "processing and no throttling to emulated line speed. Required when\n"
            "the port carries a binary protocol such as windbg (KD) or kgdb\n"
            "instead of a terminal session.",
            validation_yes_no);
        add(Program, "program", program,
            "The program that should be started automatically to connect to the serial device listener.\n"
            "Enter the path to a program to start this to create an automatic connection with the serial port.\n"
            "No double quotes are allowed in the path.\n"
            "Set to an empty value to establish the connection manually.\n"
            "In that case, the arguments parameter is ignored.",
            validation_program_file);
        add(Arguments, "arguments", arguments,
            "Client arguments. Choose one listen address.\n"
            "For wildcards, use localhost (IPv4) or [::1] (IPv6).\n"
            "Bracket IPv6 URL hosts, e.g. telnet://[::1]:21264.",
            NULL);
        add(Wait, "wait_for_connection", "default",
            "Default waits for a client unless the manager starts a graphics console.\n"
            "Yes waits before startup. No allows a later connection.\n"
            "Output is discarded while disconnected. The client program still runs.",
            [](EditorField *field) {
                const char *choices[] = {"default", STR_NO, STR_YES, nullptr};
                editor_choices(field, choices);
            });
        auto& wait = rows[i][Wait];
        if (node && node->get_text_value(wait.key.c_str()))
        {
            try { wait.field.value = node->get_bool_value(wait.key.c_str()) ? STR_YES : STR_NO; }
            catch (const CConfigurationException&) { throw runtime_error("Invalid value for " + wait.label + "."); }
        }
    }
}

/** Prepare both ports before changing the configuration. **/
string SerialForm::validate(const Values& values, int children, size_t *invalid_port)
{
    changes = {};
    decltype(changes) pending;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (invalid_port) *invalid_port = i;
        const auto& line = rows[i];
        auto draft = values[i];
        const bool activating = draft[Disabled] != STR_YES && draft[NullAttach] != STR_YES &&
            (line[Disabled].field.value == STR_YES || line[NullAttach].field.value == STR_YES);
        array<bool, Count> changed{};
        for (size_t k = 0; k < Count; ++k)
        {
            const auto& initial = line[k].field.value;
            if (!activating && draft[k] == initial) continue;
            auto field = line[k].field;
            field.value = draft[k];
            if (!validate_editor_field(field) || field.value.find_first_of("\r\n\0", 0, 3) != string::npos ||
                (k == Port && field.value.find_first_not_of("0123456789") != string::npos))
                return "Invalid value for " + line[k].label + ".";
            draft[k] = field.value;
            changed[k] = draft[k] != initial;
            if (k == Port && initial.find_first_not_of("0123456789") == string::npos)
                changed[k] = strtod(initial.c_str(), nullptr) != strtod(draft[k].c_str(), nullptr);
        }
        const string name = "serial" + to_string(i);
        auto *node = ports[i];
        if (find(changed.begin(), changed.end(), true) == changed.end()) continue;
        if (!node && ++children > CFG_MAX_CHILDREN) return "No room to add " + name + ".";

        auto set = [&](Field id)
        {
            if (node ? changed[id] : !draft[id].empty())
                pending[i].emplace_back(line[id].key, draft[id]);
        };
        set(Disabled);
        if (draft[Disabled] != STR_YES) set(NullAttach);
        if (draft[Disabled] != STR_YES && draft[NullAttach] != STR_YES)
        {
            if (activating || changed[ListenAddress])
            {
                vector<string> addresses;
                string error;
                auto& address = draft[ListenAddress];
                if (!serial_parse_listen_addresses(address, addresses, error))
                    return line[ListenAddress].label + ": " + error;
                const bool blank = address.find_first_not_of(" \t") == string::npos;
                address.clear();
                if (!blank)
                    for (const auto& part : addresses) address += (address.empty() ? "" : ", ") + part;
            }
            if ((activating || changed[Program] || changed[Arguments]) && draft[Program].find('"') != string::npos)
                return line[Program].label + ": No double quotes are allowed in the program path.";
            set(Port);
            set(ListenAddress);
            set(RawMode);
            if (draft[Wait] == "default") draft[Wait].clear();
            set(Wait);
            if (!draft[Program].empty())
            {
                draft[Program] = "\"" + draft[Program] + "\" " + draft[Arguments];
                changed[Program] = changed[Program] || changed[Arguments];
            }
            set(Program);
        }

        if (!node) continue;
        int count = node->editor_value_count();
        for (const auto& [key, value] : pending[i])
        {
            if (!value.empty())
            {
                if (!node->get_text_value(key.c_str())) ++count;
                continue;
            }
            int matches = 0;
            for (int k = 0; k < node->editor_value_count(); ++k)
                if (!strcasecmp(node->editor_value_name(k), key.c_str())) ++matches;
            if (matches > 1) return "Cannot remove repeated setting " + name + "." + key + ".";
            count -= matches;
        }
        if (count > CFG_MAX_VALUES) return name + " already has the maximum number of settings.";
    }
    if (invalid_port) *invalid_port = SIZE_MAX;
    changes = std::move(pending);
    return {};
}

/** Consume the validated edits, freeing slots before inserting new settings. **/
void SerialForm::apply()
{
    for (size_t i = 0; i < changes.size(); ++i)
    {
        if (changes[i].empty()) continue;
        const string name = "serial" + to_string(i);
        auto *&node = ports[i];
        if (!node) node = edit_node(&board, nullptr, name, "serial");
        for (auto& [key, value] : changes[i])
            if (value.empty()) node->remove_value(key.data());
        for (const auto& [key, value] : changes[i])
            if (!value.empty()) node->set_value(strdup(key.c_str()), strdup(value.c_str()));
        changes[i].clear();
    }
    SerialForm updated(board);
    rows = std::move(updated.rows);
    children = updated.children;
}

/** Check both firmware and capacity before changing any system settings. **/
static bool apply_system(const SystemForm& system, EditorField *fields, const EditorField *initial)
{
    const size_t count = system.entries.size();
    vector<char *> values(count);
    SystemChanges edits;
    for (size_t i = 0; i < count; ++i)
    {
        auto& field = fields[i];
        if (!validate_editor_field(field, &initial[i]))
        {
            const string error = string("Invalid value for ") + system.entries[i].label + ".";
            show_text("Error", error.c_str());
            return false;
        }
        values[i] = field.value.data();
        edits.changed.push_back(field.type == EditorField::Type::Choice
            ? strcasecmp(field.value.c_str(), initial[i].value.c_str()) != 0 : field.value != initial[i].value);
    }
    if (!system.prepare(system.entries, values.data(), edits)) return false;

    int total = sys0->editor_value_count();
    for (const char *key : edits.remove)
    {
        int matches = 0;
        for (int i = 0; i < sys0->editor_value_count(); ++i)
            if (!strcasecmp(sys0->editor_value_name(i), key)) ++matches;
        if (matches > 1)
        {
            show_text("Error", (string("Cannot remove repeated setting ") + key + ".").c_str());
            return false;
        }
        total -= matches;
    }
    for (const auto& item : edits.write)
        if (!sys0->get_text_value(item.first)) ++total;
    if (total > CFG_MAX_VALUES)
    {
        show_text("Error", "sys0 already has the maximum number of settings.");
        return false;
    }
    for (const char *key : edits.remove) sys0->remove_value((char *)key);
    for (const auto& [key, value] : edits.write) sys0->set_value(strdup(key), strdup(value.c_str()));
    return true;
}

/** Match processor slots by number, independent of the order of the blocks. **/
struct ProcessorForm
{
    vector<CConfigurator *> cpus;
    vector<u64> initial;
    vector<vector<pair<const char *, string>>> changes;
    size_t wanted = 0;

    void append(EditorMachine& machine, vector<FormEntry_t>& entries, vector<EditorField>& fields)
    {
        const auto limits = config_board_limits(registered_class(sys0->get_myValue()).id);
        if (!limits.max_cpus) return;
        vector<size_t> slots(limits.max_cpus, SIZE_MAX);
        for (int i = 0; i < sys0->editor_child_count(); ++i)
        {
            auto *child = sys0->editor_child(i);
            size_t slot = 0;
            while (slot < slots.size() && strcasecmp(child->get_myName(), ("cpu" + to_string(slot)).c_str())) ++slot;
            const auto id = registered_class(child->get_myValue()).id;
            if (slot == slots.size())
            {
                if (!CConfigurator::is_cpu_class(child->get_myValue())) continue;
                throw runtime_error(string("Invalid processor slot: ") + child->get_myName());
            }
            if (slots[slot] != SIZE_MAX || id == c_none || (id != limits.cpu && id != limits.alternate_cpu))
                throw runtime_error("Duplicate or incompatible processor at cpu" + to_string(slot) + ".");
            slots[slot] = i;
        }
        if (slots.front() == SIZE_MAX) throw runtime_error("The system requires cpu0.");
        const auto *primary = sys0->editor_child((int)slots.front())->get_myValue();
        for (size_t i = 0; i < slots.size(); ++i)
        {
            if (slots[i] == SIZE_MAX) continue;
            auto *cpu = sys0->editor_child((int)slots[i]);
            if (i != cpus.size() || strcasecmp(cpu->get_myValue(), primary))
                throw runtime_error("Use matching processors in consecutive slots from cpu0.");
            cpus.push_back(cpu);
        }

        auto *first = cpus.front();
        // Ruby's EV6V modules do not use the Alpha timing settings.
        const bool alpha = registered_class(primary).id != c_ev6v;
        const auto speed = alpha ? first->get_num_value("speed", true, limits.default_mhz * 1000000) : 0;
        const auto ticks = alpha ? first->get_num_value("timer.max_instr_per_tick", false, 1250000) : 0;
#ifndef ES40_JIT
        const bool nohle = alpha && first->get_bool_value("palcode.vms.nohle", false);
#endif
        auto add = [&](FormEntry_t entry, u64 value, const string& preset) {
            if (entry.name) machine.cpu_keys.emplace_back(entry.name);
            entries.push_back(entry);
            fields.push_back(prepare_editor_field(entry, preset.c_str()));
            initial.push_back(value);
        };
        add({"Number of processors", nullptr, nullptr,
             "New processors inherit known settings from cpu0. Reductions remove the highest slots first.", nullptr},
            cpus.size(), to_string(cpus.size()));
        fields.back().type = EditorField::Type::Choice;
        for (int i = 1; i <= limits.max_cpus; ++i) fields.back().choices.push_back(to_string(i));
        if (alpha)
        {
            add({"Speed (MHz)", nullptr, "speed",
                 "Reported speed for cpu0 and processors without a different speed override.", validation_cpu_speed},
                speed, to_string(speed / 1000000));
            add({"Instructions per tick", nullptr, "timer.max_instr_per_tick",
                 "Maximum instructions per timer tick. Different per-CPU limits are kept.", validation_ev68cb_max_ticks},
                ticks, to_string(ticks));
#ifndef ES40_JIT
            add({"Disable PALcode HLE?", nullptr, "palcode.vms.nohle",
                 "Run the real OpenVMS PALcode. Different per-CPU settings are kept.", validation_yes_no},
                nohle, nohle ? STR_YES : STR_NO);
#endif
        }
        machine.cpu_slots = std::move(slots);
        machine.cpu_fields = initial.size();
    }

    bool prepare(FormEntry_t *entries, EditorField *fields, const EditorField *original)
    {
        // A changed processor count can copy cpu0 settings to new slots.
        const bool resize = fields[0].value != original[0].value;
        for (size_t i = 0; i < initial.size(); ++i)
            if (!validate_editor_field(fields[i], resize ? nullptr : &original[i]))
            {
                show_text("Processors", entries[i].label);
                return false;
            }
        wanted = stoi(fields[0].value);
        if (sys0->editor_child_count() + wanted > CFG_MAX_CHILDREN + cpus.size())
        {
            show_text("Processors", "There is no room for that many processors.");
            return false;
        }
        changes.assign(min(wanted, cpus.size()), {});
        for (size_t i = 0; i < changes.size(); ++i)
        {
            auto *cpu = cpus[i];
            int count = cpu->editor_value_count();
            for (size_t j = 1; j < initial.size(); ++j)
            {
                const char *key = entries[j].name;
                const string& value = fields[j].value;
                const bool speed = !strcmp(key, "speed");
                const bool flag = fields[j].is_choice();
                const u64 requested = flag ? value == STR_YES : stoull(value);
                if (requested == (speed ? initial[j] / 1000000 : initial[j])) continue;
                if (!cpu->get_text_value(key)) ++count;
                else
                {
                    try
                    {
                        const u64 current = flag ? cpu->get_bool_value(key, false) : cpu->get_num_value(key, speed, 0);
                        if (current != initial[j]) continue;
                    }
                    catch (const CException& error)
                    {
                        show_text(cpu->get_myName(), error.message().c_str());
                        return false;
                    }
                }
                changes[i].emplace_back(key, flag ? value : to_string(requested) + (speed ? "M" : ""));
            }
            if (count > CFG_MAX_VALUES)
            {
                show_text("Processors", ("No room for more settings on cpu" + to_string(i) + ".").c_str());
                return false;
            }
        }
        if (wanted < cpus.size())
        {
            string disabled;
            for (size_t i = wanted; i < cpus.size(); ++i)
                disabled += (disabled.empty() ? "cpu" : ", cpu") + to_string(i);
            if (!confirm_removal(disabled))
            {
                fields[0].value = to_string(cpus.size());
                return false;
            }
        }
        return true;
    }

    void apply()
    {
        for (size_t i = 0; i < changes.size(); ++i)
            for (const auto& [key, value] : changes[i])
                cpus[i]->set_value(strdup(key), strdup(value.c_str()));
        for (size_t i = cpus.size(); i > wanted; --i) sys0->remove_child(cpus[i - 1]);
        for (size_t i = cpus.size(); i < wanted; ++i)
        {
            auto *first = cpus.front();
            auto *cpu = edit_node(sys0, nullptr, "cpu" + to_string(i), first->get_myValue());
            for (auto key = registered_class(first->get_myValue()).known_values; key && *key; ++key)
                if (const char *value = first->get_text_value(*key))
                    cpu->add_value(strdup(*key), strdup(value));
        }
    }
};

/** Validate the active backend before applying any part of the machine draft. **/
static function<void()> prepare_host(EditorMachine& machine, const vector<FormEntry_t>& entries,
                                    const vector<EditorField>& fields)
{
    const size_t first = machine.host.front().first;
    const auto *backend = machine.window_system(fields[first].value);
    auto *gui = theConfig->find_direct_child("gui");
    auto reject = [&](size_t index, const char *message) {
        machine.invalid_host = index;
        show_text("Window and input", message);
        return function<void()>{};
    };
    if (!backend) return [] {};
    if (!gui && theConfig->editor_child_count() >= CFG_MAX_CHILDREN)
        return reject(first, "No room for a new gui block.");

    int total = gui ? gui->editor_value_count() : 0;
    vector<pair<const char *, string>> writes;
    bool mapping = false, mapping_changed = false;
    for (size_t i = first + 1; i < fields.size(); ++i)
    {
        const auto& entry = entries[i];
        if (!host_field(entry, backend)) continue;
        const auto& value = fields[i].value;
        const bool changed = !same_form_value(machine.host_value(entry), value.c_str());
        if (!strcmp(entry.name, "keyboard.use_mapping"))
        {
            mapping = value == STR_YES;
            mapping_changed = changed;
        }
        if (!changed && !(mapping_changed && !strcmp(entry.name, "keyboard.map"))) continue;
        if (auto error = gui_error(entry, value.c_str(), mapping)) return reject(i, error);
        if (!changed) continue;
        if ((!gui || !gui->get_text_value(entry.name)) && ++total > CFG_MAX_VALUES)
            return reject(i, "The gui block already has the maximum number of settings.");
        writes.emplace_back(entry.name, value);
    }
    return [=] {
        auto *node = edit_node(theConfig, gui, "gui", backend);
        for (const auto& [key, value] : writes) node->set_value(strdup(key), strdup(value.c_str()));
    };
}

static bool edit_settings(const char *title, EditorMachine *machine, SystemForm system = {})
{
    optional<SerialForm> form;
    vector<FormEntry_t> entries;
    vector<EditorField> fields;
    if ((machine || system.entries.empty()) && !strcasecmp(sys0->get_myValue(), "clipper"))
    {
        try { form.emplace(*sys0); }
        catch (const runtime_error& error)
        {
            if (!machine) throw;
            machine->serial_error = error.what();
        }
    }
    if (form)
    {
        if (machine)
        {
            machine->serial = form->child_indices();
            for (const auto& row : form->lines().front()) machine->serial_keys.push_back(row.key);
        }
        for (const auto& line : form->lines())
            for (const auto& row : line)
            {
                entries.push_back({row.label.c_str(), nullptr, row.key.c_str(), row.help.c_str(), nullptr});
                fields.push_back(row.field);
            }
    }

    const size_t system_first = fields.size();
    for (const auto& entry : system.entries)
    {
        entries.push_back(entry);
        fields.push_back(prepare_editor_field(entry, sys0->get_text_value(entry.name)));
    }
    ProcessorForm processors;
    const size_t cpu_first = fields.size();
    if (machine)
    {
        machine->system_fields = system.entries.size();
        for (const auto& entry : system.entries) machine->system_keys.emplace_back(entry.name);
        if (registered_class(sys0->get_myValue()).id == c_pelican) machine->system_keys.emplace_back("memory.bits");
        try { processors.append(*machine, entries, fields); }
        catch (const runtime_error& e) { machine->cpu_error = e.what(); }
        catch (const CException& e) { machine->cpu_error = e.message(); }
        machine->append_host(entries, fields);
    }
    const auto initial = fields;
    while (machine ? editor_ui->machine(*machine, entries.data(), fields)
                   : editor_ui->form(title, entries.data(), fields))
    {
        function<void()> apply_host;
        if (machine)
        {
            machine->invalid_system = machine->invalid_cpu = false;
            machine->invalid_port = machine->invalid_host = SIZE_MAX;
            apply_host = prepare_host(*machine, entries, fields);
            if (!apply_host) continue;
        }
        int children = sys0->editor_child_count();
        if (machine && machine->cpu_fields)
        {
            if (!processors.prepare(entries.data() + cpu_first, fields.data() + cpu_first, initial.data() + cpu_first))
            {
                machine->invalid_port = SIZE_MAX;
                machine->invalid_cpu = true;
                continue;
            }
            // CPU and serial changes share the same child limit.
            children += (int)processors.wanted - (int)processors.cpus.size();
        }
        if (form)
        {
            SerialForm::Values values;
            size_t index = 0;
            for (auto& line : values)
                for (auto& value : line) value = fields[index++].value;
            const string error = form->validate(values, children, machine ? &machine->invalid_port : nullptr);
            if (!error.empty()) { show_text("Error", error.c_str()); continue; }
        }
        if (!system.entries.empty() && !apply_system(system, fields.data() + system_first, initial.data() + system_first))
        {
            if (machine) machine->invalid_system = true;
            continue;
        }
        if (machine && machine->cpu_fields) processors.apply();
        if (form) form->apply();
        if (apply_host) apply_host();
        return true;
    }
    return false;
}

void edit_serial(const char *title)
{
    try { edit_settings(title, nullptr); }
    catch (const runtime_error& error) { show_text("Error", error.what()); }
}

static SystemForm system_form()
{
    if (!strcasecmp(sys0->get_myValue(), "clipper")) return clipper_form();
    if (!strcasecmp(sys0->get_myValue(), "pelican")) return pelican_form();
    return {};
}

static void edit_system(const char *title)
{
    edit_settings(title, nullptr, system_form());
}

/**
 * Floppy configuration
 **/

static bool is_fdc0(const char *name)
{
    return !strncasecmp(name, "fdc0", 4) && string_view(name + 4).find_first_not_of('0') == string_view::npos;
}

// Menu for floppy disks
void edit_floppy(const char *title)
{
    while (true)
    {
        CConfigurator *c = nullptr;
        for (int i = 0; i < sys0->editor_child_count(); ++i)
        {
            auto *child = sys0->editor_child(i);
            if (!is_fdc0(child->get_myName())) continue;
            if (c || registered_class(child->get_myValue()).id != c_floppy)
            {
                show_text("Drive conflict", "Expected one floppy controller at fdc0.");
                return;
            }
            c = child;
        }
        const auto slots = disk_menu_slots(c, c_floppy);
        if (slots.empty()) return;
        const size_t sel = show_disk_menu(title, c, slots, true, "Remove all floppy drives",
            "Remove all drives from the floppy controller. Image files are kept.\n"
            "The emulator supplies an empty drive A if it is not configured.\n"
            "To keep a drive attached without media, configure it and choose Empty drive.", MENU_2ND_LEVEL);
        if (sel > slots.size()) break;
        if (sel == slots.size())
        {
            if (remove_drives(c, slots, "all floppy drives")) break;
            continue;
        }
        edit_onboard_drive(title, c, "fdc0", c_floppy, slots, sel);
    }
}

/**
 * IDE bus configuration
 **/

// Form for IDE bus settings
static void edit_ide_settings(const char *title, CConfigurator *c)
{
    FormEntry_t entry[] = {
        {"dma?", STR_YES, "dma",
         "Allow the guest to use (busmaster) DMA transfers on this\n"
         "IDE controller. Set to false to force PIO-only operation.",
         validation_yes_no}};
    const size_t num_entries = std::size(entry);
    FormValues_t preset;
    size_t idx;

    preset = (FormValues_t)calloc(num_entries, sizeof(char *));

    for (size_t i = 0; i < num_entries; ++i)
    {
        char *p;
        if (entry[i].name != NULL && c != nullptr && (p = c->get_text_value(entry[i].name)) != NULL)
            preset[i] = p;
        else
            preset[i] = (char *)entry[i].preset;
    }

    FormValues_t values = show_form(title, entry, preset, num_entries, NULL);

    if (values != NULL)
    {
        if (!c) c = edit_node(sys0, nullptr, PCI_SLOT_IDE, "ali_ide");
        idx = fentry_index(entry, num_entries, "dma?");
        set_form_value(c, idx, entry[idx].name, values[idx]);

        // Clean up
        for (size_t i = 0; i < num_entries; ++i)
            free(values[i]);
        free(values);
    }
    free(preset);
}

// Menu for IDE bus disks
void edit_ide_disks(const char *title)
{
    while (true)
    {
        CConfigurator *c = get_pcislot(PCI_SLOT_IDE);
        const auto slots = disk_menu_slots(c, c_ali_ide);
        if (slots.empty()) return;
        const size_t sel = show_disk_menu(title, c, slots, false, "Remove all IDE drives",
            "Remove all drives from the IDE controller. Image files are kept.", MENU_3RD_LEVEL);
        if (sel > slots.size()) break;
        if (sel == slots.size())
        {
            if (remove_drives(c, slots, "all IDE drives")) break;
            continue;
        }
        edit_onboard_drive(title, c, PCI_SLOT_IDE, c_ali_ide, slots, sel);
    }
}

// Menu for IDE bus
void edit_ide(const char *title)
{
    if (!check_pci_slots({{PCI_SLOT_IDE, c_ali_ide}})) return;
    MenuEntry_t entry[] = {
        {"Settings", "Edit the IDE controller settings.",
         [](const char *label) { edit_ide_settings(label, get_pcislot(PCI_SLOT_IDE)); }},
        {"Configure drives", "Add or edit drives on the IDE controller.", edit_ide_disks}};

    show_menu(title, entry, std::size(entry), MENU_2ND_LEVEL);
}

static string component_label(CConfigurator *component, bool with_class = true)
{
    auto *parent = component->get_myParent();
    const char *name = component->get_myName();
    int position = 0, count = 0;
    for (int i = 0; i < parent->editor_child_count(); ++i)
    {
        auto *sibling = parent->editor_child(i);
        if (strcasecmp(sibling->get_myName(), name)) continue;
        ++count;
        if (sibling == component) position = count;
    }
    string label = name;
    if (with_class) label += string("=") + component->get_myValue();
    if (count > 1) label += " (" + i2s(position) + " of " + i2s(count) + ")";
    return label;
}

/**
 * Menu to remove system components from the configuration
 */
void remove_component_add_choice(
    vector<MenuEntry_t> &choices,
    vector<CConfigurator *> &configs,
    CConfigurator *c,
    string indent
)
{
    char *myName = c->get_myName();
    string text;
    CConfigurator *rem_c;
    
    if (!strcasecmp(myName, "sys0") || !strcasecmp(myName, "cpu0"))
    {
        text = indent + "(" + myName + "=" + c->get_myValue() + ")";
        rem_c = nullptr;
    }
    else
    {
        text = indent + component_label(c);
        rem_c = c;
    }
    choices.push_back({strdup(text.c_str()), "", NULL});
    configs.push_back(rem_c);
    for (int i = 0; i < c->editor_child_count(); ++i)
        remove_component_add_choice(choices, configs, c->editor_child(i), indent + "  ");
}

void remove_component(const char *title)
{
    for (;;)
    {
        vector<MenuEntry_t> choices;
        vector<CConfigurator *> configs;

        CConfigurator *theGui = theConfig->find_direct_child("gui");
        if (theGui != nullptr)
            remove_component_add_choice(choices, configs, theGui, "");
        remove_component_add_choice(choices, configs, sys0, "");

        const size_t sel = show_menu(title, choices.data(), choices.size(), MENU_2ND_LEVEL);
        for (size_t i = 0; i < choices.size(); ++i)
            free((char*)choices[i].text);

        if (sel >= configs.size()) return;
        if (configs[sel] != nullptr)
        {
            CConfigurator *component = configs[sel];
            CConfigurator *parent = component->get_myParent();
            string target;
            if (parent != sys0 && parent != theConfig)
                target = string(parent->get_myName()) + " / ";
            target += component_label(component);
            if (confirm_removal(target, component->editor_child_count() != 0))
                remove_device(component);
        }
    }
}

/** Keep room for navigation on a 24-line terminal. **/
static size_t advanced_menu(const string& title, const vector<string>& labels, size_t& first)
{
    constexpr size_t per_page = 12;
    for (;;)
    {
        const size_t end = (std::min)(first + per_page, labels.size());
        vector<MenuEntry_t> items;
        for (size_t i = first; i < end; ++i)
            items.push_back({labels[i].c_str(), labels[i].c_str(), nullptr});
        if (first) items.push_back({"Previous page", "Show the previous entries.", nullptr});
        if (end < labels.size()) items.push_back({"Next page", "Show the next entries.", nullptr});

        string caption = short_menu_text(title, 58);
        if (labels.size() > per_page)
            caption += " (" + to_string(first / per_page + 1) + "/" +
                       to_string((labels.size() + per_page - 1) / per_page) + ")";
        const size_t sel = show_menu(caption.c_str(), items.data(), items.size(), MENU_2ND_LEVEL);
        if (sel >= items.size()) return labels.size();
        if (first + sel < end) return first + sel;
        if (first && first + sel == end) first -= per_page;
        else first = end;
    }
}

struct AdvancedValue
{
    const char *name;
    const char *value = nullptr;
    const char *read_only = nullptr;
    bool repeated = false;
};

/** Match the first occurrence just as the emulator does. **/
static vector<AdvancedValue> advanced_values(CConfigurator *node, const vector<string>& inline_keys)
{
    vector<AdvancedValue> values;
    for (auto key = registered_class(node->get_myValue()).known_values; key && *key; ++key)
        values.push_back({*key});

    const size_t known = values.size();
    for (int i = 0; i < node->editor_value_count(); ++i)
    {
        const char *name = node->editor_value_name(i);
        const char *value = node->editor_value(i);
        size_t key = 0;
        while (key < known && strcasecmp(values[key].name, name)) ++key;
        if (key == known)
            values.push_back({name, value, "Unknown key."});
        else if (values[key].value)
        {
            values[key].repeated = true;
            values.push_back({name, value, "The first occurrence takes precedence."});
        }
        else
        {
            values[key] = {name, value};
            if (strlen(value) > 32767) values[key].read_only = "Value too long for the editor.";
        }
    }
    // Pending inline fields own their keys until Save.
    values.erase(remove_if(values.begin(), values.end(), [&](const AdvancedValue& key) {
        for (const auto& name : inline_keys)
            if (!strcasecmp(key.name, name.c_str())) return true;
        return false;
    }), values.end());
    return values;
}

/** Check flags and CPU speeds before a dedicated editor reads them. **/
static bool valid_advanced_value(const char *name, const char *value)
{
    if (strpbrk(value, "\r\n"))
        show_text("Error", "Enter a single line of text.");
    else if (!strncasecmp(name, "hotkey.", 7))
    {
        unsigned modifiers;
        const bool release = !strcasecmp(name, "hotkey.release_input");
        if (release ? parse_win32_release_chord(value, modifiers) : valid_shortcut(value))
            return true;
        show_text("Invalid shortcut", "Enter a valid shortcut or none.");
    }
    else if (!strcasecmp(name, "speed") && (!isdigit((unsigned char)*value) || value[strspn(value, "0123456789KkMmGgTt")]))
        show_text("Error", "Enter a CPU speed such as 150M.");
    else
    {
        for (const char *flag : {"vga_console", "graphics.multihead", "cdrom", "read_only",
                                 "offline", "rom.flash0.vpp", "rom.flash1.vpp"})
            if (!strcasecmp(name, flag))
            {
                for (const char *word : {"yes", "no", "true", "false", "1", "0"})
                    if (!strcasecmp(value, word)) return true;
                show_text("Error", "Enter yes, no, true, false, 1 or 0.");
                return false;
            }
        return true;
    }
    return false;
}

static bool check_advanced_value(FormEntry_t entry[], size_t, FormValues_t values)
{
    if (!strcmp(values[1], "Remove") || (!changed_fields[0] && !changed_fields[1])) return true;
    return valid_advanced_value(entry[0].name, !strcmp(values[1], "Set empty") ? "" : values[0]);
}

static void edit_advanced_value(CConfigurator *node, const AdvancedValue& key)
{
    if (key.read_only)
    {
        string text = string(key.read_only) + "\n\n\"" + key.value + "\"";
        show_text(short_menu_text(key.name, 60).c_str(), text.c_str());
        return;
    }

    vector<string> actions = {"Edit value", "Set empty"};
    if (key.value && !key.repeated) actions.push_back("Remove");
    FormEntry_t entry[] = {
        {"Value", key.value, key.name, "Enter the value without surrounding quotes.", nullptr},
        {"Action", actions.front().c_str(), nullptr,
         "Set empty writes \"\". Remove deletes the key if it occurs only once.", nullptr, &actions}};
    FormValues_t values = show_form(key.name, entry, nullptr, std::size(entry), check_advanced_value);
    if (!values) return;

    const bool empty = !strcmp(values[1], "Set empty");
    if (!strcmp(values[1], "Remove"))
        node->remove_value((char *)key.name);
    else if (empty || changed_fields[0])
    {
        if (!key.value && node->editor_value_count() >= CFG_MAX_VALUES)
            show_text("Error", "This block already has the maximum number of values.");
        else
            set_form_value(node, 0, key.name, empty ? "" : values[0], empty);
    }
    for (size_t i = 0; i < std::size(entry); ++i) free(values[i]);
    free(values);
}

static EditorField advanced_field(classid type, const AdvancedValue& key, FormEntry_t& entry)
{
    entry = {key.name, key.value, key.name, key.read_only, nullptr};
    if (key.read_only)
    {
        EditorField field;
        field.type = EditorField::Type::ReadOnly;
        field.value = key.value;
        return field;
    }

    static const set<string> flags = {
        "vga_console", "dma", "crc", "trace_packets", "autonegotiate_delay", "drop_privileges",
        "read_only", "cdrom", "offline", "graphics.multihead", "rom.flash0.vpp", "rom.flash1.vpp",
        "idle_nap", "unaligned_fixup", "idle_mp_wake", "idle_detect_debug", "boot.direct_srm",
        "disabled", "raw_mode", "null_attach", "wait_for_connection", "break_menu"
    };
    string name = key.name;
    for (auto& c : name) c = (char)tolower((unsigned char)c);
    if (type == c_sandpiper && name == "switch.s3")
    {
        static const vector<string> positions = {"up", "down"};
        entry.label = "Console";
        entry.description = "S3 up selects the display. S3 down selects the serial console.\n"
                            "Choose (default) to remove the setting and use the display.";
        entry.choices = &positions;
    }
    else if (type == c_flamingo && name == "switch.s3")
    {
        static const vector<string> positions = {"right", "left"};
        entry.label = "Console";
        entry.description = "S3 right selects the display. S3 left selects the serial console.\n"
                            "Choose (default) to remove the setting and use the display.";
        entry.choices = &positions;
    }
    else if (flags.count(name))
        entry.validation_callback = validation_yes_no;
    else if (name == "framebuffer.path" || name == "lpt.outfile" || name == "frame_file" ||
             name == "flash" || name == "rom.toy" || name.find(".nvram") != string::npos)
        entry.validation_callback = validation_output_file;
    else if (name == "rom" || name == "firmware" || name.compare(0, 4, "rom.") == 0)
        entry.validation_callback = validation_file;

    auto field = prepare_editor_field(entry, nullptr);
    if (name == "memory.bits")
    {
        const auto limits = config_board_limits(type);
        entry.label = "Memory";
        entry.description = "Guest memory in MiB (M) or GiB (G).\nChoose (default) to use the board default.";
        field.type = EditorField::Type::Choice;
        for (int i = limits.min_bits; i <= limits.max_bits; ++i)
            field.choices.push_back(memory_bits2size(i));
        const int bits = limits.memory_bits(key.value);
        field.value = bits ? memory_bits2size(bits) : '"' + field.value + '"';
    }
    if (field.is_choice())
    {
        if (!entry.description) entry.description = "Choose (default) to remove this setting.";
        // Keep an unrecognized value such as a literal "(default)" distinct from an unset key.
        if (entry.choices && key.value && !validate_editor_field(field)) field.value = '"' + field.value + '"';
        field.choices.insert(field.choices.begin(), "(default)");
        if (!key.value) field.value = "(default)";
    }
    else entry.description = "Leave blank for the default. Enter \"\" to set an empty value.";

    if (field.file != EditorField::File::None &&
        (type == c_jensen || type == c_sandpiper || type == c_flamingo || type == c_ruby))
    {
        // Board-specific entries precede the shared defaults.
        static const struct { classid board; const char *name, *label, *help; } files[] = {
            {c_jensen, "rom.srom", "CPU serial ROM (SROM)",
             "Select an 8 KiB Jensen SROM or a complete EV4 serial stream."},
            {c_jensen, "rom.flash0", "FEPROM0 image",
             "Select a 1 MiB flash or a 256 KiB read-only image.\nLeave blank for an empty socket."},
            {c_jensen, "rom.flash0.nvram", "FEPROM0 writable image",
             "Use a separate file for the 1 MiB FEPROM0.\nLeave blank to use <image>.feprom0.nvram."},
            {c_jensen, "rom.flash1", "FEPROM1 console image",
             "Select a 1 MiB Jensen console image.\nChanges are saved in a separate writable image."},
            {c_jensen, "rom.flash1.nvram", "FEPROM1 writable image",
             "Use a separate file for the 1 MiB FEPROM1.\nLeave blank to use <image>.feprom1.nvram."},
            {c_jensen, "rom.toy", "Clock and settings memory",
             "Leave blank to save clock settings in jensen-toy.rom."},
            {c_sandpiper, "rom.flash0", "I/O flash (SAND_IO I21F)",
             "Select a raw 256 KiB SAND_IO image.\nDirect SRM boot requires V7.0 I21F."},
            {c_sandpiper, "rom.flash2", "System flash (SAND_SYS S887)",
             "Select a raw 256 KiB SAND_SYS image.\nDirect SRM boot requires V7.0 S887."},
            {c_sandpiper, "rom.toy", "Clock and settings memory",
             "Leave blank to save clock settings in sandpiper-toy.rom.\nEnter \"\" to disable saving."},
            {c_flamingo, "rom.flash0", "I/O flash (FLAM_IO I21F)",
             "Select a raw 256 KiB FLAM_IO image.\nDirect SRM boot requires V7.0 I21F."},
            {c_flamingo, "rom.flash2", "System flash (FLAM_SYS S885)",
             "Select a raw 256 KiB FLAM_SYS image.\nDirect SRM boot requires V7.0 S885."},
            {c_flamingo, "rom.toy", "Clock and settings memory",
             "Leave blank to save clock settings in flamingo-toy.rom.\nEnter \"\" to disable saving."},
            {c_ruby, "rom.srom", "CPU serial ROM",
             "Select the Ruby serial ROM for the installed processor."},
            {c_ruby, "rom.grom", "Console ROM (GROM)",
             "Select the 896 KiB GROM that matches the CPU serial ROM."},
            {c_ruby, "rom.eeprom", "Initial EEPROM image",
             "Optional 8 KiB image. A saved copy takes precedence.\nWithout either file, the EEPROM starts erased."},
            {c_ruby, "rom.eeprom.nvram", "Writable EEPROM image",
             "Choose a separate file to save EEPROM changes.\nLeave blank for the default. Enter \"\" to disable saving."},
            {c_ruby, "rom.toy", "Clock and settings memory",
             "Choose a file to save clock settings.\nLeave blank for the default. Enter \"\" to disable saving."},
            {c_none, "rom.srom", "CPU serial ROM (64 KiB EPROM)",
             "Use the full 64 KiB CPU EPROM dump for cold boot.\nClear this field for direct SRM boot."},
            {c_none, "framebuffer.path", "Picture export file",
             "Export the first display in IFB1 format.\nLeave blank to disable export."}
        };
        for (const auto& file : files)
            if ((file.board == c_none || file.board == type) && name == file.name)
            {
                entry.label = file.label;
                entry.description = file.help;
                break;
            }
    }
    if (key.value && !*key.value) field.value = "\"\"";
    if (key.repeated) entry.description = "First occurrence. This key cannot be removed.";
    return field;
}

/** Edit the remaining keys in one scrolling form. **/
static function<void()> advanced_form(CConfigurator *node, const vector<string>& inline_keys)
{
    const auto keys = advanced_values(node, inline_keys);
    if (keys.empty()) return {};
    return [node, keys] {
        const auto type = registered_class(node->get_myValue()).id;
        vector<FormEntry_t> entries(keys.size());
        vector<EditorField> fields;
        for (size_t i = 0; i < keys.size(); ++i)
            fields.push_back(advanced_field(type, keys[i], entries[i]));

        const auto initial = fields;
        if (!editor_ui->form(node->get_myName(), entries.data(), fields)) return;
        vector<const char *> removals;
        vector<pair<const char *, const char *>> writes;
        int count = node->editor_value_count();
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const auto& key = keys[i];
            auto& value = fields[i].value;
            if (key.read_only || value == initial[i].value) continue;
            if (value.empty() || (fields[i].is_choice() && value == "(default)"))
            {
                if (key.repeated) throw runtime_error(string(key.name) + " occurs more than once and cannot be removed.");
                removals.push_back(key.name);
                --count;
                continue;
            }
            if (fields[i].is_choice() && !strcasecmp(key.name, "memory.bits"))
                value = i2s(memory_size2bits(value.data()));
            const char *text = value == "\"\"" ? "" : value.c_str();
            if (!valid_advanced_value(key.name, text)) return;
            writes.emplace_back(key.name, text);
            if (!key.value) ++count;
        }
        if (count > CFG_MAX_VALUES) throw runtime_error("This block already has the maximum number of values.");
        for (auto name : removals) node->remove_value((char *)name);
        for (const auto& [name, value] : writes) node->set_value(strdup(name), strdup(value));
    };
}

static void edit_advanced_block(CConfigurator *node, const string& title)
{
    size_t first = 0;
    for (;;)
    {
        auto keys = advanced_values(node, {});
        if (keys.empty()) return show_text(title.c_str(), "This component has no settings.");
        vector<string> labels;
        for (const auto& key : keys)
        {
            string text = string(key.name) + " = ";
            text += key.value ? string("\"") + key.value + "\"" : "<absent>";
            const string tag = key.read_only ? " [read-only]" : key.repeated ? " [first]" : "";
            labels.push_back(short_menu_text(text, 68 - tag.size()) + tag);
        }
        const size_t sel = advanced_menu(title, labels, first);
        if (sel >= keys.size()) return;
        edit_advanced_value(node, keys[sel]);
    }
}

static void add_advanced_block(CConfigurator *node, const string& path,
                               vector<CConfigurator *>& nodes, vector<string>& labels)
{
    nodes.push_back(node);
    string label = path + component_label(node);
    if (label.size() > 68) label = to_string(nodes.size()) + " ... / " + component_label(node);
    labels.push_back(short_menu_text(label, 68));
    const string prefix = path + component_label(node, false) + " / ";
    for (int i = 0; i < node->editor_child_count(); ++i)
        add_advanced_block(node->editor_child(i), prefix, nodes, labels);
}

static void edit_advanced(const char *title)
{
    vector<CConfigurator *> nodes;
    vector<string> labels;
    add_advanced_block(sys0, "", nodes, labels);
    if (auto *gui = theConfig->find_direct_child("gui"))
        add_advanced_block(gui, "", nodes, labels);

    size_t first = 0;
    for (;;)
    {
        const size_t sel = advanced_menu(title, labels, first);
        if (sel >= nodes.size()) return;
        edit_advanced_block(nodes[sel], labels[sel]);
    }
}

static void show_board_limits(const char *title)
{
    const auto info = inspect_editor_board(sys0);
    string text = "Configured CPUs: " + to_string(info.cpu_count);
    for (const auto& line : info.board_details) text += "\n" + line;
    show_text(title, text.c_str());
}

static bool check_graphics(CConfigurator& draft, unsigned displays)
{
    auto *board = draft.find_direct_child("sys0");
    auto *ali = board->find_child_myValue("ali");
    const bool vga = ali && ali->get_bool_value("vga_console");
    bool multihead;
    try { multihead = board->get_bool_value("graphics.multihead", false); }
    catch (const CConfigurationException&)
    {
        show_text("Error", "Choose yes or no for graphics.multihead in Advanced values.");
        return false;
    }

    if (!displays && vga)
    {
        show_text("Error", "Graphics console output is enabled in the ALI settings\n"
                           "without a graphics card.");
        return false;
    }
    if (displays == 0 || (displays == 1 && config_board_limits(board->get_class_id()).cxturbo)) return true;

    CConfigurator *gui = draft.find_direct_child("gui");
    if (!gui)
    {
        show_text("Error", "You configured a graphics card without configuring a GUI.");
        return false;
    }
    if (displays == 1) return true;

    const char *backend = gui->get_myValue();
    const bool single_display = !strcasecmp(backend, "X11") || !strcasecmp(backend, "null");
    if (multihead && !single_display) return true;

    const char *title = multihead ? "The configured GUI supports only one display" :
                                    "Multiple displays require multihead graphics";
    string help;
    if (!multihead) help += "Enable multihead graphics (graphics.multihead).\n";
    if (single_display) help += "Choose SDL or Native Windows as the display backend.\n";
    help += "Alternatively, configure only one graphics card.";
    MenuEntry_t entry[] = {
        {"Return to editing", help.c_str(), NULL},
        {"Save anyway", "Keep the current display settings.", NULL}};
    return show_menu(title, entry, std::size(entry), MENU_2ND_LEVEL) == 1;
}

/** Use the parsed strings only for the lifetime of the placement check. **/
static void add_draft_device(CConfigurator& parent, ConfigDeviceInfo& device, const string& prefix)
{
    const string path = prefix + device.name;
    if (device.slot_error) throw runtime_error(path + ": " + device.slot_error);

    auto *node = parent.add_draft_child(device.name.data(), device.class_name.data());
    for (auto& setting : device.values)
        node->add_value(setting.first.data(), setting.second.data());
    for (auto& child : device.children)
        add_draft_device(*node, child, path + " / ");
}

struct DraftFile
{
    filesystem::path path;
    string setting;
    bool shared;
};

/** Collect writable files and the bases that overlays need to keep unchanged. **/
static void collect_draft_files(CConfigurator& node, const string& owner, vector<DraftFile>& files,
                                bool framebuffer = false)
{
    auto record = [&](const string& key, const string& value, bool shared = false) {
        if (value.empty()) return;
        const auto path = configuration_directory / value;
        error_code error;
        const auto resolved = filesystem::weakly_canonical(path, error);
        files.push_back({error ? path.lexically_normal() : resolved, owner + " / " + key + " = " + value, shared});
    };

    auto add = [&](const char *key, const string& fallback = "") {
        record(key, node.get_text_value(key, fallback.c_str()));
    };

    if (framebuffer) add("framebuffer.path");
    switch (node.get_class_id())
    {
    case c_file:
    case c_device:
    {
        bool read_only;
        try { read_only = node.get_bool_value("read_only", node.get_bool_value("cdrom")); }
        catch (const CConfigurationException&) { break; } // Leave malformed legacy flags to the drive editor.

        const bool device = node.get_class_id() == c_device;
        const char *overlay = node.get_text_value("overlay_file", "");
        if (!device && *overlay)
        {
            record("file", node.get_text_value("file", ""), true);
            record("overlay_file", overlay, read_only);
        }
        else if (!read_only)
            add(device ? "device" : "file");
        break;
    }
    case c_lsi53c1020:
        add("flash");
        break;
    case c_clipper:
        add("rom.flash", "flash.rom");
        add("rom.dpr", "dpr.rom");
        if (node.find_child_myValue("ali")) add("rom.toy", "toy.rom");
        break;
    case c_jensen:
        add("rom.toy", "jensen-toy.rom");
        for (const string bank : {"0", "1"})
        {
            const string key = "rom.flash" + bank;
            const string seed = node.get_text_value(key.c_str(), "");
            const string nvram = key + ".nvram";
            string path = node.get_text_value(nvram.c_str(), "");
            if (path.empty() && !seed.empty())
            {
                // Only the 1 MiB flash devices have persistent backing.
                error_code error;
                if (filesystem::file_size(configuration_directory / seed, error) == 1024 * 1024)
                    path = seed + ".feprom" + bank + ".nvram";
            }
            record(nvram, path);
        }
        break;
    case c_pelican:   add("rom.toy", "pelican-toy.rom"); break;
    case c_sandpiper: add("rom.toy", "sandpiper-toy.rom"); break;
    case c_flamingo:  add("rom.toy", "flamingo-toy.rom"); break;
    case c_ruby:
    {
        auto *cpu = node.find_direct_child("cpu0");
        const bool console = cpu && cpu->get_class_id() == c_ev6v;
        const string seed = node.get_text_value("rom.eeprom", "");
        add("rom.toy", console ? "ruby-toy.rom" : "");
        const string nvram = seed.empty() ? "ruby-eeprom.nvram" : seed + ".nvram";
        add("rom.eeprom.nvram", console ? nvram : "");
        break;
    }
    default:
        break;
    }

    for (int i = 0; i < node.editor_child_count(); ++i)
    {
        auto *child = node.editor_child(i);
        collect_draft_files(*child, owner + " / " + child->get_myName(), files);
    }
}

/** Warn before saving, without opening guest images for writing. **/
static bool check_file_paths(CConfigurator& board, unsigned displays)
{
    vector<DraftFile> files;
    collect_draft_files(board, board.get_myName(), files, displays != 0);
    string conflicts;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const auto& file = files[i];
        for (size_t j = 0; j < i; ++j)
        {
            const auto& other = files[j];
            if (file.shared && other.shared) continue;
            bool same = same_file(file.path, other.path);
#ifdef _WIN32
            if (!same) same = _wcsicmp(file.path.c_str(), other.path.c_str()) == 0;
#endif
            if (!same) continue;
            conflicts += "\n\n" + other.setting + "\n" + file.setting;
            break;
        }
    }
    if (conflicts.empty()) return true;

    const string warning = "These settings use the same file. Separate them to avoid data loss or a failed start." + conflicts;
    MenuEntry_t entries[] = {
        {"Return to editing", warning.c_str(), nullptr},
        {"Save anyway", warning.c_str(), nullptr}};
    return show_menu("Conflicting file paths", entries, std::size(entries), MENU_2ND_LEVEL) == 1;
}

/** Each enabled AHA-1742A floppy controller needs its own port range. **/
static vector<string> aha_floppy_choices(CConfigurator *system)
{
    vector<string> choices = {"primary", "secondary"};
    for (auto *card : system->find_children_myValue("aha1742"))
    {
        const char *mode = card->get_text_value("floppy", "primary");
        if (!strcasecmp(mode, "disabled")) continue;
        auto it = find_if(choices.begin(), choices.end(), [mode](const string& choice) {
            return !strcasecmp(mode, choice.c_str());
        });
        if (it == choices.end()) return {};
        choices.erase(it);
    }
    choices.push_back("disabled");
    return choices;
}

/** Check the exact text that will be written, without changing the open document. **/
static bool validate_configuration(string& text)
{
    try
    {
        text = configuration_document->render(theConfig);
        ConfigDeviceInfo gui;
        auto info = inspect_editor_draft(text, gui);
        const auto& board = registered_class(info.system.class_name.c_str());
        if (board.id == c_none) return true;
        if (!board.is_system()) throw runtime_error("sys0 must be a system board.");

        char empty[] = "";
        CConfigurator draft(nullptr, nullptr, nullptr, empty, 0, false);
        add_draft_device(draft, info.system, "");
        if (!gui.name.empty())
        {
            add_draft_device(draft, gui, "");
            if (!draft.get_gui_name()) throw runtime_error("The gui block requires a GUI backend.");
        }
        draft.initialize();
        if (board.id == c_jensen && aha_floppy_choices(draft.find_direct_child("sys0")).empty())
            throw runtime_error("Set AHA-1742A floppy to primary, secondary or disabled. Each port range can be used only once.");
        return check_graphics(draft, info.display_count) &&
               check_file_paths(*draft.find_direct_child("sys0"), info.display_count);
    }
    catch (const CException& e)
    {
        const auto& message = e.message();
        const auto line = message.rfind(", line ");
        show_text("Error", message.substr(0, line == string::npos ? line : message.rfind(": ", line)).c_str());
    }
    catch (const std::exception& e)
    {
        show_text("Error", e.what());
    }
    return false;
}

/** ISA and TURBOchannel displays keep their existing bus and slot. **/
static void edit_display_rom(const char *title, CConfigurator *node)
{
    const char *fallback = registered_class(node->get_myValue()).id == c_hx ? "pmagb-ba-rom.img" : "vgabios.bin";
    FormEntry_t entry[] = {{"rom file", node->get_text_value("rom", fallback), "rom",
                            "Path to the option ROM for this display.", validation_file}};
    if (auto values = show_form(title, entry, nullptr, 1, nullptr))
    {
        set_form_value(node, 0, "rom", values[0]);
        free(values[0]);
        free(values);
    }
}

static vector<u8> read_display_rom(classid id, const char *name)
{
    const auto path = configuration_directory / (name ? name : "");
    error_code ec;
    if (!filesystem::is_regular_file(path, ec)) throw runtime_error("Select an existing display ROM file.");
    ifstream file(path, ios::binary | ios::ate);
    const streamoff size = file.tellg();
    if (size <= 0) throw runtime_error("Cannot read the display ROM or the file is empty.");
    if (id == c_vga && size > 65536) throw runtime_error("VGA ROM exceeds 64 KiB.");
    const auto window = id == c_number9_gxe ? 32768 : (id == c_s3 || id == c_cirrus) ? 65536 : 0;
    if (!window && size > 1024 * 1024) throw runtime_error("Display ROM exceeds 1 MiB.");
    const size_t n = window && size > window ? window : (size_t)size;
    vector<u8> raw(n);
    if (!file.seekg(0).read((char *)raw.data(), n)) throw runtime_error("Cannot read the display ROM.");
    if (id == c_number9_gxe && (n < 3 || get_le16(raw.data()) != 0xaa55 || !raw[2] || raw[2] * 512u > n))
        throw runtime_error("Invalid Number Nine GXE option ROM.");
    if (id == c_hx && !es40_flash::is_hx_rom(raw.data(), raw.size()))
        throw runtime_error("HX requires a 128 KiB DEC PMAGB-BA ROM.");
    return raw;
}

/** Check a newly selected image without starting the display or touching guest state. **/
static void check_display_rom(CConfigurator *node)
{
    const auto id = registered_class(node->get_myValue()).id;
    const char *name = node->get_text_value("rom");
    const bool gloria = id == c_gloria, radeon = id == c_radeon, storm = id == c_powerstorm;
    const bool subsystem = gloria && node->get_bool_value("subsystem_from_rom", false);
    if (subsystem && (node->get_text_value("subsystem_vendor") || node->get_text_value("subsystem_device")))
        throw runtime_error("Choose either ROM or explicit subsystem IDs.");
    if (!subsystem && (!name || (!*name && (gloria || radeon || storm)))) return;
    const auto raw = read_display_rom(id, name);
    if (id == c_s3 || id == c_cirrus || id == c_vga || id == c_hx || id == c_number9_gxe) return;
    const size_t n = raw.size();

    const string layout = node->get_text_value("rom_layout", "exact");
    if (gloria)
    {
        const bool half = layout == "mirror32" || layout == "pad_ff";
        if (!(n == 65536 && layout == "exact") && !(n == 32768 && half))
            throw runtime_error("GLoria ROM requires 64 KiB exact or 32 KiB mirror32 or pad_ff.");
        if (subsystem && (layout == "pad_ff" || !get_le16(&raw[n - 4]) ||
            get_le16(&raw[n - 4]) == 0xffff || get_le16(&raw[n - 2]) == 0xffff))
            throw runtime_error("No usable subsystem IDs in the GLoria ROM.");
    }
    else if (n < 2048 || (layout != "pad_ff" && (layout != "exact" || (n & (n - 1)))))
        throw runtime_error("PCI ROM requires at least 2 KiB and a power-of-two size unless padded.");

    const string_view bytes((const char *)raw.data(), n);
    if ((gloria && (bytes.find("/AGP/") != string::npos || bytes.find("/AGP]") != string::npos)) ||
        (radeon && bytes.find("V200AGP") != string::npos))
        throw runtime_error("An AGP ROM cannot be used with this PCI display.");
    auto identity = [&](const char *key, unsigned fallback) {
        const char *value = node->get_text_value(key);
        if (!gloria || !value || !*value) return fallback;
        char *end;
        const auto number = strtoul(value, &end, 0);
        if (*end || number > 0xffff || *value == '-') throw runtime_error("Invalid GLoria PCI identity.");
        return (unsigned)number;
    };
    const auto vendor = identity("vendor", gloria ? 0x104c : radeon ? 0x1002 : 0x10ba);
    const auto device = identity("device", gloria ? 0x3d07 : radeon ? 0x5157 : 0x0304);
    size_t at = 0;
    for (int i = 0; i < 32; ++i)
    {
        if (at + 26 > n || get_le16(&raw[at]) != 0xaa55) throw runtime_error("Missing option ROM signature.");
        const size_t p = at + get_le16(&raw[at + 24]);
        if ((!gloria && p < at + 26) || p + 24 > n || memcmp(&raw[p], "PCIR", 4) ||
            get_le16(&raw[p + 4]) != vendor || get_le16(&raw[p + 6]) != device)
            throw runtime_error("The ROM does not match the selected PCI display.");
        const size_t length = get_le16(&raw[p + 16]) * 512u, header = raw[at + 2] * 512u;
        const size_t pcir = get_le16(&raw[p + 10]);
        const bool last = (raw[p + 21] & 0x80) != 0;
        if (!length || at + length > n || pcir < 24 || p + pcir > at + length ||
            (gloria && (!last || header != length)) ||
            (raw[p + 20] == 0 ? !header || header > length : !radeon || raw[p + 20] != 3))
            throw runtime_error("Invalid PCI option ROM image.");
        unsigned sum = 0;
        for (size_t end = at + length; at < end; ++at) sum += raw[at];
        if (sum & 255) throw runtime_error("Option ROM checksum failed.");
        if (!last) continue;
        if (storm && any_of(raw.begin() + at, raw.end(), [](u8 b) { return b != 0xff; }))
            throw runtime_error("Unexpected data after the PowerStorm ROM.");
        return;
    }
    throw runtime_error("Unterminated option ROM image chain.");
}

/** Unrelated edits must work with the original ROM offline. **/
static vector<pair<string, string>> rom_settings(CConfigurator *node)
{
    vector<pair<string, string>> settings;
    const auto& type = registered_class(node->get_myValue());
    if (type.is_display())
    {
        for (auto key : {"rom", "rom_layout"})
            if (auto *value = node->get_text_value(key)) settings.emplace_back(key, value);
        if (type.id == c_gloria)
            for (auto key : {"vendor", "device", "subsystem_from_rom", "subsystem_vendor", "subsystem_device"})
                if (auto *value = node->get_text_value(key)) settings.emplace_back(key, value);
    }
    return settings;
}

static function<void()> checked_action(CConfigurator *node, const function<void()>& edit)
{
    if (!edit) return {};
    return [node, edit] {
        const auto before = rom_settings(node);
        try
        {
            node->edit_values([&] {
                edit();
                if (before != rom_settings(node)) check_display_rom(node);
                const auto& type = registered_class(node->get_myValue());
                if (type.id == c_cirrus && is_isa_card(type, node->get_myName()))
                {
                    const auto info = inspect_editor_board(sys0);
                    for (const auto& child : info.system.children)
                        if (child.name == node->get_myName() && child.slot_error) throw runtime_error(child.slot_error);
                }
            });
        }
        catch (const CException& e) { show_text("Device settings", e.message().c_str()); }
        catch (const runtime_error& e) { show_text("Device settings", e.what()); }
    };
}

/** Host settings belong to the top-level gui block, independent of sys0. **/
void EditorMachine::append_host(vector<FormEntry_t>& entries, vector<EditorField>& fields)
{
    auto *gui = theConfig->find_direct_child("gui");
    EditorField window;
    window.type = EditorField::Type::Choice;
    window.value = gui ? string(gui->get_myValue()) + " (unavailable)" : "Not configured";
    for (const auto& choice : gui_choices)
    {
        window.choices.push_back(choice.label);
        if (gui && !strcasecmp(gui->get_myValue(), choice.backend)) window.value = choice.label;
    }
    if (!window_system(window.value)) window.choices.push_back(window.value);
    host.push_back({"Window system", fields.size(), 1});
    entries.push_back({"Window system", nullptr, nullptr,
        "Draws the guest's displays and reads the keyboard and mouse.", nullptr});
    fields.push_back(std::move(window));

#if defined(HAVE_SDL) || defined(_WIN32) || defined(HAVE_X11)
    auto append = [&](const char *title, const vector<FormEntry_t>& form) {
        host.push_back({title, fields.size(), form.size()});
        for (const auto& entry : form)
        {
            entries.push_back(entry);
            fields.push_back(host_value(entry));
        }
    };
    append("Display", gui_video());
    append("Keyboard", gui_keyboard());
    append("Mouse", gui_mouse());
#endif
}

EditorField EditorMachine::host_value(const FormEntry_t& entry) const
{
    auto *gui = theConfig->find_direct_child("gui");
    return prepare_editor_field(entry, gui ? gui->get_text_value(entry.name) : nullptr);
}

EditorActions EditorMachine::host_actions(const vector<string>& keys) const
{
    auto *gui = theConfig->find_direct_child("gui");
    EditorActions actions;
    if (gui) actions.advanced = checked_action(gui, advanced_form(gui, keys));
    return actions;
}

/** A re-added device can render at its old position in the source. **/
static void match_children(ConfigDeviceInfo& device, CConfigurator *parent)
{
    auto& children = device.children;
    if (children.size() != (size_t)parent->editor_child_count()) throw runtime_error("Unexpected device count.");
    for (size_t i = 0; i < children.size(); ++i)
    {
        auto *node = parent->editor_child((int)i);
        auto first = children.begin() + i;
        auto match = find_if(first, children.end(), [node](const ConfigDeviceInfo& child) {
            return child.name == node->get_myName() && child.class_name == node->get_myValue();
        });
        if (match == children.end()) throw runtime_error("Configuration source and device model disagree");
        if (match != first) rotate(first, match, match + 1);
        match_children(*first, node);
    }
}

ConfigDeviceInfo EditorMachine::inspect(ConfigDeviceInfo& gui, vector<ConfigDeviceInfo>& others) const
{
    auto info = inspect_editor_draft(configuration_document->render(theConfig), gui, &others);
    match_children(info.system, sys0);
    info.include_onboard_ide();
    return std::move(info.system);
}

/** Removing a sibling can shift the indices of the selection, CPUs and ports. **/
void EditorMachine::apply(const function<void()>& action, vector<size_t>& path)
{
    vector<CConfigurator *> before;
    for (int i = 0; i < sys0->editor_child_count(); ++i) before.push_back(sys0->editor_child(i));
    action();
    auto rebind = [&](size_t& index) {
        if (index == SIZE_MAX) return;
        auto *node = before.at(index);
        for (int i = 0; i < sys0->editor_child_count(); ++i)
            if (sys0->editor_child(i) == node) { index = i; return; }
        index = SIZE_MAX;
    };
    for (auto& slot : cpu_slots) rebind(slot);
    for (auto& port : serial) rebind(port);
    if (!path.empty() && path.front() < before.size()) rebind(path.front());
    if (path.empty() && (size_t)sys0->editor_child_count() == before.size() + 1)
        path.push_back(before.size());
}

static void add_drive(CConfigurator *controller, const vector<ConfigDriveSlot>& slots)
{
    const string title = string("Add drive to ") + controller->get_myName();
    const auto sel = show_disk_menu(title.c_str(), controller, slots, false, nullptr, nullptr, MENU_3RD_LEVEL);
    if (sel < slots.size()) edit_disk(title.c_str(), controller, slots, sel);
}

static void add_first_drive(const char *name, classid type)
{
    auto controller = new_device(sys0, name, registered_class(type).name);
    add_drive(controller.get(), disk_menu_slots(nullptr, type));
    attach_drive_controller(std::move(controller), type);
}

/** Validate the option ROM before attaching the card to the draft. **/
static bool add_hx(const vector<EditorField>& fields)
{
    const auto& slot = fields[0].value;
    const auto& rom = fields[1].value;
    const auto& slots = fields[0].choices;
    if (find(slots.begin(), slots.end(), slot) == slots.end() || sys0->find_direct_child(slot.c_str()))
        throw runtime_error("Choose a free TURBOchannel slot.");
    try { read_display_rom(c_hx, rom.c_str()); }
    catch (const runtime_error& error)
    {
        show_text("HX option ROM", error.what());
        return false;
    }
    auto card = new_device(sys0, slot, registered_class(c_hx).name);
    card->set_value(strdup("rom"), strdup(rom.c_str()));
    sys0->attach_child(std::move(card));
    return true;
}

/** Both ISA displays decode the same VGA ports on Jensen. **/
static bool jensen_has_vga()
{
    return sys0->find_child_myValue("number9_gxe") || sys0->find_child_myValue("cirrus");
}

/** ISA and EISA cards share the same slot names. **/
static vector<string> free_eisa_slots(const set<unsigned>& used)
{
    vector<string> slots;
    for (const auto& [bus, slot] : expansion_slots("eisa"))
        if (!used.count(slot)) slots.push_back("isa" + to_string(bus) + "." + to_string(slot));
    return slots;
}

/** Suggest vacant EISA positions without limiting logical ISA slot numbers. **/
static void jensen_video_slot(EditorField *field)
{
    const auto used = used_isa_slots(0);
    field->type = EditorField::Type::EditableChoice;
    field->choices = free_eisa_slots(used);
    if (field->choices.empty())
    {
        unsigned next = 1;
        while (used.count(next)) ++next;
        field->choices.push_back("isa0." + to_string(next));
    }
    field->value = field->choices.front();
}

static const vector<string> isa_cirrus_models = {"GD5428", "GD5401", "AVGA1"};

static bool add_jensen_video(classid id, const vector<EditorField>& fields)
{
    if (jensen_has_vga()) throw runtime_error("Jensen already has a VGA card.");
    const auto slot = config_slot_name(fields.front().value);
    const auto& rom = fields.back().value;
    if (const char *error = sys0->isa_card_config_error(nullptr, slot.c_str(), id, nullptr))
    {
        show_text("ISA slot", error);
        return false;
    }
    if (id == c_cirrus &&
        find(isa_cirrus_models.begin(), isa_cirrus_models.end(), fields[1].value) == isa_cirrus_models.end())
        throw runtime_error("Choose an ISA Cirrus model.");
    try { read_display_rom(id, rom.c_str()); }
    catch (const runtime_error& error)
    {
        show_text(config_class_label(id).model, error.what());
        return false;
    }
    auto card = new_device(sys0, slot, registered_class(id).name);
    if (id == c_cirrus) card->set_value(strdup("model"), strdup(fields[1].value.c_str()));
    card->set_value(strdup("rom"), strdup(rom.c_str()));
    sys0->attach_child(std::move(card));
    return true;
}

/** Recheck the shared ISA address before attaching an EISA card. **/
static unique_ptr<CConfigurator> new_eisa_card(classid id, const string& slot)
{
    const auto slots = free_eisa_slots(used_isa_slots(0));
    if (find(slots.begin(), slots.end(), slot) == slots.end())
        throw runtime_error("Choose a free EISA slot.");
    return new_device(sys0, slot, registered_class(id).name);
}

static bool add_aha1742(const vector<EditorField>& fields)
{
    const auto& floppy = fields[1].value;
    const auto choices = aha_floppy_choices(sys0);
    if (find(choices.begin(), choices.end(), floppy) == choices.end())
        throw runtime_error("Choose an unused floppy port range or disable the floppy controller.");

    auto card = new_eisa_card(c_aha1742, fields[0].value);
    if (floppy != "primary") card->set_value(strdup("floppy"), strdup(floppy.c_str()));
    sys0->attach_child(std::move(card));
    return true;
}

static bool add_ethernet(unique_ptr<CConfigurator> card, const string& mac)
{
    if (!mac.empty() && !valid_network_mac(mac.c_str())) return false;

    card->set_value(strdup("type"), strdup("disconnect"));
    if (!mac.empty()) card->set_value(strdup("mac"), strdup(mac.c_str()));
    sys0->attach_child(std::move(card));
    return true;
}

static bool add_de422(const vector<EditorField>& fields)
{
    return add_ethernet(new_eisa_card(c_de422, fields[0].value), fields[1].value);
}

/** Only Pelican and Sandpiper accept an onboard Ethernet configuration. **/
static bool can_add_lance()
{
    const auto board = registered_class(sys0->get_myValue()).id;
    return (board == c_pelican || board == c_sandpiper) &&
        !sys0->find_direct_child("onboard.net0") && !sys0->find_child_myValue("lance");
}

static bool add_lance(const vector<EditorField>& fields)
{
    if (!can_add_lance()) throw runtime_error("Onboard Ethernet is unavailable or already configured.");
    return add_ethernet(new_device(sys0, "onboard.net0", "lance"), fields[0].value);
}

static void offer_eisa_cards(vector<EditorDevice>& items)
{
    const FormEntry_t position{"EISA slot", nullptr, nullptr, "Only vacant EISA slots are listed.", nullptr};
    EditorField slot, floppy;
    slot.choices = free_eisa_slots(used_isa_slots(0));
    if (slot.choices.empty()) return;
    slot.type = EditorField::Type::Choice;
    slot.value = slot.choices.front();

    floppy.choices = aha_floppy_choices(sys0);
    if (!floppy.choices.empty())
    {
        floppy.type = EditorField::Type::Choice;
        floppy.value = floppy.choices.front() == "primary" ? "primary" : "disabled";
        items.push_back({config_class_label(c_aha1742).model, "Select the new adapter in the tree to add SCSI drives.", {
            position,
            {"Floppy controller", nullptr, "floppy", "Disabling the floppy controller identifies the card as an AHA-1740A.", nullptr}
        }, {slot, floppy}, add_aha1742});
    }
    items.push_back({config_class_label(c_de422).model, "The card starts disconnected. Use Edit to choose a host connection.", {
        position,
        {"MAC address", "", "mac", "Leave blank to use the address assigned to this slot.", nullptr}
    }, {slot, {}}, add_de422});
}

/** Ruby has one fixed XMI position for the optional KDM70. **/
static const char *free_kdm70_slot()
{
    const auto board = registered_class(sys0->get_myValue()).id;
    for (const auto& slot : config_slot_ranges(board))
        if (slot.kind == SLOT_FIXED && slot.device == c_kdm70 &&
            !sys0->find_direct_child(slot.fixed_name) && !sys0->find_child_myValue("kdm70"))
            return slot.fixed_name;
    return nullptr;
}

/** Clipper already exposes both UARTs in the hardware tree. **/
static vector<string> free_serial_ports(set<unsigned>& used_tcp)
{
    vector<string> ports;
    switch (registered_class(sys0->get_myValue()).id)
    {
    case c_jensen: ports = {"serial0", "serial1"}; break;
    case c_pelican: ports = {"onboard.scc0.b"}; break;
    case c_sandpiper:
    case c_flamingo: ports = {"onboard.scc0.b", "onboard.scc1.b"}; break;
    case c_ruby: ports = {"onboard.scc0.a"}; break;
    default: return {};
    }

    for (auto *node : sys0->find_children_myValue("serial"))
    {
        auto slot = find_if(ports.begin(), ports.end(), [node](const string& name) {
            return !strcasecmp(name.c_str(), node->get_myName());
        });
        if (slot == ports.end() || node->editor_child_count()) return {};
        const auto number = slot - ports.begin();
        slot->clear();
        try
        {
            if (node->get_bool_value("disabled") || node->get_bool_value("null_attach")) continue;
            vector<string> addresses;
            string error;
            if (!serial_parse_listen_addresses(node->get_text_value("listen_address", ""), addresses, error))
                return {};
            for (const auto& address : addresses)
                if (address == "127.0.0.1" || address == "0.0.0.0")
                    used_tcp.insert((unsigned)node->get_num_value("port", false, 8000 + number));
        }
        catch (const CConfigurationException&) { return {}; }
    }
    ports.erase(remove_if(ports.begin(), ports.end(), [](const string& name) {
        return name.empty() || sys0->find_direct_child(name.c_str());
    }), ports.end());
    return ports;
}

static bool add_serial_port(const vector<EditorField>& fields)
{
    const auto& name = fields[0].value;
    const auto& port = fields[1].value;
    set<unsigned> used;
    const auto ports = free_serial_ports(used);
    if (find(ports.begin(), ports.end(), name) == ports.end())
        throw runtime_error("Choose an unconfigured onboard serial port.");

    const auto number = strtoul(port.c_str(), nullptr, 10);
    if (port.find_first_not_of("0123456789") != string::npos || !number || number > USHRT_MAX)
    {
        show_text("Invalid TCP port", "Enter a decimal port number from 1 to 65535.");
        return false;
    }
    if (used.count((unsigned)number))
    {
        show_text("TCP port in use", "Another serial port on this machine already listens on this TCP port.");
        return false;
    }

    auto serial = new_device(sys0, name, "serial");
    serial->set_value(strdup("port"), strdup(port.c_str()));
    serial->set_value(strdup("listen_address"), strdup("127.0.0.1"));
    sys0->attach_child(std::move(serial));
    return true;
}

static void offer_serial_ports(vector<EditorDevice>& items, classid board)
{
    EditorField slot, tcp;
    set<unsigned> used;
    slot.choices = free_serial_ports(used);
    if (slot.choices.empty()) return;
    slot.type = EditorField::Type::Choice;
    slot.value = slot.choices.front();
    unsigned number = 21264;
    while (used.count(number)) ++number;
    validation_serial_port(&tcp);
    tcp.value = to_string(number);

    const char *help = board == c_jensen ? "serial0 is COM1. serial1 is COM2." :
        board == c_ruby ? "SCC0-A is the console terminal." :
        board == c_pelican ? "SCC0-B is the communications port." :
        "SCC0-B is the communications port. SCC1-B is the printer and console port.";
    items.push_back({config_class_label(c_serial).model, "Listen on 127.0.0.1. Use Advanced to change the connection settings.", {
        {"Onboard port", nullptr, nullptr, help, nullptr},
        {"TCP port", nullptr, "port", "Choose a local TCP port from 1 to 65535.", validation_serial_port}
    }, {slot, tcp}, add_serial_port});
}

/** Offer vacant drive positions in controller order. **/
static void offer_drives(vector<EditorDevice>& items, classid board)
{
    struct Position
    {
        CConfigurator *controller;
        const char *name;
        classid type;
        ConfigDriveSlot slot;
    };
    vector<Position> disks, cdroms, floppies;
    auto add = [&](CConfigurator *controller, const char *name, classid type) {
        if (type == c_sym53c895 || (controller && controller->editor_child_count() >= CFG_MAX_CHILDREN)) return;
        for (const auto& slot : disk_menu_slots(controller, type, true))
        {
            Position position{controller, name, type, slot};
            if (type == c_floppy) floppies.push_back(position);
            else
            {
                disks.push_back(position);
                if (type != c_kdm70) cdroms.push_back(position);
            }
        }
    };

    bool floppy = false;
    for (int i = 0; i < sys0->editor_child_count(); ++i)
    {
        auto *child = sys0->editor_child(i);
        const auto type = registered_class(child->get_myValue()).id;
        if (is_fdc0(child->get_myName())) floppy = true;
        if (type != c_floppy || board == c_clipper)
            add(child, child->get_myName(), type);
        if (type == c_aha1742)
        {
            auto *fdc = child->find_direct_child("fdc0");
            if (fdc && registered_class(fdc->get_myValue()).id == c_floppy)
                add(fdc, fdc->get_myName(), c_floppy);
        }
    }

    if (sys0->editor_child_count() < CFG_MAX_CHILDREN)
    {
        if (board == c_clipper)
        {
            if (!get_pcislot(PCI_SLOT_IDE) && !sys0->find_child_myValue("ali_ide"))
                add(nullptr, PCI_SLOT_IDE, c_ali_ide);
            if (!floppy) add(nullptr, "fdc0", c_floppy);
        }
        if (!sys0->find_direct_child("scsi0") && !sys0->find_child_myValue("tcds"))
            add(nullptr, "scsi0", c_tcds);
        if (const char *slot = free_kdm70_slot()) add(nullptr, slot, c_kdm70);
    }

    auto offer = [&](const char *label, const char *help, vector<Position>& positions, bool cdrom = false) {
        if (positions.empty()) return;
        EditorField field;
        field.type = EditorField::Type::Choice;
        for (const auto& pos : positions)
        {
            string where = pos.name;
            if (pos.controller && pos.controller->get_myParent() != sys0)
                where = string(pos.controller->get_myParent()->get_myName()) + " / " + where;
            field.choices.push_back(pos.slot.label + " on " + where + ": " + config_class_label(pos.type).model);
        }
        field.value = field.choices.front();
        items.push_back({label, help, {
            {"Position", nullptr, nullptr, "Choose a free position on a compatible controller.", nullptr}
        }, {field}, [positions = std::move(positions), cdrom](const vector<EditorField>& fields) {
            const auto& choices = fields.front().choices;
            const auto choice = find(choices.begin(), choices.end(), fields.front().value);
            if (choice == choices.end()) throw runtime_error("Choose a free drive position.");
            const auto& pos = positions.at(choice - choices.begin());
            const string title = string("Add drive to ") + pos.name;
            edit_onboard_drive(title.c_str(), pos.controller, pos.name, pos.type, {pos.slot}, 0, cdrom);
            return true;
        }});
    };
    offer("Hard disk", "Use an image file, a host device or a RAM disk.", disks);
    offer("CD-ROM drive", "Use an image file or a host drive, or start empty.", cdroms, true);
    offer("Floppy drive", "Use a floppy image or start with an empty drive.", floppies);
}

static void offer_system_devices(vector<EditorDevice>& items, classid board)
{
    auto offer = [&](const char *label, const char *help, function<void()> action) {
        items.push_back({label, help, {}, {}, [action](const auto&) { action(); return true; }});
    };
    vector<string> slots;
    for (const auto& [bus, slot] : expansion_slots("tc"))
    {
        const string name = "tc" + to_string(slot);
        if (!sys0->find_direct_child(name.c_str())) slots.push_back(name);
    }
    if (!slots.empty())
    {
        EditorDevice hx{config_class_label(c_hx).model, "Enable multihead graphics when using more than one display.", {
            {"TURBOchannel slot", nullptr, nullptr, "Only vacant TURBOchannel slots are listed.", nullptr},
            {"ROM file", "pmagb-ba-rom.img", "rom", "Select a 128 KiB DEC PMAGB-BA option ROM.", validation_file}
        }, {}, add_hx};
        for (const auto& entry : hx.entries) hx.fields.push_back(prepare_editor_field(entry, nullptr));
        hx.fields[0].type = EditorField::Type::Choice;
        hx.fields[0].value = slots.front();
        hx.fields[0].choices = std::move(slots);
        items.push_back(std::move(hx));
    }
    if (board == c_jensen && !jensen_has_vga())
    {
        for (auto id : {c_number9_gxe, c_cirrus})
        {
            EditorDevice card{config_class_label(id).model, "Jensen supports one ISA VGA card.", {
                {"ISA slot", nullptr, nullptr, "Choose a vacant slot or enter a logical slot such as isa0.1.", jensen_video_slot}
            }, {}, [id](const auto& fields) { return add_jensen_video(id, fields); }};
            if (id == c_cirrus)
                card.entries.push_back({"Model", "GD5428", "model", "Select the ISA graphics chip.",
                                        nullptr, &isa_cirrus_models});
            card.entries.push_back({"ROM file", "vgabios.bin", "rom", id == c_cirrus ?
                "Select the video BIOS for this Cirrus model." : "Select the Number Nine GXE option ROM.", validation_file});
            for (const auto& entry : card.entries) card.fields.push_back(prepare_editor_field(entry, nullptr));
            items.push_back(std::move(card));
        }
    }
    if (board == c_jensen) offer_eisa_cards(items);
    if (!find_first_free_pcislot().empty())
        for (const auto& card : pci_card_editors)
            offer(config_class_label(card.id).model, card.description, [card] {
                if (check_pci_slots())
                    card.settings(config_class_label(card.id).model, nullptr);
            });
    auto *bridge = get_pcislot(PCI_SLOT_ALI);
    const auto *isa = config_slot(board, "isa", 0, 0);
    if (isa && isa->kind == SLOT_LOGICAL &&
        (board != c_clipper || (bridge && registered_class(bridge->get_myValue()).id == c_ali)))
        for (const auto& card : isa_card_editors)
            offer(card.label, "Add a card at a free logical ISA position.", [card, board] {
                if (board != c_clipper || check_pci_slots({{PCI_SLOT_ALI, c_ali}})) edit_isa_card(nullptr, card);
            });

    if (board == c_clipper && !bridge)
        offer("ALi bridge", "Configure the ISA bridge.", [] { edit_ali("ALi bridge"); });

    if (free_kdm70_slot())
        offer(config_class_label(c_kdm70).model, "Install at xmi0.4. Select the controller to add disks to units 0 and 1.", [] {
            const char *slot = free_kdm70_slot();
            if (!slot) throw runtime_error("The KDM70 slot is no longer available.");
            sys0->attach_child(new_device(sys0, slot, "kdm70"));
        });

    if (can_add_lance())
        items.push_back({config_class_label(c_lance).model, "Onboard Ethernet starts disconnected. Use Edit to choose a host connection.", {
            {"MAC address", "", "mac", "Leave blank to use the board's default address.", nullptr}
        }, {{}}, add_lance});

    offer_serial_ports(items, board);
}

static function<void()> system_add_action(classid board)
{
    if (!editor_ui->choose_device) return {};
    vector<EditorDevice> items;
    offer_drives(items, board);
    if (sys0->editor_child_count() < CFG_MAX_CHILDREN) offer_system_devices(items, board);
    if (items.empty()) return {};
    return [items = std::move(items)]() mutable { editor_ui->choose_device(items); };
}

/** Exclude the fixed devices that share the PCI bus with add-in cards. **/
static bool removable_card(classid board, const classinfo& type, const char *name)
{
    if (is_isa_card(type, name) || type.id == c_hx) return true;
    unsigned bus, slot;
    if (!type.is_pci() || strncasecmp(name, "pci", 3) || !parse_bus_slot(name + 3, bus, slot)) return false;
    const auto *position = config_slot(board, "pci", bus, slot);
    return position && position->kind == SLOT_EXPANSION;
}

/** Resolve a configured device by its full path, excluding display groups. **/
EditorActions EditorMachine::actions(const vector<size_t>& path, bool root) const
{
    if (path.empty() && !root) return {};
    const auto board = registered_class(sys0->get_myValue()).id;
    if (!config_board_limits(board).max_cpus) return {};
    // The implicit IDE row follows the configured children until its first edit.
    if (board == c_clipper && path.size() == 1 && path.front() == (size_t)sys0->editor_child_count())
    {
        if (path.front() >= CFG_MAX_CHILDREN || get_pcislot(PCI_SLOT_IDE) || sys0->find_child_myValue("ali_ide"))
            return {};
        return {[] { edit_ide_settings(PCI_SLOT_IDE, nullptr); }, {}, [] { add_first_drive(PCI_SLOT_IDE, c_ali_ide); }};
    }
    auto *node = sys0;
    string title = root ? sys0->get_myName() : "";
    for (size_t index : path)
    {
        if (index >= (size_t)node->editor_child_count()) return {};
        node = node->editor_child((int)index);
        if (!title.empty()) title += " / ";
        title += node->get_myName();
    }

    EditorActions result;
    const auto& type = registered_class(node->get_myValue());
    if (type.is_disk())
    {
        auto *controller = node->get_myParent();
        const auto id = registered_class(controller->get_myValue()).id;
        if (path.size() != 2 && !(path.size() == 3 && id == c_floppy &&
            registered_class(controller->get_myParent()->get_myValue()).id == c_aha1742)) return {};
        auto slots = config_drive_slots(board, id);
        if (!config_drive_slot(slots, id, node->get_myName())) return {};
        result.edit = [=] {
            const auto positions = disk_menu_slots(controller, id);
            for (size_t i = 0; i < positions.size(); ++i)
                if (disk_in_slot(controller, positions[i]) == node)
                    return edit_disk(title.c_str(), controller, positions, i);
        };
    }
    else if (path.size() == 1)
    {
        if (type.id == c_ali_ide)
            result.edit = [=] { edit_ide_settings(title.c_str(), node); };
        else if (type.id == c_ali)
            result.edit = [=] { edit_ali(title.c_str()); };
        else if (type.is_display() && (!type.is_pci() || is_isa_card(type, node->get_myName())))
            result.edit = [=] { edit_display_rom(title.c_str(), node); };
        else if (type.id == c_lance || type.id == c_de422)
            result.edit = [=] { edit_network(title.c_str(), node); };
        else if (const auto *card = pci_card_editor(node))
            result.edit = [=] { card->settings(title.c_str(), node); };
        else
            for (const auto& editor : isa_card_editors)
                if (editor.id == type.id)
                    result.edit = [=] { edit_isa_card(node, editor); };
    }
    if (type.id != c_none && type.id != c_ev6v && ((type.known_values && *type.known_values) || node->editor_value_count()))
    {
        vector<string> keys;
        if (root) keys = system_keys;
        else if (type.id == c_serial) keys = serial_keys;
        else if (type.is_disk() && registered_class(node->get_myParent()->get_myValue()).id == c_kdm70)
            keys.emplace_back("cdrom");
        else if (CConfigurator::is_cpu_class(node->get_myValue()))
        {
            // The shared processor form is based on cpu0. Other CPUs can override it.
            if (!cpu_slots.empty() && path.front() == cpu_slots.front()) keys = cpu_keys;
#ifdef ES40_JIT
            keys.emplace_back("palcode.vms.nohle");
#endif
        }
        result.advanced = advanced_form(node, keys);
    }
    if (root) result.add = system_add_action(board);
    else if (node->editor_child_count() < CFG_MAX_CHILDREN &&
             ((path.size() == 1 && (type.id != c_floppy || board == c_clipper)) ||
              (path.size() == 2 && type.id == c_floppy &&
               registered_class(node->get_myParent()->get_myValue()).id == c_aha1742)))
    {
        const auto slots = disk_menu_slots(node, type.id, true);
        if (!slots.empty()) result.add = [=] { add_drive(node, slots); };
    }
    if (type.is_disk() || (path.size() == 1 && removable_card(board, type, node->get_myName())))
        result.remove = [node, title] {
            if (!confirm_removal(title + "=" + node->get_myValue(), node->editor_child_count() != 0)) return false;
            remove_device(node);
            return true;
        };
    return {checked_action(node, result.edit), checked_action(node, result.advanced),
            checked_action(node, result.add), result.remove};
}

static bool edit_machine()
{
    EditorMachine machine;
    return edit_settings(nullptr, &machine, system_form());
}

static bool main_menu()
{
    // Editor documents populate sys0 without initializing the emulated hardware.
    const bool clipper = !strcasecmp(sys0->get_myValue(), "clipper");
    const bool pelican = !strcasecmp(sys0->get_myValue(), "pelican");
    string gui_help = "Select 'null' for headless graphics without a window.";
    if (!clipper && !pelican)
        gui_help += "\nUse Advanced values for board and device settings.";

    vector<MenuEntry_t> entry = {{"Edit GUI settings", gui_help.c_str(), edit_gui}};
    if (clipper)
    {
        entry.insert(entry.end(), {
            {"Edit System settings", "Configure firmware, memory, time and multihead graphics.", edit_system},
            {"Edit CPU settings", "", edit_ev68cb},
            {"Edit ALI 1543 settings", "", edit_ali},
            {"Edit PCI devices", "", edit_pci},
            {"Edit ISA devices", "", edit_isa},
            {"Edit Serial devices", "", edit_serial},
            {"Edit Floppy devices", "", edit_floppy},
            {"Edit IDE devices", "", edit_ide},
            {"Remove components",
             "Remove system components from the configuration.\n"
             "You can not remove the entries for sys0 or cpu0.",
             remove_component}});
    }
    else if (pelican)
    {
        entry.insert(entry.end(), {
            {"Edit System settings", "Configure DEC 3000-300 firmware, SIMM pairs and W2 console.", edit_system},
            {"Edit CPU settings", "Configure the single DECchip 21064 (EV4).", edit_pelican_cpu},
            {"Edit SCSI devices", "Configure drives on the onboard TCDS. Target 7 is reserved for the host.", edit_pelican_scsi}});
    }

    if (registered_class(sys0->get_myValue()).is_system())
        entry.push_back({"Board limits", "Review processors, memory and configured displays.", show_board_limits});
    entry.push_back({"Advanced values", "Edit known settings or inspect other values in existing blocks.", edit_advanced});
    return show_menu("Main menu", entry.data(), entry.size(), MENU_1ST_LEVEL) == MENU_SEL_EXIT;
}

enum OverwriteChoice
{
    OVERWRITE_BACK, // return to the main menu
    OVERWRITE_YES,  // write the file
    OVERWRITE_QUIT  // leave without writing
};

static OverwriteChoice confirm_overwrite(const char *filename)
{
    string title = string(filename) + " exists. Overwrite?";
    MenuEntry_t entry[] = {
        {"No", "Return to the editor without writing the file.", NULL},
        {"Yes", "Replace the existing file with this configuration.\n"
                "Comments and untouched settings are kept.\n"
                "The previous file is backed up as <filename>.bak.",
         NULL},
        {"Quit without saving", "Leave the program without writing the file.", NULL}};

    switch (show_menu(title.c_str(), entry, std::size(entry), MENU_2ND_LEVEL))
    {
    case 1:
        return OVERWRITE_YES;
    case 2:
        return OVERWRITE_QUIT;
    default: // "No", or F2
        return OVERWRITE_BACK;
    }
}

static bool input_changed(const ConfigFileSnapshot& input, const ConfigFileSnapshot& destination)
{
    if (same_file(input.path, destination.path))
        return !destination.exists || destination.text != input.text;
    // The original filename may now point to another file.
    return same_file(input.requested_path, destination.requested_path);
}

enum class SaveResult { Back, Quit, Saved };

static SaveResult save_configuration(const ConfigFileSnapshot& input, const char *filename)
{
    string text;
    if (!validate_configuration(text)) return SaveResult::Back;
    if (!strcmp(filename, "-"))
    {
        write_configuration(input, nullptr, text);
        return SaveResult::Saved;
    }

    try
    {
        // A new draft must still target the originally missing file.
        if (!input.exists)
        {
            save_config_file(input, text);
            return SaveResult::Saved;
        }

        const auto destination = read_config_file(filename, true);
        const bool stale_input = input_changed(input, destination);
        if (destination.exists)
        {
            const auto choice = confirm_overwrite(filename);
            if (choice == OVERWRITE_BACK) return SaveResult::Back;
            if (choice == OVERWRITE_QUIT) return SaveResult::Quit;
        }

        if (stale_input)
            throw runtime_error("Configuration changed on disk; reload it before saving: " + destination.path.string());

        write_configuration(input, &destination, text);
        return SaveResult::Saved;
    }
    catch (const std::exception& e)
    {
        show_text(input.exists ? "Cannot save configuration" : "Cannot save new configuration", e.what());
        return SaveResult::Back;
    }
}

int run_config_editor(int argc, char **argv, EditorUI& ui)
{
    editor_ui = &ui;
    configuration_document.reset();
    const bool implicit_input = argc < 2 || argv[1][0] == '\0';
    const char *in_filename = implicit_input ? "es40.cfg" : argv[1];
    if (!strcmp(in_filename, "-h") || !strcmp(in_filename, "-?") || !strcmp(in_filename, "--help"))
    {
        printf("Usage: %s [input-filename] [output-filename]\n"
               "Without input-filename, es40.cfg in the current directory is read if present.\n"
               "output-filename defaults to the input file, or es40.cfg for a new configuration.\n",
               argv[0]);
        return 0;
    }

    ConfigFileSnapshot input;
    try
    {
        // Only an absent implicit es40.cfg starts a new draft. A sharing
        // violation or any other read error must stop before the editor opens.
        input = read_config_file(in_filename, implicit_input);
        initialize_configuration(input);
    }
    catch (CException &e)
    {
        fprintf(stderr, "Failure reading %s: %s\n", in_filename, e.displayText().c_str());
        return 1;
    }
    catch (const std::exception& e)
    {
        fprintf(stderr, "Failure reading %s: %s\n", in_filename, e.what());
        return 1;
    }
    sys0 = theConfig->find_direct_child("sys0");
    if (sys0 == nullptr)
    {
        fprintf(stderr, "No 'sys0' in the configuration.\n");
        delete theConfig; theConfig = nullptr;
        return 1;
    }

    const char *out_filename = argc >= 3 ? argv[2] : in_filename;
    if (out_filename[0] == '\0')
    {
        fprintf(stderr, "Output filename is empty.\n");
        delete theConfig; theConfig = sys0 = nullptr;
        return 1;
    }

    bool initialized = false;
    int result = 0;
    try
    {
        configuration_directory = !strcmp(out_filename, "-") ? filesystem::current_path() :
            filesystem::absolute(out_filename).lexically_normal().parent_path();
        if (input.exists)
            configuration_document->migrate_legacy_sys0(input);
        else if (argc >= 3 && strcmp(out_filename, "-"))
        {
            // An empty input argument can specify a separate output path.
            input = read_config_file(out_filename, true);
            if (input.exists)
                throw runtime_error("A new draft cannot replace the existing file " + input.path.string());
        }
        initialized = true;
        ui.initialize();
        ui.banner();

        while (ui.machine ? edit_machine() : main_menu())
            if (save_configuration(input, out_filename) != SaveResult::Back) break;
    }
    catch (const EditorClosed&) {}
    catch (CException &e)
    {
        if (initialized) { ui.shutdown(); initialized = false; }
        fprintf(stderr, "Failure: %s\n", e.displayText().c_str());
        result = 1;
    }
    catch (const std::exception& e)
    {
        if (initialized) { ui.shutdown(); initialized = false; }
        fprintf(stderr, "Failure: %s\n", e.what());
        result = 1;
    }

    if (initialized) ui.shutdown();
    delete theConfig; theConfig = sys0 = nullptr;
    editor_ui = nullptr;
    return result;
}
