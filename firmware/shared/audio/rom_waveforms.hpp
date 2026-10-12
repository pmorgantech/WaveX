// ROM waveforms (Voice/Preset roadmap Stage 8b, decision 22): sine, triangle,
// saw and square single cycles baked into flash.
//
// The tables are `const int16_t` arrays generated at build time by
// scripts/gen_rom_waveforms.py (the generated translation unit static_asserts
// that the layout constants below match the script). They live in QSPI flash;
// the Daisy copies each into the SDRAM sample arena at boot and registers it as
// an ordinary resident Sample under a reserved read-only path:
//
//     rom:/<wave>/<zone>      rom:/sine/all   rom:/saw/o4   rom:/square/o10
//
// Any path resolver treats a `rom:` path as the table, never as a card file, so
// a Bank, Project or WXV that names one loads without a card file.
//
// Pitch. A table is one cycle of 2048 frames. The Sample's rate metadata and
// root note are chosen so the ordinary 12-TET ratio plays the cycle at the
// note's frequency exactly:
//
//     frames/sample = (kSampleRateHz / engine rate) * 2^((note - kRootNote) / 12)
//     frequency     = frames/sample * engine rate / kTableFrames
//
// kRootNote is A0 (27.5 Hz); 27.5 Hz * 2048 = 56320, an integer, and every A is
// an exact octave of it, so A4 = 440 Hz carries no rounding at all.
//
// HAL-free; the path/layout helpers are host-tested
// (firmware/shared/tests/audio/rom_waveforms_test).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace WaveX {
namespace Audio {
namespace RomWaveforms {

constexpr uint32_t kTableFrames = 2048;
constexpr uint32_t kTableBytes = kTableFrames * sizeof(int16_t);
constexpr uint32_t kEngineRateHz = 48000;

/// The Sample's recorded root note and rate metadata (see the header comment).
constexpr uint8_t kRootNote = 21;
constexpr uint32_t kSampleRateHz = 56320;

enum class Wave : uint8_t { Sine = 0, Triangle = 1, Saw = 2, Square = 3 };
constexpr uint8_t kWaveCount = 4;

/// Octave zones: zone z serves MIDI keys 12z .. min(12z + 11, 127).
constexpr uint8_t kZones = 11;
/// Sine is one table; the other three have one table per zone.
constexpr uint8_t kTableCount = 1 + 3 * kZones;

constexpr const char* kPrefix = "rom:/";
constexpr size_t kPrefixLength = 5;
/// Longest ROM path including the terminator ("rom:/triangle/o10").
constexpr size_t kMaxPathBytes = 24;

constexpr uint8_t ZoneKeyLow(uint8_t zone) {
    return static_cast<uint8_t>(12u * zone);
}
constexpr uint8_t ZoneKeyHigh(uint8_t zone) {
    return static_cast<uint8_t>(12u * zone + 11u > 127u ? 127u : 12u * zone + 11u);
}

/// Table index of a wave's zone (0 for sine, whatever the zone).
constexpr uint8_t TableIndex(Wave wave, uint8_t zone) {
    return wave == Wave::Sine
               ? static_cast<uint8_t>(0)
               : static_cast<uint8_t>(1u + (static_cast<uint8_t>(wave) - 1u) * kZones + zone);
}
constexpr Wave TableWave(uint8_t index) {
    return index == 0 ? Wave::Sine : static_cast<Wave>(1u + (index - 1u) / kZones);
}
constexpr uint8_t TableZone(uint8_t index) {
    return index == 0 ? static_cast<uint8_t>(0) : static_cast<uint8_t>((index - 1u) % kZones);
}

inline const char* WaveName(Wave wave) {
    switch (wave) {
        case Wave::Sine:
            return "sine";
        case Wave::Triangle:
            return "triangle";
        case Wave::Saw:
            return "saw";
        case Wave::Square:
            return "square";
    }
    return "";
}

// -- generated data (rom_waveform_tables.cpp) --------------------------------

/// The tables, one cycle each, in table-index order.
extern const int16_t kTables[kTableCount][kTableFrames];
/// Highest harmonic present in each table.
extern const uint16_t kTableHarmonics[kTableCount];

inline const int16_t* Table(uint8_t index) {
    return index < kTableCount ? kTables[index] : nullptr;
}

// -- paths ---------------------------------------------------------------------

/// True for any path in the reserved `rom:` namespace (valid or not): those
/// are never opened on the card.
inline bool IsRomPath(const char* path) {
    return path && std::strncmp(path, kPrefix, kPrefixLength) == 0;
}

/// Writes the table's canonical path. False when `out` is too small.
inline bool FormatPath(uint8_t index, char* out, size_t size) {
    if (index >= kTableCount || !out || size < kMaxPathBytes)
        return false;
    const Wave wave = TableWave(index);
    const char* name = WaveName(wave);
    size_t n = 0;
    for (const char* p = kPrefix; *p; ++p)
        out[n++] = *p;
    for (const char* p = name; *p; ++p)
        out[n++] = *p;
    out[n++] = '/';
    if (wave == Wave::Sine) {
        for (const char* p = "all"; *p; ++p)
            out[n++] = *p;
    } else {
        out[n++] = 'o';
        const uint8_t zone = TableZone(index);
        if (zone >= 10)
            out[n++] = static_cast<char>('0' + zone / 10);
        out[n++] = static_cast<char>('0' + zone % 10);
    }
    out[n] = '\0';
    return true;
}

/// Table index for a `rom:` path, or -1 when the path names no table. Only the
/// canonical spelling is accepted.
inline int ParsePath(const char* path) {
    if (!IsRomPath(path))
        return -1;
    char canonical[kMaxPathBytes];
    for (uint8_t i = 0; i < kTableCount; ++i)
        if (FormatPath(i, canonical, sizeof(canonical)) && std::strcmp(canonical, path) == 0)
            return i;
    return -1;
}

/// The table that serves `key` for `wave`.
constexpr uint8_t TableForKey(Wave wave, uint8_t key) {
    return TableIndex(wave, static_cast<uint8_t>(key / 12u >= kZones ? kZones - 1u : key / 12u));
}

}  // namespace RomWaveforms
}  // namespace Audio
}  // namespace WaveX
