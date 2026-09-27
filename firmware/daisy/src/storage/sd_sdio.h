#pragma once

#include "../../../shared/config/hardware_config.h"

#if WAVEX_DAISY_SD_CARD_ENABLED && (WAVEX_DAISY_SD_CARD_BACKEND == 1)

#include "daisy_seed.h"

namespace WaveX {
namespace Storage {
namespace SdSdio {

// Initialize SDMMC (SDIO) and mount FATFS on "/".
// Never formats implicitly; card erasure requires the confirmed maintenance job.
// Returns true on successful mount.
//
// Starts at WAVEX_DAISY_SD_CARD_SPEED and steps down one bus clock at a time
// until the card mounts and reads, so a card or harness that cannot hold the
// fastest rate lands on the fastest rate it CAN hold instead of failing.
bool InitAndMount(daisy::DaisySeed& hw);
// Idempotently reserve SD volume 0 before registering other storage media.
bool ReserveDrive();
bool CanFormat();
uint32_t MediaGeneration();
// Destructive, main-loop maintenance only: all storage jobs/streaming stopped.
bool FormatCard();

// Drop to the next slower bus clock and remount, for use when the card is
// mounted but returning data CRC errors under load - a marginal-timing
// signature that a boot-time probe cannot detect, because it only appears
// after sustained transfer. Returns false when already at the slowest rate.
// Any open file handles are invalidated; callers must reopen.
bool DowngradeSpeed();

// Current bus clock, e.g. "STANDARD/25MHz". Never null.
const char* CurrentSpeedName();

// Index into the same speed table CurrentSpeedName() names, for the wire.
// The names stay on the Daisy; the frontend maps the index back, so adding a
// speed does not need a protocol change.
int CurrentSpeedIndex();

// True while a card is mounted and usable.
bool IsMounted();
// Fatal asynchronous I/O failure: controller has been reset, no further SD
// access or automatic remount until reboot. Resident sample memory is retained.
void Quarantine();
bool Quarantined();

// Polls the card-detect pin and handles hot-swap: unmounts on removal and
// remounts (renegotiating the bus clock) on insertion, so a different card
// can be swapped in without a reboot. Cheap - a debounced GPIO read - and
// intended to be called every main-loop pass. No-op when no card-detect pin
// is configured, since removal cannot be observed without one.
void Poll();

// Notified on card insertion (true) and removal (false). Removal fires while
// the filesystem is already unmounted, so a handler must drop any open file
// handles rather than try to close them.
using CardEventCallback = void (*)(bool inserted);
void SetCardEventCallback(CardEventCallback cb);

}  // namespace SdSdio
}  // namespace Storage
}  // namespace WaveX

#endif  // WAVEX_DAISY_SD_CARD_ENABLED && WAVEX_DAISY_SD_CARD_BACKEND == 1
