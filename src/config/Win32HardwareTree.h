/* ES40 native hardware tree and device inspector.
 * Copyright (C) 2026 by the ES40 Emulator Project
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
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

#include "ConfigDocument.h"
#include <windows.h>
#include <commctrl.h>
#include <charconv>
#include <map>

inline std::wstring win32_config_text(const std::string& text)
{
    if (text.empty()) return {};
    UINT page = CP_UTF8;
    int count = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0);
    if (!count) { page = CP_ACP; count = MultiByteToWideChar(page, 0, text.data(), (int)text.size(), nullptr, 0); }
    std::wstring result(count, L'\0');
    if (count) MultiByteToWideChar(page, 0, text.data(), (int)text.size(), result.data(), count);
    return result;
}

struct Win32HardwareTree
{
    struct Row
    {
        size_t parent; // One-based, zero for roots.
        std::wstring label, inspector;
        std::vector<size_t> device; // Child indices from sys0, excluding display groups.
    };
    std::vector<Row> rows;
    std::vector<size_t> children; // Row numbers in original sys0 child order.
    size_t processor_group = 0;
    std::wstring paths;
    size_t limit = 128 * 1024;

    // Only group complete slot names. Dots in names such as onboard.scc1.b are literal.
    static std::wstring bus_name(const std::string& name)
    {
        const char* end = name.data() + name.size();
        unsigned bus, slot;
        if (!_strnicmp(name.c_str(), "tc", 2))
        {
            const auto number = std::from_chars(name.data() + 2, end, slot);
            if (number.ec == std::errc() && number.ptr == end) return L"TURBOchannel";
        }
        if (name.size() < 6) return {};
        const auto first = std::from_chars(name.data() + 3, end, bus);
        if (first.ec != std::errc() || first.ptr == end || *first.ptr != '.') return {};
        const auto second = std::from_chars(first.ptr + 1, end, slot);
        if (second.ec != std::errc() || second.ptr != end) return {};
        if (!_strnicmp(name.c_str(), "pci", 3)) return L"PCI bus " + std::to_wstring(bus);
        if (!_strnicmp(name.c_str(), "isa", 3)) return L"ISA bus " + std::to_wstring(bus);
        if (!_strnicmp(name.c_str(), "xmi", 3)) return L"XMI bus " + std::to_wstring(bus);
        return {};
    }

    bool append(const ConfigDeviceInfo& device, std::wstring path = {}, size_t parent = 0,
                const std::vector<size_t>& cpu_slots = {}, std::vector<size_t> indices = {})
    {
        std::wstring name = win32_config_text(device.name);
        if (device.occurrence > 1) name += L" [" + std::to_wstring(device.occurrence) + L"]";
        if (!path.empty()) path += L" / ";
        path += name;

        // Repeating a long controller path can make this much larger than the file.
        const std::wstring type = win32_config_text(device.class_name);
        const std::wstring line = path + L" = " + type + L"\r\n";
        if (paths.size() + line.size() > limit) return false;
        paths += line;

        const std::wstring model = win32_config_text(device.model);
        std::wstring inspector = L"Configured path: " + path + L"\r\nClass: " + type;
        if (model != type) inspector += L"\r\nModel: " + model;
        inspector += L"\r\nCategory: " + win32_config_text(device.category) +
            L"\r\nChild devices: " + std::to_wstring(device.children.size());
        if (!device.unit_label.empty())
        {
            name += L"  " + win32_config_text(device.unit_label);
            inspector += L"\r\nPosition: " + win32_config_text(device.unit_label);
        }
        if (device.placement) inspector += L"\r\nPlacement: " + win32_config_text(device.placement);
        if (device.slot_error) inspector += L"\r\nSlot conflict: " + win32_config_text(device.slot_error);
        if (!device.values.empty()) inspector += L"\r\n";
        for (const auto& value : device.values)
        {
            const std::wstring setting = L"\r\n" + win32_config_text(value.first) + L" = " + win32_config_text(value.second);
            if (inspector.size() + setting.size() > limit)
            {
                inspector += L"\r\n[Settings truncated]";
                break;
            }
            inspector += setting;
        }
        rows.push_back({ parent, name + L"  (" + model + L")", std::move(inspector), std::move(indices) });
        const size_t current = rows.size();
        if (current == 1) children.resize(device.children.size());
        if (!cpu_slots.empty())
        {
            processor_group = rows.size() + 1;
            rows.push_back({current, L"Processors", L"Processor slots"});
            for (size_t i = 0; i < cpu_slots.size(); ++i)
            {
                const size_t index = cpu_slots[i];
                const size_t slot = rows.size();
                if (index == SIZE_MAX)
                    rows.push_back({processor_group, L"cpu" + std::to_wstring(i) + L"  (empty)",
                        L"Change the processor count under Processors to populate this slot."});
                else
                {
                    children.at(index) = slot + 1;
                    if (!append(device.children.at(index), path, processor_group, {}, {index})) return false;
                }
                rows[processor_group - 1].inspector += L"\r\n" + rows[slot].label;
            }
        }
        std::map<std::wstring, size_t> buses;
        for (size_t i = 0; i < device.children.size(); ++i)
        {
            if (current == 1 && children[i]) continue;
            const auto& child = device.children[i];
            // Bus groups help navigation but never enter the configured path.
            size_t target = current;
            const std::wstring bus = current != 1 ? std::wstring() : bus_name(child.name);
            if (!bus.empty())
            {
                auto& group = buses[bus];
                if (!group)
                {
                    rows.push_back({ current, bus, L"Configured slots on " + bus + L"\r\n" });
                    group = rows.size();
                }
                target = group;
            }
            const size_t index = rows.size();
            if (current == 1) children[i] = index + 1;
            std::vector<size_t> next;
            if (!child.slot_error && (current == 1 || !rows[current - 1].device.empty()))
            {
                next = rows[current - 1].device;
                next.push_back(i);
            }
            if (!append(child, path, target, {}, std::move(next))) return false;
            if (target != current) rows[target - 1].inspector += L"\r\n" + rows[index].label;
        }
        return true;
    }

    std::vector<HTREEITEM> populate(HWND tree) const
    {
        // Tree item data holds an index, never a pointer into the parser or a machine.
        std::vector<HTREEITEM> handles{ TVI_ROOT };
        for (const auto& row : rows)
        {
            TVINSERTSTRUCTW insert = {};
            insert.hParent = handles[row.parent];
            insert.hInsertAfter = TVI_LAST;
            insert.item.mask = TVIF_TEXT | TVIF_PARAM;
            insert.item.pszText = const_cast<LPWSTR>(row.label.c_str());
            insert.item.lParam = (LPARAM)handles.size();
            auto node = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&insert);
            if (!node) { TreeView_DeleteAllItems(tree); return {}; }
            handles.push_back(node);
        }
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].parent <= 1) TreeView_Expand(tree, handles[i + 1], TVE_EXPAND);
        return handles;
    }
};
