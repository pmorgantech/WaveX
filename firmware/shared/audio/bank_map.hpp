#pragma once

#include "spi_protocol/protocol.h"

#include "wxcf/bank_file.hpp"

namespace WaveX {
// Foreground Project data. Empty names are unused slots; number is a MIDI
// address, never a directory position or runtime Bank identity.
struct BankMap {
    struct Entry {
        uint16_t number = 0;
        char name[24]{};
    };
    Entry entries[Protocol::BANK_MAP_CAPACITY]{};
    const char* Find(uint16_t number) const {
        for (const auto& entry: entries)
            if (entry.name[0] && entry.number == number)
                return entry.name;
        return nullptr;
    }
    uint8_t Count() const {
        uint8_t count = 0;
        for (const auto& entry: entries)
            if (entry.name[0])
                ++count;
        return count;
    }
    bool Set(uint16_t number, const char* name) {
        if (number >= 16384 || !name || (name[0] && !BankFile::ValidName(name)))
            return false;
        Entry* target = nullptr;
        for (auto& entry: entries) {
            if (entry.name[0] && entry.number == number) {
                target = &entry;
                break;
            }
            if (!entry.name[0] && !target)
                target = &entry;
        }
        if (!target)
            return !name[0];
        *target = {};
        if (name[0]) {
            target->number = number;
            Protocol::detail::CopyWireString(target->name, sizeof(target->name), name);
        }
        return true;
    }
    bool Valid() const {
        for (size_t i = 0; i < Protocol::BANK_MAP_CAPACITY; ++i) {
            const auto& e = entries[i];
            if (!e.name[0])
                continue;
            if (e.number >= 16384 || !std::memchr(e.name, 0, sizeof(e.name)) ||
                !BankFile::ValidName(e.name))
                return false;
            for (size_t j = 0; j < i; ++j)
                if (entries[j].name[0] && entries[j].number == e.number)
                    return false;
        }
        return true;
    }
};
}  // namespace WaveX
