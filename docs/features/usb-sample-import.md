# USB sample import

**Target design — not implemented.** Updated 2026-09-27 following the user's
ownership correction. USB sample import belongs on Daisy, which owns the SD
card and sample storage. ESP32 provides the UI and keeps its OTG port for MIDI.

## Data path and ownership

The sample-file path is **USB stick → Daisy → Daisy SD**. File payloads stay
on Daisy. The inter-MCU link carries only browser requests, import/cancel
commands and progress/results.

| Entity | Owner | Required invariant |
|---|---|---|
| USB host, mount and source file | Daisy storage service | Read-only source; explicit disconnect lifetime |
| SD destination and temporary output | Daisy storage service | No overwrite; verify before publishing a new WAV |
| Copy job, buffers and progress | Daisy foreground | Bounded memory/work; never in the audio callback |
| Browser selection and display | ESP32 UI | Correlated immutable snapshots; no source-file handle |
| MIDI USB role | ESP32 | Import never takes the MIDI OTG port or changes its saved role |

Normal Sample Browse/Pool admission follows a successful copy. Import must not
implicitly replace Instruments or Track assignments. The exact file limits,
wire commands and UI are to be defined with the Daisy implementation.

## Existing support and prerequisites

The vendored libDaisy provides `USBHostHandle`, MSC middleware and
`FatFSInterface` media registration for SD and USB. These are integration
building blocks, not evidence that WaveX has a usable USB import port today.
WaveX currently initializes Daisy USB CDC for logging/debug commands and its
SD storage separately.

Before enabling the feature:

1. Establish the Daisy host controller/connector and VBUS power arrangement
   using the canonical [pin configuration](../../firmware/shared/config/pin_config.h)
   and [hardware configuration](../../firmware/shared/config/hardware_config.h).
   Verify coexistence with CDC logging, debug commands and bootloader recovery.
2. Audit the vendored host/MSC/disk-I/O path for blocking waits, DMA/cache
   placement and two-filesystem support. Preserve SD streaming priority; add
   bounded foreground copy admission and cancellation with explicit ownership.
3. Define small correlated browse/control/status messages in the shared wire
   contract and add round-trip tests before implementing frontend controls.
   Do not add a bulk sample transfer path between the MCUs.
4. Implement create-new temporary output, WAV validation and no-overwrite
   publication, with recovery for disconnect, full card and interrupted power.
5. Validate host failure cases and both firmware builds, then run the physical
   and full-load checks in [HV-042](../hardware-validation.md#hv-042--usb-sample-import).

## Withdrawn implementation

Commit `5d3ba00` implemented an ESP32 MSC host, a mutually exclusive Storage USB
role and chunked UART copying to Daisy. That implementation has been removed:
it occupied the port needed for MIDI and sent bulk sample data over the
inter-MCU link. Its host test results do not validate the Daisy-local target.
Settings ownership from `bd0d255` is retained. There is currently no USB import
menu or Storage role in the firmware.
