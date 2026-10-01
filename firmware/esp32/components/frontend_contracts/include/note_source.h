#pragma once
#include <cstdint>
namespace WaveX::Comm {
enum class NoteSource : uint8_t { Midi, UsbDevice, UsbHost, Track, PadMap, PadSound };
}
