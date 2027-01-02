/* ES40 emulator -- Shared configuration editor backend contract.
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

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// Frontends only render these descriptors. All option definitions live in ConfigEditor.cpp.
struct EditorField
{
    enum class Type { Text, Choice, Integer, Number, Pattern, EditableChoice, Shortcut, ReadOnly };
    enum class File { None, Input, Output, Disk, Program };
    Type type = Type::Text;
    File file = File::None;
    std::string value;
    std::vector<std::string> choices;
    std::string pattern;
    int precision = 0;
    double minimum = 0, maximum = 0;

    bool is_choice() const { return type == Type::Choice || type == Type::EditableChoice; }
    bool is_editable() const { return type != Type::Choice && type != Type::ReadOnly; }
};

using SelectFuncPtr = void (*)(const char *);
struct MenuEntry_t
{
    const char *text;
    const char *description;
    SelectFuncPtr select_callback;
};
using ValidationFuncPtr = void (*)(EditorField *);
struct FormEntry_t
{
    const char *label;
    const char *preset;
    const char *name;
    const char *description;
    ValidationFuncPtr validation_callback;
    const std::vector<std::string> *choices = nullptr;
    const char *backend = nullptr;
};
using FormValues_t = char **;
using FormCheckFuncPtr = bool (*)(FormEntry_t[], size_t, FormValues_t);

class CConfigurator;

class SerialForm
{
public:
    enum Field { Disabled, NullAttach, Port, ListenAddress, RawMode, Program, Arguments, Wait, Count };
    struct Row
    {
        std::string key, label, help;
        EditorField field;
    };
    using Values = std::array<std::array<std::string, Count>, 2>;

    explicit SerialForm(CConfigurator& board);
    const auto& lines() const { return rows; }
    const auto& child_indices() const { return children; }
    std::string validate(const Values& values, int children, size_t *invalid_port = nullptr);
    void apply();

private:
    CConfigurator& board;
    std::array<CConfigurator *, 2> ports{};
    std::array<size_t, 2> children{SIZE_MAX, SIZE_MAX};
    std::array<std::array<Row, Count>, 2> rows;
    std::array<std::vector<std::pair<std::string, std::string>>, 2> changes;
};

struct EditorActions
{
    std::function<void()> edit, advanced, add;
    std::function<bool()> remove = {};
};

bool host_field(const FormEntry_t& entry, const char *backend);

struct HostSection
{
    const char *label;
    size_t first, count;
};

struct ConfigDeviceInfo;
struct EditorMachine
{
    std::vector<HostSection> host;
    EditorActions host_actions(const std::vector<std::string>& keys) const;
    EditorField host_value(const FormEntry_t& entry) const;
    size_t invalid_host = SIZE_MAX;
    const char *window_system(const std::string& label) const;
    void append_host(std::vector<FormEntry_t>& entries, std::vector<EditorField>& fields);
    ConfigDeviceInfo inspect(ConfigDeviceInfo& gui, std::vector<ConfigDeviceInfo>& others) const;
    EditorActions actions(const std::vector<size_t>& path, bool root) const;
    void apply(const std::function<void()>& action, std::vector<size_t>& path);
    std::vector<std::string> system_keys, serial_keys, cpu_keys;
    std::string serial_error;
    std::array<size_t, 2> serial{SIZE_MAX, SIZE_MAX};
    size_t invalid_port = SIZE_MAX;
    size_t system_fields = 0;
    bool invalid_system = false;
    std::vector<size_t> cpu_slots; // sys0 child index or SIZE_MAX for an empty slot.
    std::string cpu_error;
    size_t cpu_fields = 0;
    bool invalid_cpu = false;
};

struct EditorDevice
{
    const char *label, *help;
    std::vector<FormEntry_t> entries;
    std::vector<EditorField> fields;
    std::function<bool(const std::vector<EditorField>&)> add;
};

// Menu actions are outside the range of valid entry indices.
constexpr size_t MENU_SEL_EXIT = SIZE_MAX;
constexpr size_t MENU_SEL_QUIT = SIZE_MAX - 1;

class EditorClosed {}; // A window close cancels the entire editor, including nested dialogs.
class EditorUI
{
public:
    virtual ~EditorUI() = default;
    std::function<bool(EditorMachine&, FormEntry_t[], std::vector<EditorField>&)> machine;
    std::function<void(std::vector<EditorDevice>&)> choose_device;
    virtual void initialize() = 0;
    virtual void shutdown() = 0;
    virtual void banner() = 0;
    virtual void text(const char *title, const char *text) = 0;
    virtual size_t menu(const char *title, MenuEntry_t[], size_t count, int y, int x) = 0;
    // true applies the fields; false cancels. Field values survive validation retries.
    virtual bool form(const char *title, FormEntry_t[], std::vector<EditorField>&) = 0;
};

// Browsing only proposes a value. Applying the form still performs the usual checks.
std::filesystem::path editor_file_location(const std::filesystem::path& draft);
std::filesystem::path editor_file_selection(const std::filesystem::path& path, EditorField::File file);
bool editor_file_can_create(EditorField::File file, const FormEntry_t entries[], size_t count,
                            const std::function<std::string(size_t)>& value);

EditorField prepare_editor_field(const FormEntry_t&, const char *preset);
bool validate_editor_field(EditorField&, const EditorField *initial = nullptr);
int run_config_editor(int argc, char **argv, EditorUI&);
