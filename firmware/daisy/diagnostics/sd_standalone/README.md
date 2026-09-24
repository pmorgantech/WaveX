# Isolated SD write/readback firmware

By default this diagnostic runs on the Daisy from SRAM using only libDaisy system,
USB CDC, SDMMC and FatFS initialization. It does not initialize the codec,
start audio, initialize SDRAM, or run the WaveX engine, recorder, UART link,
storage wrapper or disk/IRQ diagnostic wrappers. System initialization still
starts SysTick, TIM2 and RNG; USB and SDMMC interrupts remain enabled.

The CPU runs at 480 MHz with both caches enabled. SDMMC uses the vendored
STANDARD speed, four-bit bus and no clock power saving. All filesystem objects
and test buffers reside in AXI SRAM. The default SRAM linker script rejects QSPI
sections. With the default `load` target persistent firmware is untouched;
reset returns to the QSPI image.

From the repository root, inside the devcontainer:

```sh
make logs-stop
make -C firmware/daisy/diagnostics/sd_standalone load -j$(nproc)
/usr/bin/python3 scripts/bench_sd_standalone.py > logs/sd-standalone.txt
```

The console script also works on the host with system Python. Do not run another
serial reader concurrently. The image waits for `r` over USB before starting and
runs once per SRAM load. Reload to repeat. Restore normal operation with:

```sh
openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
  -c 'init; reset run; shutdown'
make logs-start
```

Each of ten rounds writes and verifies five files:

| Payload | Write chunk | Buffer shift | Initial prefix |
|---|---|---|---|
| 8 MiB | 4096 bytes | 0 | 0 |
| 1 MiB | 512 bytes | 4 | 44 bytes |
| 1 MiB | 512 bytes | 0 | 0 |
| 1 MiB | 512 bytes | 4 | 0 |
| 1 MiB | 512 bytes | 0 | 44 bytes |

The prefix reproduces WAV-like transaction boundaries, not a playable WAV.
Data is deterministic and changes with the round and case. Each file is synced,
closed, unmounted/remounted, reopened, checked for exact length and verified
byte for byte through a freshly poisoned read buffer. Successful files are
removed. Files use exclusive creation (`WXSD000.TMP` through `WXSD999.TMP` in
the card root); existing files are never overwritten. The first failure stops
the suite and leaves its file for inspection. No format or raw-sector writes
are performed. Peak successful-run scratch usage is approximately 8 MiB.

`DONE passed=1` means all 50 cases completed: 120 MiB plus 880 prefix bytes
written and read back. Failure reports the FatFS phase, offset and post-return
HAL/SDMMC state. These registers are not an IRQ-time first-fault capture.
A short passing run does not certify the card, electrical setup or loaded
firmware. SRAM execution, driver wrapping, file allocation, write cadence and
other peripheral activity differ from production. Compare these separately
before attributing a difference specifically to the audio callback.

Bench results and remaining acceptance belong to
[HV-001](../../../../docs/hardware-validation.md#hv-001--sd-card-formatting).

## Production storage comparisons

The same harness can compile the existing production sources, without copying
or changing their implementation:

```sh
# Production disk_read/disk_write and SD IRQ wrappers, vendor mount:
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON -j$(nproc)
# Also use production card detection and mount negotiation:
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON MOUNT=ON -j$(nproc)
# Same configuration, scratch files in the existing recordings directory:
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON MOUNT=ON RECORDINGS=ON -j$(nproc)
```

Run the console script after each load. Boolean options default to `OFF` and
`HARDWARE` to `0` on each Make invocation, even if a previous CMake cache
enabled them. `BUILD_DIR` can
select a separate absolute build directory. The console prints the selected
configuration, actual SD clock register and active SD interrupt priority.
Production mount includes its priority assignment and speed negotiation;
compare the reported clock before treating results as equivalent.

`MOUNT=ON` constructs a DaisySeed only for pin lookup; it does not call its
hardware/audio initialization. The production log ring stores startup messages
but is not drained during the test. The test captures the mounted filesystem
from its open file so remount uses the same filesystem object in either mode.
`WRAPPERS=ON` uses the default production experiment mode (no bounce buffer,
flow-control workaround or extra transfer delay), reports the retained IRQ-time
first failure on error, and rejects a retained SD fault even if file readback
succeeded. `RECORDINGS=ON` requires `/wavex/recordings` to exist and creates no
directory. No option formats the card or overwrites an existing file.

`PROBE=ON` (requires `MOUNT=ON`) replaces the standalone file loop with the
unchanged production `SdWriteProbe` job, compiled with its production `-Os`
setting. It runs the same five cases by repeatedly calling `Pump()` with no
other WaveX jobs. This deliberately uses the production offset-hash pattern,
512-byte read chunks where selected, and its close/reopen sequence without the
extra standalone remount. Here the prefix is **included** in each case's byte
count, matching the debug-console probe: a successful 50-case suite verifies
exactly 120 MiB. The `PROBE` line retains the job's own status and failure phase.

For controlled peripheral/audio comparisons, keep the storage options fixed:

```sh
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON MOUNT=ON RECORDINGS=ON PROBE=ON HARDWARE=0 -j$(nproc)
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON MOUNT=ON RECORDINGS=ON PROBE=ON HARDWARE=1 -j$(nproc)
make -C firmware/daisy/diagnostics/sd_standalone load WRAPPERS=ON MOUNT=ON RECORDINGS=ON PROBE=ON HARDWARE=2 -j$(nproc)
```

- `HARDWARE=0` (default): system/USB/SD only; no Seed peripheral initialization.
- `HARDWARE=1`: normal `DaisySeed::Init(true)` also initializes codec/SAI, SDRAM,
  QSPI mapping and board GPIO, but does not start audio. Direct-SWD startup clears
  stale bootloader metadata so clock initialization is not skipped.
- `HARDWARE=2`: same initialization plus a 48 kHz, 48-frame silent stereo
  callback, with production SAI DMA priorities. No WaveX DSP, sequencer, CV or
  UART services run. Audio stops at suite completion/failure. The final `AUDIO`
  line reports callback count and DWT maximum for the callback body (not the
  complete libDaisy audio ISR); a case with no advancing callbacks rejects the run.

QSPI initialization in modes 1/2 maps the existing flash; it does not program it.
These comparisons use the default SRAM execution. A silent-callback pass is not evidence that
the full loaded WaveX callback meets capacity or SD-soak acceptance.

`HARDWARE=2 CALLBACK_US=250` adds synthetic callback occupancy until the DWT
counter reaches 250 microseconds from callback entry. This diagnostic-only
busy loop touches no WaveX engine state. `CALLBACK_US` defaults to zero on each
Make invocation, accepts integers 0–500, and requires hardware mode 2 when
nonzero. Compare the reported maximum cycles and completed readbacks with the
zero-load control. This isolates interrupt duration, not realistic DSP memory
traffic or electrical loading; it is never linked into production firmware.

`HARDWARE=2 CALLBACK_READ=1` reads internal AXI SRAM; `CALLBACK_READ=2` reads
the mapped QSPI application area. Each callback reads 256 volatile words at
32-byte strides, wrapping over 128 KiB, and reports a checksum and maximum
body cycles. Both modes keep silence output and use fixed, bounded work.
These are read-traffic comparisons, not execution-placement comparisons.
The default is zero (no extra reads). No QSPI writes occur in either callback.

`HARDWARE=2 COLD_ICACHE=ON` invalidates the instruction cache through CMSIS
at each callback entry, forcing instruction refills during storage work.
The data cache stays enabled and its maintenance is unchanged. Compare SRAM
and QSPI builds with the same option; this is a stress reproducer, not a
production cache policy or an assertion that WaveX invalidates its cache.

For an actual execution-placement comparison, `STORAGE=qspi` builds a binary
for the normal Daisy bootloader. This **replaces the persistent application**
when explicitly flashed; `load` rejects it. First preserve the normal binary
and its identity. With the normal application running, inside the container:

```sh
make -C firmware/daisy/diagnostics/sd_standalone build \
  BUILD_DIR=/workspaces/WaveX/firmware/daisy/build-sd-xip \
  STORAGE=qspi HARDWARE=2 WRAPPERS=ON MOUNT=ON RECORDINGS=ON PROBE=ON -j$(nproc)
make logs-stop
python3 scripts/daisy_dfu_trigger.py
dfu-util -d 0483:df11 -s 0x90040000:leave \
  -D firmware/daisy/build-sd-xip/wavex-sd-standalone.bin
/usr/bin/python3 scripts/bench_sd_standalone.py > logs/sd-xip.txt
```

QSPI mode requires `HARDWARE=1` or `2`, preserves bootloader metadata and
reports `execution=qspi`. Code executes from QSPI, initialized data remains
in DTCM, and filesystem buffers remain in AXI SRAM; absolute data addresses
can differ from the SRAM build. After completion, the diagnostic accepts the
same `scripts/daisy_dfu_trigger.py` token as WaveX. Restore the saved normal
binary using the [DFU workflow](../../../../docs/flashing.md), then restart
the loggers. A recovery request during a suite is deferred until it finishes.
