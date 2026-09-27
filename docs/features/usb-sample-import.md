# USB sample import

**As built, 2026-09-27 — host tested and device compiled; physical acceptance
open.** Daisy owns USB mass storage and local SD copying. ESP32 provides the
browser and keeps its OTG port for MIDI. Resident playback can run during the
DMA copy. Browsing, preparation and final publication/cleanup require idle audio.

## Contents

- [Workflow](#workflow)
- [Ownership and data](#ownership-and-data)
- [Media and limits](#media-and-limits)
- [Transfer implementation](#transfer-implementation)
- [Validation and open work](#validation-and-open-work)
- [Withdrawn implementation](#withdrawn-implementation)

## Workflow

1. Stop transport/audition and release voices. Open **Settings → Storage → USB
   import**, then **Refresh** to enumerate the Daisy-connected stick.
2. Browse folders and eight entries per page. Select a WAV for local copy to
   Daisy SD `/wavex/imports`. Preparation validates the source, checks space,
   preallocates the temporary output and maps both files' sectors.
3. When the page reports **resident playback available**, notes and sequencer
   transport may run. Streamed audition, recording and competing storage jobs
   remain excluded. Instruments and Track assignments are retained.
4. When **Stop playback and release notes to finish or clean up** appears, stop
   transport, release voices and clear any arp latch. Final validation and no-overwrite publication
   then run. Full byte progress is not yet a published-file success.
5. After confirmed success, use Sample Browse to load the imported file through
   the existing Pool flow. Leaving the page does not cancel the job.

Cancel drains the active transfer before cleanup. During resident playback the
job waits for idle audio before deleting its temporary file. A late Cancel after
publication retains success. A failed transfer that resets a controller reports
**restart required**; reboot Daisy before retrying. An SD reset can leave the
owned temporary file on the old card; it is not automatically deleted or resumed.

## Ownership and data

The path is **USB stick → Daisy → Daisy SD**. Only browser/control/status crosses
the MCU link; ESP32 has no source handle or PCM buffer.

| Entity | Owner | Invariant |
|---|---|---|
| USB host and source volume | Daisy foreground adapter | Read-only; generation changes on connection/loss |
| Copy job and temporary output | Daisy foreground job | One job; create-new temporary; never overwrite final destination |
| Prepared sector maps | Copy adapter | At most 256 extents per file; immutable during transfer |
| USB sector buffer | USB DMA, then foreground | Aligned non-cacheable D2 storage; no reuse until completion/reset |
| SD sector buffer | Foreground, then SDMMC IDMA | Dedicated aligned AXI SRAM; clean complete cache lines before DMA |
| Storage lease | Daisy engine | Excludes all other storage jobs and streamed audition throughout |
| Idle audio lease | Daisy engine | Stop/ack fence for preparation and finalization; resident copy releases it |
| Browser/status snapshot | ESP32 mailbox, then UI task | Correlated requests; no automatic mutation replay |

The callback never accesses a filesystem or performs import I/O. Notes, releases,
expression, clock and sequencer transport remain serviceable during the copy.
Preparation and finalization never silently stop an active performance: admission
requires idle audio and finalization waits for it. Queued input, held keys and
latched arp notes also prevent that transition; arp controls remain available.

## Media and limits

- One MSC logical unit, 512-byte sectors, FAT12/16/32 supported by the pinned
  FatFS configuration. SD reserves volume zero; USB uses one.
- PCM16 mono/stereo WAV, complete nonempty frames, nonzero sample rate, at most
  512 MiB. The normal sample loader retains its separate capacity limits.
- Printable ASCII names up to 63 bytes; paths up to 159 bytes. Dot/traversal,
  hidden and invalid FAT names are excluded. Only folders and WAVs are listed.
- At most 256 non-contiguous extents in each file. Excessive fragmentation or
  failed preallocation refuses the copy before playback is admitted. Retry on
  less fragmented expendable media; never format implicitly.
- Copies preserve file bytes. Sidecars are not imported. Existing destination
  names are refused; rename the source externally before retrying.
- Concurrent streamed audition is deferred. USB enumeration, FatFS traversal,
  allocation, verification and rename still use synchronous libraries under
  the idle lease. Preparation can therefore delay status/Cancel delivery.

## Transfer implementation

`UsbHostStorage` lazily starts libDaisy HOST_HS with its embedded full-speed PHY;
CDC continues on FS_INTERNAL. Pins and flags live exclusively in
[pin_config.h](../../firmware/shared/config/pin_config.h) and
[hardware_config.h](../../firmware/shared/config/hardware_config.h).
An external host-safe VBUS arrangement is required; wiring, power and CDC
coexistence remain HV-042 checks.

Under the idle lease, FatFS creates and allocates `.usb-<request>.part`, constructs
bounded sector maps, flushes metadata and closes both files. The concurrent
phase performs no FatFS calls. Each foreground pass advances one SCSI/BOT poll,
one single-sector SD DMA launch, one completion observation or one card-ready
query. USB host enumeration/background class processing is suspended in this
phase so it cannot contend for BOT state or introduce reset delays.

SD command response polling uses the vendor's one-millisecond iteration budget
only for the import owner's single-block write and card-status commands. DMA
completion/card-ready waits span foreground passes, with a one-second watchdog.
The successful single-block HAL completion runs in foreground with SD IRQ
handling deferred; the HAL's blocking error path is not entered. USB reads also
have a one-second watchdog across passes. Actual wall-clock stalls, bus/cache
behavior and throughput still require hardware measurement; the command budget
is not a measured timing guarantee.

Cancel stops issuing new transfers and drains the current one. On a transfer
error or watchdog expiry, the affected controller is reset before buffer release
and quarantined until reboot. An SD failure also blocks further disk I/O and
automatic remount; resident PCM is retained. Replacement media must never be
cleaned up through an old file handle. Ordinary successful finalization reopens
and validates output size/header, then renames without overwrite.

The wire contract remains in [protocol.h](../../firmware/shared/spi_protocol/protocol.h)
and [inter-MCU protocol](inter-mcu-protocol.md#daisy-usb-storage). GET observes;
CANCEL names its operation. Preparing/copying/finalizing are distinct correlated
states. Timeouts mean unconfirmed, never implicit cancellation or replay.

## Validation and open work

Host tests use the real pinned FatFS for fragmented-file sector mapping and
exact copies, with controlled USB/DMA completion for busy, cancellation, timer
wrap, command/data failures and watchdog reset/quarantine. Job tests cover idle
publication/cleanup, collisions, invalid WAVs, full SD and media replacement.
Wire, real dispatcher and real-LVGL tests cover state delivery/admission/UI.
These tests do not exercise physical USB/SD controllers.

Profiling images report the `usb_copy_io` foreground zone alongside the complete
`audio_callback` DWT zone. Measure copy throughput, foreground peak, note/control
service, memory high-water and underruns together on real media.
[HV-042](../hardware-validation.md#hv-042--usb-sample-import) owns those checks,
port/power, listening and power-loss recovery. Streamed concurrency requires a
shared SD scheduler/filesystem continuation design and remains roadmap work.
Preserve the 85.3713%/86.5040% findings and the open Phase 2 gate.

## Withdrawn implementation

The ESP32-hosted import from `5d3ba00` was removed in `21a2da5` because it occupied
the MIDI OTG port and sent bulk audio over UART. Its results do not validate this
Daisy implementation. Settings ownership from `bd0d255` remains intact.
