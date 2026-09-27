#pragma once
#include <cstdint>
namespace WaveX::Storage::UsbHostStorage {
// Called only while the foreground owns the audio/storage maintenance lease.
void Pump();
bool Ready();
uint32_t Generation();
}  // namespace WaveX::Storage::UsbHostStorage
