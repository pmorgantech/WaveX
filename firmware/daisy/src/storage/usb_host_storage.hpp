#pragma once
#include <cstdint>
namespace WaveX::Storage::UsbHostStorage {
// Enumeration/FatFS only under the idle maintenance lease.
void Pump();
bool Ready();
// One BOT/SCSI step. Caller owns the operation and deadline; no host.Process
// may run until completion. Data is copied only after successful DMA completion.
enum class ReadResult { Busy, Done, Error };
ReadResult ReadSector(uint32_t sector, uint8_t* out);
void AbortRead();
uint32_t Generation();
}  // namespace WaveX::Storage::UsbHostStorage
