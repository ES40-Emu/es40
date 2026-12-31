/* ES40 emulator -- Source-preserving configuration documents.
 * Copyright (C) 2026 by the ES40 Emulator Project
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS AND CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include "StdAfx.h"
#include "ConfigDocument.h"
#include "Configurator.h"
#include "ISASlot.h"
#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
struct ConfigDocumentToken
{
    size_t begin = 0, end = 0;
    char kind = 0;
    std::string value;
};
struct ConfigDocumentEntry
{
    ConfigDocumentToken name, value;
    size_t end = 0, close = 0;
    bool block = false;
    CConfigurator *original = nullptr;
    std::vector<ConfigDocumentEntry> entries;
};
struct ConfigDocumentPatch { size_t begin, end; std::string text; };

static size_t content_start(const std::string& text)
{
    return text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
}

static bool bare(const std::string& value)
{
    return !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char c)
        { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '.'; });
}
#ifdef CONFIGURATION_ONLY
static std::string encode_value(const std::string& value)
{
    std::string result = "\"";
    for (char c : value)
    {
        if (c == '\r' || c == '\n' || c == '\0')
            throw std::runtime_error("Configuration values cannot contain line breaks or NUL bytes");
        result += c;
        if (c == '"') result += c;
    }
    return result + "\"";
}
// Only new settings need a quoting decision. Existing values keep their original style.
static bool plain_setting(const char *value)
{
    if (!strcasecmp(value, "true") || !strcasecmp(value, "false") ||
        !strcasecmp(value, "yes") || !strcasecmp(value, "no")) return true;

    // get_num_value accepts decimal numbers and compound sizes such as 2G512M.
    if (!*value) return false;
    while (*value)
    {
        const size_t digits = std::strspn(value, "0123456789");
        if (!digits) return false;
        value += digits;
        if (!*value) break;
        if (!std::strchr("KkMmGgTt", *value)) return false;
        ++value;
    }
    return true;
}
static std::string replacement(const ConfigDocumentToken& old, const std::string& value, const std::string& source)
{
    return source[old.begin] != '"' && bare(value) ? value : encode_value(value);
}
#endif // CONFIGURATION_ONLY

class ConfigDocumentParser
{
    const std::string& source;
    size_t pos = 0;
    bool line_has_content = false;
    ConfigDocumentToken token;
    [[noreturn]] void fail(size_t offset) const
    {
        size_t line = 1;
        for (size_t i = 0; i < offset; ++i)
        {
            if (source[i] == '\r')
            {
                ++line;
                if (i + 1 < offset && source[i + 1] == '\n') ++i;
            }
            else if (source[i] == '\n') ++line;
        }
        throw std::runtime_error("Invalid configuration syntax near line " + std::to_string(line));
    }
    [[noreturn]] void fail() const
    { fail(token.begin); }
    ConfigDocumentToken next()
    {
        for (;;)
        {
            if (pos == source.size()) return {pos, pos, 0, {}};
            char c = source[pos];
            if (c == '\r' || c == '\n') { line_has_content = false; ++pos; continue; }
            if (c == ' ' || c == '\t' || c == '\f' || c == '\v') { ++pos; continue; }
            if ((c == ';' && !line_has_content) || source.compare(pos, 2, "//") == 0)
            {
                pos = source.find_first_of("\r\n", pos);
                if (pos == std::string::npos) pos = source.size();
                continue;
            }
            if (source.compare(pos, 2, "/*") == 0)
            {
                size_t end = source.find("*/", pos + 2);
                if (end == std::string::npos) fail(pos);
                if (std::any_of(source.begin() + pos, source.begin() + end,
                    [](char ch) { return ch == '\r' || ch == '\n'; })) line_has_content = false;
                pos = end + 2; continue;
            }
            break;
        }
        ConfigDocumentToken t; t.begin = pos;
        const char c = source[pos++];
        line_has_content = true;
        if (c == '=' || c == ';' || c == '{' || c == '}') t.kind = c;
        else if (c == '"')
        {
            t.kind = 'v';
            for (;;)
            {
                if (pos == source.size()) fail(t.begin);
                char ch = source[pos++];
                if (ch == '\r' || ch == '\n' || ch == '\0') fail(pos - 1);
                if (ch != '"') { t.value += ch; continue; }
                if (pos < source.size() && source[pos] == '"') { t.value += '"'; ++pos; }
                else break;
            }
        }
        else
        {
            t.kind = 'v'; t.value += c;
            while (pos < source.size() && bare(std::string(1, source[pos]))) t.value += source[pos++];
            if (!bare(t.value)) fail(t.begin);
        }
        t.end = pos;
        return t;
    }
    void advance() { token = next(); }
    void entries(ConfigDocumentEntry& parent, int depth)
    {
        if (depth > 64) fail();
        int values = 0, children = 0;
        while (token.kind && token.kind != '}')
        {
            ConfigDocumentEntry entry; entry.name = token;
            if (token.kind != 'v' || !bare(token.value) || source[token.begin] == '"') fail();
            advance(); if (token.kind != '=') fail();
            advance(); if (token.kind != 'v') fail();
            entry.value = token; advance();
            if (token.kind == '{')
            {
                if (++children > CFG_MAX_CHILDREN) fail();
                entry.block = true; advance(); entries(entry, depth + 1);
                if (token.kind != '}') fail();
                entry.close = token.begin; entry.end = token.end; advance();
                if (token.kind == ';') { entry.end = token.end; advance(); }
            }
            else
            {
                if (++values > CFG_MAX_VALUES || token.kind != ';') fail();
                entry.end = token.end; advance();
            }
            parent.entries.push_back(std::move(entry));
        }
    }
public:
    explicit ConfigDocumentParser(const std::string& text) : source(text), pos(content_start(text)) {}
    ConfigDocumentEntry parse()
    {
        ConfigDocumentEntry root; root.block = true; root.close = root.end = source.size();
        advance(); entries(root, 0); if (token.kind) fail(); return root;
    }
};

static constexpr struct { classid id; ConfigClassLabel label; } class_labels[] = {
    {c_clipper, {"AlphaServer ES40 (Clipper)", "System"}},
    {c_jensen, {"DECpc AXP 150 (Jensen)", "System"}},
    {c_pelican, {"DEC 3000 Model 300 (Pelican)", "System"}},
    {c_sandpiper, {"DEC 3000 Model 400/400S (Sandpiper)", "System"}},
    {c_flamingo, {"DEC 3000 Model 500/500S (Flamingo)", "System"}},
    {c_ruby, {"DEC 7000/10000 (Ruby)", "System"}},
    {c_ev68cb, {"Alpha 21264 (EV68CB)", "Processor"}},
    {c_ev4, {"DECchip 21064 (EV4)", "Processor"}},
    {c_ev6v, {"EV6V (KA7AA)", "Processor"}},
    {c_s3, {"S3 Trio64 VGA", "Display"}},
    {c_vga, {"Generic PCI VGA", "Display"}},
    {c_gloria, {"ELSA GLoria Synergy VGA", "Display"}},
    {c_radeon, {"ATI Radeon 7500 VGA", "Display"}},
    {c_powerstorm, {"Digital PowerStorm 300/350 VGA", "Display"}},
    {c_cirrus, {"Cirrus Logic / Acumos VGA", "Display"}},
    {c_number9_gxe, {"Number Nine GXE", "Display"}},
    {c_hx, {"HX (PMAGB-BA)", "Display"}},
    {c_ali_ide, {"ALi M1543C IDE", "Storage controller"}},
    {c_floppy, {"Floppy controller", "Storage controller"}},
    {c_sym53c810, {"Symbios 53C810 SCSI", "Storage controller"}},
    {c_sym53c895, {"Symbios 53C895 SCSI", "Storage controller"}},
    {c_lsi53c1020, {"LSI 53C1020 SCSI", "Storage controller"}},
    {c_aha1742, {"Adaptec AHA-1742A SCSI", "Storage controller"}},
    {c_tcds, {"TCDS SCSI", "Storage controller"}},
    {c_kdm70, {"KDM70 disk controller", "Storage controller"}},
    {c_file, {"Disk image", "Drive"}},
    {c_device, {"Host device", "Drive"}},
    {c_ramdisk, {"RAM disk", "Drive"}},
    {c_dec21143, {"DEC 21143 NIC", "Network"}},
    {c_de422, {"DEC DE422 Ethernet", "Network"}},
    {c_lance, {"LANCE Ethernet", "Network"}},
    {c_es1370, {"Ensoniq ES1370 Audio", "Audio"}},
    {c_es1371, {"Ensoniq ES1371 Audio", "Audio"}},
    {c_wss, {"Windows Sound System", "Audio"}},
    {c_mpu401, {"MPU-401 MIDI", "Audio"}},
    {c_serial, {"Serial port", "Serial"}},
    {c_ali, {"ALi M1543C bridge", "Chipset"}},
    {c_ali_usb, {"ALi M1543C USB", "Chipset"}},
    {c_ali_pmu, {"ALi M7101 power management", "Chipset"}},
    {c_gui_null, {"No display window", "GUI"}},
    {c_sdl, {"SDL", "GUI"}},
    {c_win32, {"Native Windows", "GUI"}},
    {c_x11, {"X11", "GUI"}},
};
static_assert(std::size(class_labels) == c_count - 1);

ConfigClassLabel config_class_label(int id)
{
    for (const auto& entry : class_labels)
        if (static_cast<int>(entry.id) == id) return entry.label;
    return {nullptr, "Unknown"};
}

std::string config_device_model(const char *name, const char *model)
{
    const auto id = registered_class(name).id;
    if (id == c_powerstorm) return std::string("Digital PowerStorm ") + (model ? model : "300") + " VGA";
    if (id == c_cirrus) return std::string("Cirrus / Acumos ") + (model ? model : "GD5430") + " VGA";
    const char *label = config_class_label(id).model;
    return label ? label : (name ? name : "");
}

static ConfigDeviceInfo configured_device(const ConfigDocumentEntry& entry)
{
    ConfigDeviceInfo device;
    device.name = entry.name.value;
    device.class_name = entry.value.value;
    const char *model = nullptr;
    for (const auto& child : entry.entries)
    {
        if (!child.block)
        {
            if (!model && !strcasecmp(child.name.value.c_str(), "model")) model = child.value.value.c_str();
            device.values.emplace_back(child.name.value, child.value.value);
            continue;
        }
        auto next = configured_device(child);
        for (const auto& sibling : device.children)
            if (!strcasecmp(sibling.name.c_str(), next.name.c_str()))
                ++next.occurrence;
        device.children.push_back(std::move(next));
    }
    device.model = config_device_model(device.class_name.c_str(), model);
    device.category = config_class_label(registered_class(device.class_name.c_str()).id).category;
    return device;
}

static int pelican_memory(const char *pairs)
{
    std::istringstream input(pairs);
    int total = 0, previous = 64;
    for (int slot = 0; slot < 4; ++slot)
    {
        int mib;
        if (!(input >> mib) || (mib != 16 && mib != 64) || mib > previous) return 0;
        total += mib;
        previous = mib;
        input >> std::ws;
        if (input.eof()) return total;
        if (input.get() != ',') return 0;
    }
    return 0;
}

static std::string board_memory(const ConfigDeviceInfo& system, const ConfigBoardLimits& limits)
{
    const char *bits = nullptr, *pairs = nullptr;
    for (const auto& setting : system.values)
    {
        if (!bits && !strcasecmp(setting.first.c_str(), "memory.bits")) bits = setting.second.c_str();
        if (!pairs && !strcasecmp(setting.first.c_str(), "memory.pairs")) pairs = setting.second.c_str();
    }
    if (pairs && registered_class(system.class_name.c_str()).id == c_pelican)
    {
        if (bits) return "Choose either memory.pairs or memory.bits";
        const int mib = pelican_memory(pairs);
        return mib ? std::to_string(mib) + " MiB (SIMM pairs)" : "Invalid SIMM pairs";
    }
    const int value = limits.memory_bits(bits);
    if (!value) return "Invalid memory.bits";
    return std::to_string(1 << (value - 20)) + (bits ? " MiB" : " MiB (default)");
}

static const char *inspect_slot(classid board, const std::string& name, ConfigDeviceInfo& device)
{
    const auto& type = registered_class(device.class_name.c_str());
    for (const auto& range : config_slot_ranges(board))
    {
        if (range.kind != SLOT_FIXED) continue;
        if (type.id != range.device && name != range.fixed_name) continue;
        device.placement = range.bus_type == "xmi" ? "Fixed XMI slot" : "Fixed onboard device";
        if (name != range.fixed_name) return "Device belongs in a different fixed position";
        if (type.id != range.device) return "Position reserved for another device";
        return nullptr;
    }
    if (type.id == c_ali || type.id == c_ali_ide || type.id == c_ali_pmu ||
        type.id == c_ali_usb || type.id == c_kdm70)
        return "Position unavailable on this board";

    const bool lance = board == c_pelican || board == c_sandpiper;
    const struct { const char *name; classid id; bool available; } onboard[] = {
        {"scsi0", c_tcds, lance || board == c_flamingo}, {"onboard.net0", c_lance, lance}
    };
    for (const auto& position : onboard)
    {
        if (type.id != position.id && name != position.name) continue;
        device.placement = "Fixed onboard device";
        if (!position.available) return "Position unavailable on this board";
        if (name != position.name) return "Device belongs in a different fixed position";
        if (type.id != position.id) return "Position reserved for another device";
        return nullptr;
    }

    unsigned bus, slot;
    const bool isa = is_isa_card(type, name.c_str());
    if (isa || !name.compare(0, 3, "isa"))
    {
        const bool eisa = type.id == c_aha1742 || type.id == c_de422;
        device.placement = eisa ? "EISA card" : "Logical ISA slot";
        if (!isa) return "An ISA slot requires an ISA card";
        if (!parse_isa_slot(name, bus, slot) || !config_slot(board, "isa", bus, slot))
            return "Requires a logical slot on ISA bus 0";
        if (eisa && !config_slot(board, "eisa", bus, slot)) return "Requires Jensen EISA slot 1-15";
        if (type.id != c_cirrus) return nullptr;
        for (const auto& setting : device.values)
        {
            if (strcasecmp(setting.first.c_str(), "model")) continue;
            const char *model = setting.second.c_str();
            if (!strcasecmp(model, "GD5401") || !strcasecmp(model, "GD5428") || !strcasecmp(model, "AVGA1"))
                return nullptr;
            break;
        }
        return "ISA Cirrus requires GD5401, GD5428 or AVGA1";
    }
    if (type.is_pci() || !name.compare(0, 3, "pci"))
    {
        device.placement = "PCI add-in card";
        if (!type.is_pci()) return "A PCI slot requires a PCI card";
        const auto *position = !name.compare(0, 3, "pci") && parse_bus_slot(std::string_view(name).substr(3), bus, slot)
            ? config_slot(board, "pci", bus, slot) : nullptr;
        if (!position || position->kind != SLOT_EXPANSION)
            return "Outside the PCI add-in slots on this board";
    }
    if (type.id == c_hx || !name.compare(0, 2, "tc"))
    {
        device.placement = "TURBOchannel option";
        if (type.id != c_hx) return "TURBOchannel requires an HX card";
        if (name.size() != 3 || name.compare(0, 2, "tc") || name[2] < '0' || name[2] > '9' ||
            !config_slot(board, "tc", 0, name[2] - '0'))
            return "No such TURBOchannel option slot on this board";
    }
    if (!name.compare(0, 3, "xmi")) return "Only Ruby xmi0.4 accepts a KDM70";
    return nullptr;
}

static void inspect_drives(classid board, ConfigDeviceInfo& controller)
{
    const auto id = registered_class(controller.class_name.c_str()).id;
    auto slots = config_drive_slots(board, id);
    if (slots.empty()) return;
    ConfigDeviceInfo *floppy = nullptr;
    for (size_t i = 0; i < controller.children.size(); ++i)
    {
        auto& drive = controller.children[i];
        const auto& type = registered_class(drive.class_name.c_str());
        if (id == c_aha1742 && type.id == c_floppy && !strcasecmp(drive.name.c_str(), "fdc0"))
        {
            for (const auto& setting : controller.values)
                if (!strcasecmp(setting.first.c_str(), "floppy"))
                {
                    if (!strcasecmp(setting.second.c_str(), "disabled"))
                        drive.slot_error = "AHA-1742A floppy controller is disabled";
                    break;
                }
            if (floppy) floppy->slot_error = drive.slot_error = "Only one fdc0 is allowed";
            floppy = &drive;
            inspect_drives(board, drive);
            continue;
        }
        auto *slot = config_drive_slot(slots, id, drive.name.c_str());
        if (!slot)
        {
            drive.slot_error = "No such drive position on this controller";
            continue;
        }
        drive.unit_label = slot->label;
        if (slot->child >= 0)
            controller.children[slot->child].slot_error = drive.slot_error = "Drive position used more than once";
        else if (slot->host) drive.slot_error = "SCSI ID 7 is reserved for the host";
        else if (!type.is_disk()) drive.slot_error = "This position requires a drive";
        slot->child = static_cast<int>(i);
    }
}

static void inspect_board(ConfigMachineInfo& info)
{
    const auto board = registered_class(info.system.class_name.c_str()).id;
    const auto limits = config_board_limits(board);
    info.display_count = limits.cxturbo;
    classid first = c_none;
    bool valid = true;
    std::set<unsigned> slots;
    for (const auto& device : info.system.children)
    {
        const auto& type = registered_class(device.class_name.c_str());
        if (type.is_display()) ++info.display_count;
        if (!CConfigurator::is_cpu_class(device.class_name.c_str())) continue;
        if (!info.cpu_count) first = type.id;
        ++info.cpu_count;
        if (type.id != first || (type.id != limits.cpu && type.id != limits.alternate_cpu)) valid = false;
        if (board == c_ruby)
            for (int slot = 0; slot < limits.max_cpus; ++slot)
                if (!strcasecmp(device.name.c_str(), ("cpu" + std::to_string(slot)).c_str())) slots.insert(slot);
    }
    if (!limits.max_cpus) return;
    std::map<std::string, ConfigDeviceInfo *> occupied;
    for (auto& device : info.system.children)
    {
        const auto name = config_slot_name(device.name);
        device.slot_error = inspect_slot(board, name, device);
        inspect_drives(board, device);
        if (!device.placement && !device.slot_error) continue;
        auto& slot = occupied[name];
        if (slot) slot->slot_error = device.slot_error = "Slot used more than once";
        slot = &device;
    }
    auto& lines = info.board_details;
    std::string cpus = "1";
    if (limits.max_cpus > 1) cpus += "-" + std::to_string(limits.max_cpus);
    cpus += std::string(" ") + registered_class(limits.cpu).name;
    if (board == c_ruby)
    {
        cpus += std::string(" or ") + registered_class(limits.alternate_cpu).name + " (matching, from cpu0)";
        for (unsigned i = 0; i < info.cpu_count; ++i)
            if (!slots.count(i)) valid = false;
    }
    lines.push_back("CPU limits: " + cpus);
    if (!valid || !info.cpu_count || info.cpu_count > unsigned(limits.max_cpus))
        lines.push_back("Invalid CPU configuration");
    if (first != c_ev6v)
    {
        const char *speed = board == c_ruby ? "Emulator EV4 default: " : "Emulator CPU default: ";
        lines.push_back(speed + std::to_string(limits.default_mhz) + " MHz");
    }
    if (board == c_jensen) lines.push_back("DECpc AXP 150 hardware: 150 MHz, 16/32/64/80/128 MiB");
    if (board == c_clipper) lines.push_back("ES40 hardware: up to 16 GiB (Model 1) or 32 GiB (Model 2)");
    if (board == c_ruby) lines.push_back("LSB: eight slots shared by CPUs and memory");
    info.memory = board_memory(info.system, limits);
    lines.push_back("Memory: " + info.memory);
    lines.push_back("Emulator memory options: " + std::to_string(1 << (limits.min_bits - 20)) + "-" +
        std::to_string(1 << (limits.max_bits - 20)) + " MiB in powers of two");
    if (board == c_pelican) lines.push_back("SIMM pairs: 1-4 of 64 or 16 MiB, largest first");
    lines.push_back("Configured displays: " + std::to_string(info.display_count) +
        (limits.cxturbo ? " (includes onboard CXTurbo)" : ""));
    for (const auto& range : config_slot_ranges(board))
    {
        if (range.bus_type == "pci" && range.kind == SLOT_EXPANSION)
        {
            auto label = "PCI: pci" + std::to_string(range.bus) + "." + std::to_string(range.first);
            if (range.first != range.last) label += "-" + std::to_string(range.last);
            lines.push_back(label);
        }
        if (range.bus_type == "isa" && range.kind == SLOT_LOGICAL)
            lines.push_back("Logical ISA: isa" + std::to_string(range.bus) + ".N" +
                (board == c_clipper ? std::string(" via ") + PCI_SLOT_ALI : ""));
        if (range.bus_type == "eisa")
            lines.push_back("EISA slot IDs: isa" + std::to_string(range.bus) + "." +
                std::to_string(range.first) + "-" + std::to_string(range.last));
        if (range.bus_type == "xmi" && range.kind == SLOT_FIXED)
            lines.push_back(std::string("XMI: ") + range.fixed_name + " fixed for KDM70");
        if (range.bus_type == "tc")
            lines.push_back("TURBOchannel: tc" + std::to_string(range.first) + "-tc" +
                std::to_string(range.last) + " for HX");
    }
    for (auto& device : info.system.children)
    {
        if (board == c_clipper && !device.slot_error && !strncasecmp(device.name.c_str(), "isa", 3) &&
            (!occupied.count(PCI_SLOT_ALI) || occupied.at(PCI_SLOT_ALI)->slot_error))
            device.slot_error = "ISA requires the ALi bridge at pci0.7";
        if (device.slot_error) lines.push_back(device.name + ": " + device.slot_error);
    }
}

/** Show Clipper's built-in IDE controller even when the file omits its settings. **/
void ConfigMachineInfo::include_onboard_ide()
{
    if (registered_class(system.class_name.c_str()).id != c_clipper) return;
    for (const auto& child : system.children)
        if (registered_class(child.class_name.c_str()).id == c_ali_ide &&
            config_slot_name(child.name) == PCI_SLOT_IDE) return;

    auto& ide = system.children.emplace_back();
    ide.name = PCI_SLOT_IDE;
    ide.class_name = registered_class(c_ali_ide).name;
    ide.model = config_class_label(c_ali_ide).model;
    ide.category = config_class_label(c_ali_ide).category;
    ide.placement = "Fixed onboard device (default)";
}

ConfigMachineInfo inspect_machine_config(const std::string& source)
{
    const auto root = ConfigDocumentParser(source).parse();
    const ConfigDocumentEntry *system = nullptr;
    ConfigMachineInfo info;
    for (const auto& entry : root.entries)
    {
        if (!entry.block) continue;
        const auto& type = registered_class(entry.value.value.c_str());
        const char *model = type.is_system() ? config_class_label(type.id).model : nullptr;
        if (!model && strcasecmp(entry.name.value.c_str(), "sys0")) continue;
        if (system) throw std::runtime_error("Multiple system blocks in configuration");
        system = &entry;
        info.model = model;
    }
    if (!system) throw std::runtime_error("No system block in configuration");
    info.system = configured_device(*system);
    inspect_board(info);
    info.include_onboard_ide();
    return info;
}

#ifdef CONFIGURATION_ONLY
/** Include unrelated roots only for the read-only inspector. **/
ConfigMachineInfo inspect_editor_draft(const std::string& text, ConfigDeviceInfo& gui,
                                       std::vector<ConfigDeviceInfo> *others)
{
    const auto root = ConfigDocumentParser(text).parse();
    ConfigMachineInfo info;
    gui = {};
    for (const auto& entry : root.entries)
    {
        if (!entry.block) continue;
        const char *name = entry.name.value.c_str();
        if (!strcasecmp(name, "sys0"))
        {
            if (!info.system.name.empty()) throw std::runtime_error("Multiple sys0 blocks in configuration");
            info.system = configured_device(entry);
        }
        else if (!strcasecmp(name, "gui"))
        {
            if (!gui.name.empty()) throw std::runtime_error("Multiple GUI blocks in configuration");
            gui = configured_device(entry);
        }
        else if (others)
        {
            auto device = configured_device(entry);
            for (const auto& sibling : *others)
                if (!strcasecmp(sibling.name.c_str(), name)) ++device.occurrence;
            others->push_back(std::move(device));
        }
    }
    if (info.system.name.empty()) throw std::runtime_error("No sys0 block in configuration");
    inspect_board(info);
    return info;
}

ConfigMachineInfo inspect_editor_board(CConfigurator *board)
{
    ConfigMachineInfo info;
    info.system.class_name = board->get_myValue();
    for (int i = 0; i < board->editor_value_count(); ++i)
        info.system.values.emplace_back(board->editor_value_name(i), board->editor_value(i));
    for (int i = 0; i < board->editor_child_count(); ++i)
    {
        auto *child = board->editor_child(i);
        auto& device = info.system.children.emplace_back();
        device.name = child->get_myName();
        device.class_name = child->get_myValue();
        if (const char *model = child->get_text_value("model")) device.values.emplace_back("model", model);
    }
    inspect_board(info);
    return info;
}

static void populate(const ConfigDocumentEntry& entry, CConfigurator *config)
{
    for (const auto& child : entry.entries)
        if (child.block)
        {
            auto node = new CConfigurator(config, (char *)child.name.value.c_str(), (char *)child.value.value.c_str());
            populate(child, node);
        }
        else config->add_value(strdup(child.name.value.c_str()), strdup(child.value.value.c_str()));
}

static void bind_entries(ConfigDocumentEntry& entry, CConfigurator *config)
{
    entry.original = config;
    std::set<int> used;
    for (auto& child : entry.entries)
        if (child.block)
        {
            CConfigurator *match = nullptr;
            for (int i = 0; i < config->editor_child_count(); ++i)
                if (!used.count(i) && child.name.value == config->editor_child(i)->get_myName())
                { used.insert(i); match = config->editor_child(i); break; }
            if (!match) throw std::runtime_error("Configuration source and device model disagree");
            bind_entries(child, match);
        }
}

static FILE *open_file(const fs::path& path, const char *mode)
{
#ifdef _WIN32
    std::wstring wide_mode; while (*mode) wide_mode += *mode++;
    return _wfopen(path.c_str(), wide_mode.c_str());
#else
    return fopen(path.c_str(), mode);
#endif
}
struct ConfigDocumentTemporaryFile
{
    fs::path path;
    FILE *file = nullptr;
    explicit ConfigDocumentTemporaryFile(const fs::path& target)
    {
        std::random_device random;
        for (int i = 0; i < 100; ++i)
        {
            path = target; path += ".tmp-" + std::to_string(random());
#ifdef _WIN32
            file = open_file(path, "wbx");
#else
            const int descriptor = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
            if (descriptor >= 0)
            {
                file = fdopen(descriptor, "wb");
                if (!file) { close(descriptor); std::error_code ignored; fs::remove(path, ignored); }
            }
#endif
            if (file) return;
            if (errno != EEXIST) break;
        }
        throw std::runtime_error("Could not create a temporary file beside " + target.string());
    }
    ~ConfigDocumentTemporaryFile()
    {
        if (file) fclose(file);
        std::error_code ignored; fs::remove(path, ignored);
    }
    void write(const std::string& text)
    {
        if (fwrite(text.data(), 1, text.size(), file) != text.size() || fflush(file))
            throw std::runtime_error("Failed writing temporary configuration file");
#ifdef _WIN32
        if (_commit(_fileno(file)))
#else
        if (fsync(fileno(file)))
#endif
            throw std::runtime_error("Failed flushing temporary configuration file");
        FILE *closing = file; file = nullptr;
        if (fclose(closing)) throw std::runtime_error("Failed closing temporary configuration file");
    }
};
static void publish_file(const fs::path& from, const fs::path& to, bool replace)
{
#ifdef _WIN32
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(from.c_str(), to.c_str(), flags))
    {
        const DWORD error = GetLastError();
        throw std::system_error(error, std::system_category(), "Could not replace " + to.string());
    }
#else
    if (replace) fs::rename(from, to);
    else fs::create_hard_link(from, to); // Fail if another writer created the file.
#endif
}

struct ConfigDocument::Impl
{
    std::string text, newline;
    ConfigDocumentEntry root;
    explicit Impl(std::string source) : text(std::move(source)), root(ConfigDocumentParser(text).parse())
    {
        size_t pos = text.find_first_of("\r\n");
        newline = pos == std::string::npos ? "\n" :
            (text[pos] == '\r' ? (text.compare(pos, 2, "\r\n") == 0 ? "\r\n" : "\r") : "\n");
    }
    size_t line_start(size_t position) const
    {
        if (!position) return 0;
        const size_t previous = text.find_last_of("\r\n", position - 1);
        return previous == std::string::npos ? content_start(text) : previous + 1;
    }
    std::string indent(size_t position) const
    {
        const size_t start = line_start(position);
        size_t end = start; while (end < position && (text[end] == ' ' || text[end] == '\t')) ++end;
        return text.substr(start, end - start);
    }
    std::string child_indent(const ConfigDocumentEntry& entry) const
    {
        for (const auto& child : entry.entries)
        {
            auto value = indent(child.name.begin);
            if (value.size() > indent(entry.name.begin).size() || &entry == &root) return value;
        }
        return &entry == &root ? "" : indent(entry.name.begin) + "  ";
    }
    std::string setting(CConfigurator *node, int index, const std::string& padding) const
    {
        const char *value = node->editor_value(index);
        return padding + node->editor_value_name(index) + " = " +
            (plain_setting(value) ? value : encode_value(value)) + ";" + newline;
    }
    std::string serialize(CConfigurator *node, const std::string& padding) const
    {
        std::string value = node->get_myValue();
        std::string result = padding + node->get_myName() + " = " + (bare(value) ? value : encode_value(value)) + newline + padding + "{" + newline;
        for (int i = 0; i < node->editor_value_count(); ++i)
            result += setting(node, i, padding + "  ");
        for (int i = 0; i < node->editor_child_count(); ++i) result += serialize(node->editor_child(i), padding + "  ");
        return result + padding + "}" + newline;
    }
    ConfigDocumentPatch removal(const ConfigDocumentEntry& entry) const
    {
        // Keep comments and neighboring entries on shared lines, including their spacing.
        const size_t line = line_start(entry.name.begin);
        const size_t next = text.find_first_not_of(" \t", entry.end);
        if (text.find_first_not_of(" \t", line) != entry.name.begin ||
            (next != std::string::npos && text[next] != '\r' && text[next] != '\n'))
            return {entry.name.begin, entry.end, ""};

        // Consume exactly one line ending, leaving any intentional blank lines intact.
        if (next == std::string::npos) return {line, text.size(), ""};
        return {line, next + (text.compare(next, 2, "\r\n") == 0 ? 2 : 1), ""};
    }
    void insert(const ConfigDocumentEntry& entry, const std::string& content, std::vector<ConfigDocumentPatch>& patches) const
    {
        if (content.empty()) return;
        size_t position = entry.close;
        const size_t line = line_start(position);
        bool own_line = std::all_of(text.begin() + line, text.begin() + position, [](char c) { return c == ' ' || c == '\t'; });
        if (&entry != &root && own_line) position = line;
        std::string added = content;
        if (position && text[position - 1] != '\r' && text[position - 1] != '\n') added = newline + added;
        if (&entry != &root && !own_line) added += indent(entry.name.begin);
        patches.push_back({position, position, added});
    }
    void render(const ConfigDocumentEntry& entry, CConfigurator *node, std::vector<ConfigDocumentPatch>& patches) const
    {
        if (&entry != &root)
        {
            if (entry.name.value != node->get_myName()) patches.push_back({entry.name.begin, entry.name.end, node->get_myName()});
            if (entry.value.value != node->get_myValue()) patches.push_back({entry.value.begin, entry.value.end, replacement(entry.value, node->get_myValue(), text)});
        }
        std::set<int> values, children;
        std::set<CConfigurator *> original_children;
        for (const auto& child : entry.entries)
            if (child.block && child.original) original_children.insert(child.original);
        for (const auto& child : entry.entries)
        {
            if (!child.block)
            {
                int match = -1;
                for (int i = 0; i < node->editor_value_count(); ++i)
                    if (!values.count(i) && child.name.value == node->editor_value_name(i)) { match = i; break; }
                if (match < 0) patches.push_back(removal(child));
                else
                {
                    values.insert(match);
                    if (child.value.value != node->editor_value(match))
                        patches.push_back({child.value.begin, child.value.end, replacement(child.value, node->editor_value(match), text)});
                }
            }
            else
            {
                int match = -1;
                for (int i = 0; i < node->editor_child_count(); ++i)
                    if (!children.count(i) && child.original == node->editor_child(i)) { match = i; break; }
                if (match < 0)
                    for (int i = 0; i < node->editor_child_count(); ++i)
                    {
                        auto *candidate = node->editor_child(i);
                        if (strcasecmp(child.name.value.c_str(), candidate->get_myName())) continue;
                        // Only a unique replacement can reuse a deleted block's position.
                        if (match >= 0 || children.count(i) || original_children.count(candidate) ||
                            child.name.value != candidate->get_myName())
                        {
                            match = -1;
                            break;
                        }
                        match = i;
                    }
                if (match < 0) patches.push_back(removal(child));
                else { children.insert(match); render(child, node->editor_child(match), patches); }
            }
        }
        std::string added;
        const auto padding = child_indent(entry);
        for (int i = 0; i < node->editor_value_count(); ++i)
            if (!values.count(i)) added += setting(node, i, padding);
        std::vector<int> order;
        for (int i = 0; i < node->editor_child_count(); ++i) order.push_back(i);
        if (&entry == &root)
            std::stable_sort(order.begin(), order.end(), [&](int a, int b)
            { return !strcasecmp(node->editor_child(a)->get_myName(), "gui") && strcasecmp(node->editor_child(b)->get_myName(), "gui"); });
        for (int i : order)
            if (!children.count(i))
            {
                auto child = node->editor_child(i);
                if (&entry == &root && !strcasecmp(child->get_myName(), "gui"))
                {
                    // The emulator initializes top-level devices in file order.
                    auto system = std::find_if(entry.entries.begin(), entry.entries.end(), [](const ConfigDocumentEntry& e) { return e.block && !strcasecmp(e.name.value.c_str(), "sys0"); });
                    if (system != entry.entries.end())
                    {
                        const size_t position = system->name.begin - indent(system->name.begin).size();
                        patches.push_back({position, position, serialize(child, padding)}); continue;
                    }
                }
                added += serialize(child, padding);
            }
        insert(entry, added, patches);
    }
};

ConfigDocument::ConfigDocument(std::string source) : impl(new Impl(std::move(source))) {}
ConfigDocument::~ConfigDocument() = default;
const std::string& ConfigDocument::source() const { return impl->text; }
CConfigurator *ConfigDocument::configuration()
{
    char empty[] = "";
    auto config = new CConfigurator(nullptr, nullptr, nullptr, empty, 0);
    populate(impl->root, config);
    bind(config);
    return config;
}
void ConfigDocument::migrate_legacy_sys0(ConfigFileSnapshot& input)
{
    for (auto& entry : impl->root.entries)
    {
        auto& token = entry.value;
        if (!entry.block || strcasecmp(entry.name.value.c_str(), "sys0") ||
            strcasecmp(token.value.c_str(), "tsunami")) continue;

        impl->text.replace(token.begin, token.end - token.begin, replacement(token, "clipper", impl->text));
        token.value = "clipper";
        save_config_file(input, impl->text);
        input.text = impl->text;
        return;
    }
}
void ConfigDocument::bind(CConfigurator *configuration) { bind_entries(impl->root, configuration); }
std::string ConfigDocument::render(CConfigurator *configuration) const
{
    std::vector<ConfigDocumentPatch> patches; impl->render(impl->root, configuration, patches);
    std::stable_sort(patches.begin(), patches.end(), [](const ConfigDocumentPatch& a, const ConfigDocumentPatch& b) { return a.begin < b.begin || (a.begin == b.begin && a.end < b.end); });
    std::string result; size_t cursor = 0;
    for (const auto& patch : patches)
    {
        if (patch.begin < cursor) throw std::runtime_error("Overlapping configuration edits");
        result.append(impl->text, cursor, patch.begin - cursor); result += patch.text; cursor = patch.end;
    }
    return result + impl->text.substr(cursor);
}

template<class Operation>
static auto retry_config_io(Operation operation, [[maybe_unused]] bool replacing = false)
{
#ifdef _WIN32
    for (unsigned retry = 0; ; ++retry)
    {
        try { return operation(); }
        catch (const std::system_error& e)
        {
            // MoveFileEx can report access denied for an open destination.
            const auto code = e.code();
            if (retry == 10 || code.category() != std::system_category() ||
                (code.value() != ERROR_SHARING_VIOLATION && code.value() != ERROR_LOCK_VIOLATION &&
                 !(replacing && code.value() == ERROR_ACCESS_DENIED))) throw;
            Sleep(50);
        }
    }
#else
    return operation();
#endif
}

static ConfigFileSnapshot read_snapshot(const fs::path& filename, bool allow_missing)
{
    ConfigFileSnapshot result;
    result.requested_path = fs::absolute(filename);
    result.path = result.requested_path;
    std::error_code error;
    const auto status = fs::status(result.path, error);
    if (error && error != std::errc::no_such_file_or_directory) throw fs::filesystem_error("Cannot inspect configuration", result.path, error);
    if (!fs::exists(status))
    {
        if (fs::is_symlink(fs::symlink_status(result.path))) throw std::runtime_error("Configuration symlink has no target");
        if (allow_missing)
        {
            result.path = fs::weakly_canonical(result.path);
            return result;
        }
        throw std::runtime_error("Configuration file does not exist: " + filename.string());
    }
    if (!fs::is_regular_file(status)) throw std::runtime_error("Configuration is not a regular file: " + filename.string());
    result.path = fs::canonical(result.path);
    FILE *file = open_file(result.path, "rb");
    std::unique_ptr<FILE, int (*)(FILE *)> input(file, fclose);
    if (file)
    {
        char buffer[8192]; size_t count;
        while ((count = fread(buffer, 1, sizeof(buffer), file))) result.text.append(buffer, count);
    }
    if (!file || ferror(file))
    {
#ifdef _WIN32
        const auto code = _doserrno;
        throw std::system_error(code, std::system_category(), "Cannot read configuration: " + filename.string());
#else
        throw std::runtime_error("Cannot read configuration: " + filename.string());
#endif
    }
    result.exists = true;
    return result;
}

ConfigFileSnapshot read_config_file(const fs::path& filename, bool allow_missing)
{
    return retry_config_io([&] { return read_snapshot(filename, allow_missing); });
}

void save_config_file(const ConfigFileSnapshot& expected, const std::string& text)
{
    auto unchanged = [&]()
    {
        const auto state = read_snapshot(expected.requested_path, true);
        if (state.path != expected.path || state.exists != expected.exists || state.text != expected.text)
            throw std::runtime_error("Configuration changed on disk; reload it before saving: " + expected.path.string());
    };
    auto publish = [&](const fs::path& from, const fs::path& to, bool replace)
    {
        retry_config_io([&] {
            unchanged();
            publish_file(from, to, replace);
        }, replace);
    };
    retry_config_io(unchanged);
    if (expected.exists && expected.text == text) return;
    const auto permissions = expected.exists ? fs::status(expected.path).permissions() : fs::perms::unknown;
    if (expected.exists && (permissions & (fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write)) == fs::perms::none)
        throw std::runtime_error("Configuration is read-only: " + expected.path.string());
    ConfigDocumentTemporaryFile output(expected.path); output.write(text);
    fs::path backup = expected.path; backup += ".bak";
    if (expected.exists)
    {
        fs::permissions(output.path, permissions);
        ConfigDocumentTemporaryFile copy(backup); copy.write(expected.text);
        fs::permissions(copy.path, permissions);
        publish(copy.path, backup, true);
    }
    publish(output.path, expected.path, expected.exists);
#ifndef _WIN32
    // Flush the directory entry after the atomic rename where supported.
    int directory = open(expected.path.parent_path().c_str(), O_RDONLY);
    if (directory >= 0) { fsync(directory); close(directory); }
#endif
}
#endif // CONFIGURATION_ONLY
