#pragma once
#include "ff.h"

#include <cstdint>
namespace WaveX::Storage::UsbCopyIo {
// Sole foreground owner. Prepare runs under the idle storage lease; source and
// destination handles must then be closed before the first Poll. No FatFS in Poll.
bool Prepare(FIL& source, FIL& destination, uint32_t bytes);
enum class Result { Busy, Done, Cancelled, Error };
Result Poll(uint32_t now, bool cancel, uint32_t& copied);
// True after an SD transfer error reset/quarantined the controller. The old
// destination handle/temp must be abandoned, never closed/deleted on new media.
bool DestinationFailed();
}  // namespace WaveX::Storage::UsbCopyIo
