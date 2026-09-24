# Isolated SD write/readback firmware

This diagnostic runs on the Daisy from SRAM. It uses only libDaisy system,
USB CDC, SDMMC and FatFS initialization. It does not initialize the codec,
start audio, initialize SDRAM, or run the WaveX engine, recorder, UART link,
storage wrapper or disk/IRQ diagnostic wrappers. System initialization still
starts SysTick, TIM2 and RNG; USB and SDMMC interrupts remain enabled.

The CPU runs at 480 MHz with both caches enabled. SDMMC uses the vendored
STANDARD speed, four-bit bus and no clock power saving. All filesystem objects
and test buffers reside in AXI SRAM. The generated linker script rejects QSPI
sections. Persistent firmware is untouched; reset returns to the QSPI image.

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
