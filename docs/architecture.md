# WaveX System Architecture

**Status**: Canonical architecture document — this file is the single source of truth for system design.
**Last updated**: 2026-09-27 (ESP32-P4-Core-DEV-KIT frontend target, SSI2140/SSI2190 analog parts, AD1938 on VisionSOM SAI1); 2026-09-25 (end-state hardware target and datasheet index in §3.1.1, AD1938 / MCP48CVB28 decisions in §3.3); 2026-09-05 (panel controls / USB port facts in §3.1; Track / Voice / Bank / Sample Pool model 2026-09-04)
**Supersedes**: the former `system-architecture.md`, `communication-protocol.md` and `daisy_devel.md`, which carried mutually contradictory hardware claims (ESP32-S3 vs P4, UART vs SPI link, conflicting pin tables). Deleted; see git history.

When this document and the code disagree, the code wins for *as-built* sections and this document wins for *target design* sections; each section is labeled. Pin assignments live in exactly one place: `firmware/shared/config/pin_config.h`. Hardware feature flags live in `firmware/shared/config/hardware_config.h`. Do not duplicate pin tables into documentation.

---

## 1. Product Vision

WaveX is a modern **sampler / groovebox / drum machine** built around:

- A **8" 1280×800 MIPI-DSI touchscreen** with encoders, a button/pad matrix, and LED feedback — fast, tactile performance workflow (Elektron/MPC-style).
- A **digital sampler engine** on a Daisy Seed (STM32H750, 480 MHz Cortex-M7, 64 MB SDRAM), organized around a target typed oscillator-source boundary: sampler sources are the implemented product core; wavetable sources are a deferred extension that may share PCM storage infrastructure without sharing sampler playback semantics.
- A **per-voice analog signal path** — an SSI2140 VCF per voice and SSI2190 voltage-controlled mixers for per-voice level and mix, driven by CV DACs — for genuinely analog filtering and level control.
- **CV/Gate outputs** for modular integration.
- **Modern editing and DSP**: waveform display, trim/slice, normalize, time-stretch, pitch-shift, and "mangling" effects. **All destructive sample editing/mangling is an offline (non-real-time) render**; the real-time audio path only ever plays back prepared data. See `features/offline-sample-editing.md`.
- A **step/pad sequencer** with song mode as the groovebox core. See `features/sequencer.md`.

### Non-negotiable engineering constraints

1. **The audio callback never blocks.** No SD I/O, no heap allocation, no I2C/SPI transactions, no logging inside the callback.
2. **All bulk data movement is DMA-driven** (audio SAI, SDMMC, inter-MCU SPI, MIPI-DSI) with explicit cache/alignment discipline (§7).
3. **Sample editing is offline.** DSP that cannot be guaranteed to complete within the audio block budget runs as a background render job, never in the real-time path.
4. **The inter-MCU wire contract is centralized** in `firmware/shared/spi_protocol/protocol.h` and covered by round-trip tests.

---

## 2. System Overview (as-built)

Dual-MCU split, each processor doing what it is best at:

```
┌──────────────────────────────┐          ┌──────────────────────────────────┐
│  ESP32-P4 "Frontend"         │          │  Daisy Seed (STM32H750) "Backend"│
│  ESP-IDF 5.5.1 / FreeRTOS    │   UART   │  libDaisy v8.1.0 (bare-metal)    │
│                              │ 4 Mbaud  │                                  │
│  • LVGL 9.5 touchscreen UI   │ UART1 ↔  │  • Audio engine @48 kHz          │
│    (1280×800 MIPI-DSI+GT9271) │◄────────►│  • Sample streaming from SD      │
│  • Encoders (PCNT), TCA8418  │  UART4   │    (SDMMC + FatFs)               │
│    button matrix, LED drivers │         │  • 64 MB SDRAM sample RAM        │
│  • MIDI (UART DIN + USB)     │ (SPI link│  • CV outputs (VCF/VCA/CV-Gate)  │
│  • Sample browser / metadata │ wired but│  • 8-ch audio codec (planned)    │
│  • Presets & settings        │ disabled)│  • Metrics, heartbeat, profiling │
└──────────────────────────────┘          └──────────────────────────────────┘
```

**Division of responsibility**

| Concern | Owner | Rationale |
|---|---|---|
| UI, navigation, waveform display | ESP32-P4 | PSRAM + PPA + MIPI-DSI bandwidth |
| MIDI I/O | ESP32-P4 | USB device/host + DIN UART; forwards notes over the inter-MCU link |
| Sample storage (SD card) | Daisy | Audio engine streams directly; no sample data crosses the SPI link during playback |
| Real-time audio, voices, mixing | Daisy | Deterministic bare-metal loop, FPU, SDRAM |
| CV/Gate + analog voice control | Daisy | Generated at the 1 kHz control tick, phase-aligned with audio |
| Offline sample rendering | Daisy (SD→SD) | Data locality; see `features/offline-sample-editing.md` |
| Sequencer clock & event engine | Daisy (target) | Timing must be sample-accurate; UI only edits patterns |

The **file browsing model** follows from the storage split: the SD card is on the Daisy, so the ESP32 browses it remotely via `MSG_BROWSE_REQ`/`MSG_BROWSE_RESP` (paginated directory listings with WAV metadata), and requests auditioning/loading by path or index.

---

## 3. Hardware Architecture

### 3.1 Boards and major components (as-built)

| Component | Part | Interface | Status |
|---|---|---|---|
| Frontend MCU | ESP32-P4 (Waveshare ESP32-P4-WIFI6, 16 MB flash, PSRAM hex-mode @200 MHz) | — | working |
| Display | 8-DSI-TOUCH-A, JD9365, native 800×1280 / landscape 1280×800 | MIPI-DSI 2-lane | configured; new-panel bench gate open |
| Touch | GT9271 capacitive via GT911 driver | I2C0 (shared with backlight and keypad) | configured; five-contact software limit, bench gate open |
| Button matrix | TCA8418 | BSP I2C bus (shared with touch) + INT | logical key map and interrupt/FIFO adapter implemented; polling fallback retained; physical validation HV-011 open |
| Encoders | 2× PCNT quadrature (PEC11R, nav); 4× RV112FF 20 kΩ endless pots via MCP3208 | PCNT / SPI2 | PCNT unit 1 working (the bench encoder); MCP3208 driver/calibration/bindings implemented (2.P.4), HV-013 open |
| LEDs | 2× TLC5947 chained, **temporary bench driver**; PCA9956B is the end-state part (§3.1.1) | SPI2 DMA, `panel_task` only | implemented (2.P.3), HV-012 open; chip-independent frames, PCA9956B stub for later board |
| MIDI | DIN via UART2 @31250 (compiled out until the receiver is rewired to the new pins, 2.P.5); USB MIDI device or host (saved Settings → MIDI choice, applied after restart) on the USB 2.0 **HS** OTG controller — the board's 4-pin USB connector, independent of the USB-Serial/JTAG flash port | UART / USB HS | USB note input implemented; clock/transport output ports and route implemented (2.P.5), HV-014 open; Daisy clock generation, external-clock ingest and SPP implemented; physical sync unverified |
| Backend MCU | Daisy Seed rev (STM32H750, 480 MHz, 64 MB SDRAM, 8 MB QSPI) | — | working |
| Audio codec | Built-in (stereo in/out, 24-bit) | SAI1 | working |
| Multi-channel audio codec | AD1938 (selected 2026-09-25): 8 mono outputs, 2 mono inputs used | SAI (TDM) audio + SPI control | target; not fitted; SAI instance on Daisy open (§3.3) |
| SD card | microSD, SDMMC via libDaisy `SdmmcHandler` + FatFs | SDMMC | working (SPI-SD legacy code still in tree) |
| CV DACs | 4× MCP48CVB28, 8-channel 12-bit each (32 CV); may grow to 6–8 devices | SPI | target; disabled MCP4728 I2C prototype remains in code (§3.3) |
| Inter-MCU link (live) | UART @ 4 Mbaud, framing in `firmware/shared/uart_protocol/` | UART1 (ESP) ↔ UART4 (Daisy) | working — carries **all** inter-MCU traffic |
| Inter-MCU link (SPI) | SPI: **Daisy master / ESP32 slave**, mode 0, software CS, ATTN line ESP → Daisy (`WAVEX_ESP_ATTN_OUT` / `WAVEX_DAISY_ATTN_IN`) | SPI1 (Daisy) / SPI3_HOST slave (ESP) | wired but **compiled out** (`WAVEX_SPI_LINK_ENABLED=0` in `link_config.h`); revival requires bench re-validation |

### 3.1.1 End-state hardware target (target design, 2026-09-25)

The parts the product is being designed around, independent of what is on the
bench today. The backend runs on the Daisy Seed now and moves to the
VisionSOM-RT1176 later ([migration plan](rt1170-migration.md)); the backend
peripheral set below is the same on both. Local datasheets are in
[`hardware/datasheets/`](../hardware/datasheets/), indexed with revisions and
sources in [`hardware/docs/index.md`](../hardware/docs/index.md).
Interfaces are named by function; pin and bus-instance assignments stay in
`pin_config.h`.

**Frontend (ESP32-P4)**

| Function | Part | Interface | Datasheet |
|---|---|---|---|
| Frontend MCU | Waveshare **ESP32-P4-Core-DEV-KIT** carrier (vendor lists 32 MB flash, 32 MB PSRAM); the ESP32-P4-WIFI6 remains the bench board until Core bring-up | — | [ESP32-P4](../hardware/datasheets/ESP32-P4_datasheet.pdf), [Core carrier schematic](../hardware/datasheets/ESP32-P4-Core-DEV-KIT_schematic.pdf) |
| Endless pots | 4× Alpha RV112FF 20 kΩ dual-wiper, read by one MCP3208 (8 ch, 12-bit) | SPI | [RV112FF](../hardware/datasheets/RV112FF.pdf), [MCP3208](../hardware/datasheets/MCP3204_MCP3208.pdf) |
| Navigation encoders | 2× quadrature encoder (PEC11R on the bench) | PCNT | [PEC11R](../hardware/datasheets/PEC11R.pdf) |
| Inter-MCU link | UART to the backend | UART | — (framing in `firmware/shared/uart_protocol/`) |
| Display + touch | Waveshare 8-DSI-TOUCH-A, 1280×800 (JD9365 panel, GT9271 touch) | MIPI-DSI 2-lane + I2C | [outline drawing](../hardware/datasheets/8-DSI-TOUCH-A_dimensions.pdf); controller datasheets not held |
| USB MIDI | ESP32-P4 USB 2.0 HS OTG connector (device or host) | USB | ESP32-P4 datasheet |
| DIN MIDI in/out | Opto-isolated input and buffered output on GPIO | UART @ 31250 | part not yet chosen |
| Buttons | TCA8418 keypad scanner | I2C + INT | [TCA8418](../hardware/datasheets/TCA8418.pdf) |
| LED indicators | PCA9956B 24-ch constant-current driver (replaces the temporary TLC5947 chain) | I2C | [PCA9956B](../hardware/datasheets/PCA9956B.pdf) |

**Backend (Daisy Seed today, VisionSOM-RT1176 later)**

| Function | Part | Interface | Datasheet |
|---|---|---|---|
| Backend MCU (current) | Daisy Seed (STM32H750) | — | not held; see Electro-Smith hardware docs |
| Backend MCU (target) | SoMLabs VisionSOM-RT1176 (i.MX RT1176) | — | [VisionSOM](../hardware/datasheets/VisionSOM-RT117x_Datasheet_and_Pinout.pdf), [RT1170 datasheet](../hardware/datasheets/IMXRT1170BCEC.pdf), [reference manual](../hardware/datasheets/IMXRT1170RM.pdf), [errata](../hardware/datasheets/ES_IMXRT1170BCE.pdf), [hardware design guide](../hardware/datasheets/MIMXRT1170HDUG.pdf) |
| Inter-MCU link | UART to the frontend | UART | — |
| Sample storage | microSD | SDMMC 4-bit on Daisy; USDHC or SPI on VisionSOM (open) | — |
| Audio codec | AD1938: 8 mono outputs, 2 mono inputs (one of its two ADC pairs) | SAI1 TDM audio + SPI configuration | not held — [Analog Devices](https://www.analog.com/media/en/technical-documentation/data-sheets/ad1938.pdf) |
| CV DACs | 4× MCP48CVB28 (8 ch, 12-bit, volatile) = 32 CV for analog filter and mix circuitry; expandable to 6–8 devices | SPI | [MCP48CXBX4/8 family](../hardware/datasheets/MCP48CXBX4_8.pdf) |
| Voice filter (likely) | SSI2140 multimode VCF, one per voice; exponential cutoff control, linear current-controlled resonance VCA | CV from DACs | [SSI2140](../hardware/datasheets/SSI2140.pdf) |
| Voice level and mix (likely) | SSI2190 6-into-1 voltage-controlled mixer; linear current control per channel, paralleled current outputs | CV from DACs | [SSI2190](../hardware/datasheets/SSI2190.pdf) |

[TLC5947](../hardware/datasheets/TLC5947.pdf) is kept for the temporary bench
LED backend only. The Core carrier pin profile, keypad interrupt path and
PCA9956B driver work are on the unmerged `feat/esp32-p4-core` branch; develop's
`pin_config.h` still describes the WIFI6 bench board. That branch also carries
older part choices (5" HX8394 panel, 10 kΩ pots, MCP48CMB28) that this section
supersedes. Datasheets not yet in the repo (AD1938, Daisy Seed, JD9365,
GT9271, DIN MIDI optocoupler) are listed in
the [datasheet index](../hardware/docs/index.md).

### 3.2 Authoritative configuration files

- **Pins**: `firmware/shared/config/pin_config.h` (both MCUs, one file).
- **Feature flags / peripheral config**: `firmware/shared/config/hardware_config.h` (e.g. `WAVEX_DAISY_SD_CARD_BACKEND`, SD bus width/speed, PCM1690 TDM settings).
- **Link tunables**: `pin_config.h` bottom section (`WAVEX_ESP_SPI_HOST`, ring sizes) and `link_config.h`.

Older documents (README pin tables, `system-architecture.md`, `daisy_devel.md`) contained multiple mutually contradictory pin maps (UART vs SPI link, ESP32-S3 vs P4, three different ESP32 pin tables). They are superseded; **never copy pin numbers into docs again**.

### 3.3 Open hardware decisions (must be resolved — tracked in roadmap)

1. **Backend peripheral target (2026-09-24, confirmed 2026-09-25)**: the
   audio codec is **AD1938**, replacing the earlier PCM1690 plan. It provides
   eight DAC channels (eight mono outputs) and four ADC channels; WaveX uses
   **two mono inputs (one stereo pair)** and leaves the other pair unused. Audio
   is TDM over **SAI1**, configuration over **SPI**; no I2C. See
   [Analog Devices AD1938](https://www.analog.com/en/products/ad1938.html).
   **PCA9956B is the frontend I2C LED driver**, not an audio codec.
   CV control uses **four MCP48CVB28** devices (eight channels, 12-bit, SPI,
   **no nonvolatile memory**; 32 CV channels) driving the analog filter and mix
   circuitry, with room to expand to **six to eight devices** (48–64 channels).
   MCP48CMB28 is the corresponding **MTP-memory** version and is not the
   target. See [Microchip CVB28](https://www.microchip.com/en-us/product/mcp48cvb28).
   **AD1938 plus MCP48CVB28 requires no backend I2C.** The disabled Stage A
   MCP4728 option would still require I2C if revived.
   **SAI1 on the VisionSOM-RT1176 is the target** for the AD1938 (decided
   2026-09-27); it is the block expected to carry 8-slot TDM
   ([migration plan](rt1170-migration.md)). The Daisy keeps its onboard stereo
   codec on its own SAI1 and is not the AD1938 host.
   Still open: (a) confirm 8-slot TDM on RT1176 SAI1 against the reference
   manual; (b) SPI bus/chip-select sharing
   between AD1938 and the CV DAC chain, and the DAC count beyond four; (c)
   codec clocking and board connectivity; (d) **SD interface on VisionSOM** —
   USDHC or SPI. None of this enables analog firmware or closes Phase 3.
2. **Radio**: ESP32-P4 has **no built-in WiFi/Bluetooth** (the WIFI6 bench board pairs an ESP32-C6 over SDIO; check the Core carrier schematic before assuming any radio there). Older docs saying "WiFi/Bluetooth (disabled)" on the P4 were wrong. Decide whether the C6 is ever used (e.g. Ableton Link, sample transfer) or explicitly out of scope.
3. ~~**ESP32 flash partition table** rework~~ **Done** (roadmap 0.2.2): full 16 MB mapped, factory + two 4 MB OTA slots, vestigial "samples" partition dropped. Flash+boot verification on hardware still pending.
4. **Analog voice count and CV-per-voice** (affects DAC count, TDM slot mapping, panel space): current plan is 8 voices × (cutoff, resonance, left level, right level). With the SSI2190 as the level/pan stage, each voice takes one mixer channel per bus (left, right) driven straight from its own DAC channel, so the per-voice set becomes cutoff, resonance, left and right level — 32 CV, exactly four MCP48CVB28 — and four SSI2190 (two per bus). Details in [analog voice board §3](features/analog-voice-board.md). Confirm before PCB.
5. **Analog parts (likely, 2026-09-27)**: SSI2140 per-voice VCF and SSI2190 voltage-controlled mixers replace the SSI2144/SSI2164 plan. Control mapping validated on the SSI2144/SSI2164 prototype does not transfer; see [analog voice board §3](features/analog-voice-board.md).

---

## 4. Firmware Architecture (as-built)

### 4.1 Repository layout

```
firmware/
├── esp32/                  # ESP-IDF 5.5.1 project (target: esp32p4)
│   ├── main/               # app entry, tasks, inter-MCU client
│   │   ├── links/          # esp_uart_link (live), esp_spi_link (compiled out)
│   │   ├── comm/           # packet_router, statistics, ICommInterface
│   │   └── inter_mcu.cpp   # facade over link + router (large; slated for split)
│   ├── components/ui/      # navigator/page/softkey UI framework + pages
│   └── managed_components/ # lvgl 9.5, esp_lvgl_port, jd9365_8, gt911, p4 BSP
├── daisy/                  # CMake + arm-gcc project (libDaisy v8.1.0, DaisySP)
│   └── src/
│       ├── audio/          # audio_engine (callback, streaming, q15 pipeline), voice_manager
│       ├── comm/           # daisy_uart_link (live), daisy_spi_link (compiled out), msg handlers
│       ├── storage/        # sd_sdio, fs_browse
│       ├── metrics/ profiling/  # CPU load, DWT cycle counters
│       ├── memory.h        # SDRAM sample RAM manager (slab + extent allocator)
│       ├── sampler.hpp cv_bus.hpp timebase.hpp
│       └── main.cpp        # init + cooperative main loop
└── shared/
    ├── spi_protocol/       # WIRE CONTRACT: protocol.h/.cpp (+ tests in shared/tests)
    └── config/             # pin_config.h, hardware_config.h, link/logging config
```

### 4.2 Daisy backend runtime model

Bare-metal cooperative model — **three execution contexts**, fixed priorities, no scheduler:

1. **Audio callback** (highest priority, DMA-driven, 48 kHz / block 48 = 1 ms): pulls decoded q15 frames from the ring buffer, mixes voices, updates meters, advances the 1 kHz control tick (envelopes, LFOs, CV staging). Never blocks (§1).
2. **Main loop** (`main.cpp`): UART link servicing, message dispatch, `PumpWavIO()` (SD streaming producer), underrun logging, metrics, and (future) offline render jobs — all cooperative, chunked, and preemptible by audio DMA interrupts.

3. **Sequencer context** (roadmap 2.S; [design](features/sequencer-context.md)):
   a PendSV handler at priority 7, between the two above. The callback pends it
   as its last action; it prepares the next block's sequencer operations into a
   two-slot ring the callback reads. As built (S2) it publishes empty blocks
   and keeps the timing counters; the transport, scheduler, Patterns, arp
   generation, recorder and gate timing move into it in S3/S4. Until then they
   still run in the callback. Resolution, admission and rendering stay there.
   Still bare-metal, so the RTOS rationale below is unchanged.

Key subsystems:

- **Resident reconstruction**: oscillator-owned Interpolated/Held is captured in
  immutable triggers and applies on the next note. Both use the same Q24 rate/pitch
  accumulator; held reads one source frame. EII filtering/resampling/companding is
  foreground-only, with a separate replacement buffer and Undo. See
  [offline editing](features/offline-sample-editing.md) and
  [Voice reconstruction](features/voice-model.md#oscillator-reconstruction-2026-09-29-bench-acceptance-open).
  Hardware performance/listening acceptance remains open in HV-043.
- **Sample streaming**: triple-buffered SD read slots with ready/consumed flags; `PumpWavIO()` refills while the callback drains; conversion (mono/stereo → output mode, resampling via the fixed-point linear interpolator in `linear_resampler.hpp`) happens in the pump path, not the callback's per-sample loop; `rb_push_frames()` batches ring-buffer writes with minimal barriers.
- **Sample RAM**: `memory.h` slab (32 B–1 KB classes) + extent (16 KiB pages) allocator over a 60 MB arena; the final 4 MiB contains the Sample Registry, foreground WXI document, Voice Pool and offline-render scratch. `sdram_layout.h` is the single ownership map. Stats report the complete reserved pool to the UI via `MSG_STATUS_RESPONSE`/`SampleMemStatusMessage`.
  Resident WAV loads run as foreground `SampleLoadJob` phases, with at most
  4 KiB of payload read per main-loop pass through aligned AXI SRAM scratch.
  The file and allocation remain job-owned until the complete PCM, sidecar
  and file close validate; only then does the Pool receive a playable identity.
  Note/control/clock dispatch continues between passes. Conflicting storage
  jobs and streamed audition are rejected while loading, and terminal status
  survives UART backpressure. Individual card-operation latency still needs
  physical validation; a chunk budget is not a bound on a failing SD card.
  Sequencing reserves one fixed allocation from that arena for its immutable
  prepared-zone handoff; it remains allocated across Sample Pool resets and
  is included in allocator usage. See features/sequencer.md for ownership.
- **Profiling**: DWT cycle counters (`profiling/`), `PROFILE_SCOPE` macros behind `WAVEX_PROFILING_ENABLED`, CPU load min/avg/max reported in heartbeats. Optional `WAVEX_PROFILE_CALLBACK_DETAIL` adds bounded same-block stage/IRQ snapshots and a diagnostic RAM vector overlay; normal images keep their original vectors. See [profiling limits and timing ownership](performance_monitoring.md).

**Why bare-metal, not an RTOS (decision, 2026-07-07).** The Daisy backend runs no RTOS by design, and musical timing *depends on* that choice rather than being limited by it:

- **The timebase is the audio DMA clock, not a software scheduler.** The SAI/DMA block-complete interrupt fires the callback every 48 samples at a hardware-derived rate; the 1 kHz control tick and all sequencer events are counted in audio *frames* (`frame = tick × frames_per_tick`, placed at a sample offset within the block), so they are sample-accurate and phase-locked to the audio they trigger (§5.1). A FreeRTOS SysTick is a *separate* clock domain and would beat against the SAI clock, reintroducing exactly the drift the frame-counting design eliminates — the same failure class as the 44.1 kHz regression (`dma-timing-review-2026-07-03.md` Finding 1).
- **Two priority levels don't need a scheduler.** The workload is audio (DMA IRQ) vs. everything-else (main loop) — the foreground/background split above. An RTOS earns its keep with many concurrent, I/O-bound tasks across several preemption levels; the Daisy has exactly one hard-real-time thread.
- **Hand-off is lock-free, and must stay that way.** Audio↔main state passes single-writer-per-field with release/acquire atomics (`__atomic_store_n(..., __ATOMIC_RELEASE)`); multi-field updates use complete snapshots with explicit slot ownership, not concurrent mutation of callback-visible records. Sample retirement waits for a generation-specific callback acknowledgement; timeout preserves the sample storage. The audio callback must **never** block on a mutex (priority inversion → xrun), so sequencer Pattern replacement exchanges owned buffers and ordinary edits publish dirty steps/rows at a safe boundary, without a lock. That is both safer and cheaper than an RTOS mutex here.
- **The real risk is CPU budget, which an RTOS only worsens.** The timing failure mode is a callback exceeding its 1 ms budget (xrun), not scheduler jitter; it is measured continuously via DWT (§4.2 Profiling, §5.1). Context-switch and tick-ISR overhead would eat into that budget, not protect it.

The ESP32 frontend *does* run FreeRTOS (§4.3) — correct there, because it juggles many I/O-bound tasks (UI, link, input). The asymmetry is intentional: RTOS where there is genuine task concurrency, bare-metal foreground/background where there is one real-time thread. **Do not add an RTOS to the Daisy image.**

Waveform envelope scans are background main-loop work after streaming refill.
They retain partial columns and a single unsent packet, yield within a fixed
PCM-read budget, and admit small packets only when the selected link's TX is idle. This bounds
waveform queue occupancy without changing the audio callback or DMA ownership.
See [waveform transfer scheduling](features/inter-mcu-protocol.md#waveform-transfer-scheduling-as-built)
for the representation, cache handoff and verification limits.

#### Card saves and formatting (as-built)

SD saves and formatting remain Daisy foreground responsibilities. Voice
WXI, Pattern WXCF and CV calibration saves call the shared
`storage/card_space.hpp` admission helper before directory creation or file
creation/truncation. FatFs reports free clusters; admission rounds the complete
file size up to clusters and reserves four more for directory/temp/rename
entries, without counting an existing destination as reclaimable. Query failure
rejects the save. Write, close and rename errors still need checking: admission
is not a guarantee against subsequent I/O failure. A first `f_getfree` may scan
the FAT; saves stop streamed audition before this potentially long foreground
operation. Resident Track playback uses RAM and remains available.

Settings > Storage formatting is an explicit maintenance operation. The Daisy
owns a one-use confirmation tied to the observed card generation and a
60-second expiry. It refuses active Voice or Pattern jobs, stops audition
and transport, and waits for callback acknowledgement that Track voices have
stopped before unmounting. `f_mkfs` is synchronous foreground work: the audio
interrupt remains live, but link and foreground CV servicing can pause. The
backend sends an accepted state before starting; the UI polls for the retained
result and never retries erasure automatically. A timeout/reboot must not be
interpreted as success. Mount failure never causes automatic formatting.

The SD bus defaults live in `firmware/shared/config/hardware_config.h`.
The 2026-09-18 format bench required conservative settings after CRC/timeout
failures despite successful mount/read probes. Format/folder creation and
Pattern save/reboot/reload passed with the fallback; sustained streaming and
write-soak acceptance remain open in [HV-001](hardware-validation.md#hv-001--sd-card-formatting).

Formatting creates the content roots in `storage/card_layout.hpp`, matching
[the card layout](features/track-and-patch-model.md#33-persistence-wxv-over-wxcf) plus the
Pattern directory. It erases all card data, including the calibration file;
resident PCM and runtime settings remain in memory, but their saved backing
files are gone. Directory/remount failure reports failure even if erasure
succeeded. Full-card, real-panel and destructive format/reboot behavior still
require the roadmap bench checks. See the
[card protocol](features/inter-mcu-protocol.md#card-maintenance) for recovery.

### 4.3 ESP32 frontend runtime model

FreeRTOS tasks:

- **UI task**: LVGL handler loop (~30 FPS), deferred-update pattern for data arriving from other tasks (never call LVGL off the UI task — see `ui-architecture.md`).
- **UART link task** (`esp_uart_link`, default selection): drains the ESP-IDF driver's RX ring, scans framed packets, and pumps queued TX into its software TX ring. The driver is interrupt-driven rather than GDMA-backed.
- **Experimental SPI slave task** (`esp_spi_link`): selected instead of UART for the SPI experiment; it owns DMA descriptors and READY signaling.
- **Input tasks**: PCNT encoder polling, TCA8418 keypad FIFO polling.

Full task inventory (as-built, 2026-08-29). The guide requires name, priority,
stack, affinity and blocking behaviour to be written down; these were previously
only inline magic numbers:

| Task | Prio | Stack | Core | Blocks on | Notes |
|---|---|---|---|---|---|
| `main` (app_main) | 1 | 32768 | 0 | 1 s delay loop | Logs heap every 60 s; otherwise idle |
| `uart_link` | 6 | 16384 | any | driver event queue, 10 ms timeout | Default link; woken on TX by a queue marker |
| `spi_slave` | 5 | 16384 | any | DMA result, repeated 50 ms wait | SPI selection only; timeout retains descriptor ownership |
| `ui_task` | 2 | 16384 | 1 | 32 ms delay | Takes the LVGL port lock per input event |
| LVGL port task | 4 | 16384 | any | esp_lvgl_port | Owns the tick and the display; created by the BSP |
| `panel_task` | 5 | 4096 | any | 2 ms delay; LED DMA completion | Owns PCNT polling and SPI2; changed LED frames checked every 20 ms |
| `tca8418_task` | 5 | 4096 | 1 | INT notification / 100 ms safety poll | Bounded FIFO service; 10 ms fallback if INT registration is unavailable (HV-011) |
| `din_midi` | 5 | 4096 | any | UART read, 100 ms timeout | Bounded so it can observe a stop request |
| `usb_midi` | 5 | 4096 | any | semaphore / 1 ms | Device mode, woken by TinyUSB |
| `usb_midi_host` | 5 | 4096 | any | 1 RTOS tick | Host mode, sole owner of IDF host library/client and transfer state |
| `log_drain` | 1 | 3072 | any | 20 ms delay | Drains the log ring to the console |
| `scrshot` | 3 | 4096 | any | UART read, 200 ms | Debug builds only |
| TinyUSB device | esp_tinyusb default | — | — | USB events | Calls `tud_midi_rx_cb` |
| esp_timer task | 22 | — | 0 | timer queue | Shared; keep callbacks short (guide §11) |

The HS OTG controller runs exactly one MIDI role per boot. Settings → MIDI
stages and saves Device/Host in the frontend's NVS; Device is the default.
The application main loop owns NVS writes, and the UI polls synchronized
saved/active/connection values. Changing the saved role requires restart;
there is no live stack handover or automatic fallback after host startup failure.
The device-mode TinyUSB tasks are absent in host mode. The host worker pumps
both IDF library and client events, handles one RX transfer and one queued
clock packet per pass, and releases admitted held notes on disconnect/fault.
IDF allocates the fixed reusable USB transfer buffers and owns their DMA/cache
maintenance. See [USB MIDI roles](features/panel-controls.md#usb-midi-port-roles-2026-09-23)
and HV-035 for supported adapters, power checks and remaining acceptance.

**As built — USB sample import (2026-09-27):** Daisy owns the USB mass-storage
host, source filesystem and local copy into its SD card. ESP32 retains its
OTG MIDI role and provides Settings → Storage → USB import. Only browser/control
requests and progress/results cross the MCU link. Browsing and filesystem
preparation/publication use an idle stop/ack lease. Prepared sector maps permit
resident playback during a foreground, single-sector USB/SD DMA copy; streamed
audition and competing storage work remain excluded. USB uses an aligned
non-cacheable D2 buffer; SDMMC uses a dedicated cache-maintained AXI buffer.
Transfer failures reset/quarantine the affected controller until reboot.
Physical port/power, CDC coexistence, copy/recovery and headroom acceptance remain
in [HV-042](hardware-validation.md#hv-042--usb-sample-import).
See [USB import](features/usb-sample-import.md) for limits and ownership.

`panel_task` retains the PCNT 2 ms polling cadence and consumes accumulated
counts. ESP-IDF limit watch points extend the hardware count with its IRAM-safe
ISR; polling never clears a running counter. Edge accounting across limits and
flash-cache-disabled periods remains a bench gate (HV-034). LED publication is a fixed-size
copy under a short SMP lock. The task releases that lock before DMA, and a
one-second stale UI heartbeat forces BLANK. No page or UI task performs LED I/O.

**Lock order is LVGL → selected link mutex.** UI-task code takes the LVGL port
lock and then sends over the link. Link dispatch releases the queue mutex before
calling application handlers. Comm callbacks running on either link task must
never touch LVGL; they stage data behind an atomic flag and let the owning page
draw it.

Known architectural debt (from the 2026-06-26 assessment, still valid): event/callback fan-out ownership is split across `inter_mcu`, `PacketRouter`, `ListenersManager`, and `StatisticsManager` — one owner must be chosen; raw packed wire structs leak into UI code — wrap in encode/decode helpers.

### 4.4 Shared protocol

See `features/inter-mcu-protocol.md` for the message catalog. Every message struct lives in `firmware/shared/spi_protocol/protocol.h` regardless of transport. Transport status (**as-built; decision recorded 2026-07-05**):

- **UART is the transport of record.** All inter-MCU traffic — heartbeat, meters, status, browse requests/responses, wave-preview chunks, note on/off, sample load/control — runs over UART1 (ESP32) ↔ UART4 (Daisy) at 4 Mbaud, using the framing in `firmware/shared/uart_protocol/uart_protocol.h` (0xA5/0x5A markers, 16-bit length, CRC16-CCITT, 16-bit sequence numbers) with `protocol.h` structs as payloads. Daisy UART4 uses independent continuous RX DMA1 Stream 5 and asynchronous TX DMA2 Stream 4 through the WaveX-owned `uart4_dma_transport`; this bypasses libDaisy v8.1.0's single-operation UART DMA scheduler (upstream issue #653). The ESP32 legacy UART driver is interrupt/ring-buffer driven. New messages target this link.
- **SPI is an opt-in compile-time experiment; UART remains the default.** The shared selector in `firmware/shared/config/link_config.h` now selects startup, routing, sends and service on both MCUs and derives DMA enablement. Both images must be rebuilt and flashed together. SPI retains Daisy-master/ESP32-slave roles and READY ownership; it carries the existing length-bearing UART codec inside fixed DMA slots so exact command lengths survive. There is no automatic fallback. [SPI notes](spi-notes.md#retained-transport-contract) define the lifecycle and record experiment evidence; the production transport decision still requires the remaining bench gates.
- The pre-2026-07-05 revision of this section stated the opposite ("SPI active, UART legacy"); see `docs/code_review_20260705.md` finding C4 for the correction trail.

Daisy RX bytes are copied from DMA into one of two fixed CPU D2 pending
buffers. A bounded IRQ-masked handoff detaches the completed span; foreground
scanner append/compaction and CRC parsing run with audio interrupts enabled.
The IRQ cannot reuse the detached buffer until the foreground releases it.
DMA storage and cache maintenance remain owned by `uart4_dma_transport`.

### 4.5 Hybrid link (target design, not implemented)

The authorized Stage A follow-up keeps controls, confirming replies and liveness
on UART, with waveform data and meters on SPI.
[Hybrid link design](features/hybrid-inter-mcu-link.md) defines the routing,
single receive-dispatch owner, diagnostic interval constraints and session/soak
gates. Both the source default and hardware remain UART; this proposal does
not change the as-built selection above.

---

## 5. Real-Time Audio Engine (as-built + target)

### 5.1 Timing budget (as-built)

| Parameter | Value |
|---|---|
| Sample rate | 48 kHz |
| Block size | 48 samples → **1.0 ms callback period == 1 kHz control tick** |
| Control tick work | envelopes, LFOs, mod matrix, CV staging, meter accumulation |
| CPU load target | < 70% worst observed callback for normal continuation; ≥ 80% with callback features remaining activates the backend chip-upgrade path. Measured from raw DWT cycles at the target block size; see `performance_monitoring.md` |

The 1-block = 1-ms identity is a deliberate design invariant: the control tick is derived from the audio callback, so CV, modulation, and sequencer events are inherently phase-locked to the audio stream. Any change to block size must preserve an integer-ms tick or introduce a proper tick divider — `timebase.hpp` now enforces this with a `static_assert`. Because the tick is derived from the audio DMA clock rather than a software scheduler, no RTOS is used or needed on the Daisy — see §4.2 "Why bare-metal, not an RTOS" for the full rationale. (The engine briefly ran at 44.1 kHz, silently making the "1 kHz" tick 918.75 Hz; found and reverted 2026-07-03 — `dma-timing-review-2026-07-03.md` Finding 1.) Non-48 kHz WAV content is rate-converted at playback: the streaming/audition path resamples in `PumpWavIO`, and RAM-resident samples use playback-rate compensation (`VoiceTriggerParams::sample_rate_hz` scales `VoiceInstance::increment` by native/engine rate).

Pattern persistence uses a separate foreground FatFs job and one engine-lifetime
exchange buffer. That buffer rotates with the callback-owned committed and edit
buffers on install/launch; completion returns exclusive foreground ownership of
the outgoing buffer. The edit mirror refreshes stale steps/rows on demand; see
[Pattern ownership](features/sequencer.md#4-edits-and-protocol). The shared pattern model owns steps
and groove settings; tempo and Track instruments remain session-owned.
Capture/load ownership and the WXCF format are specified in
[sequencer.md](features/sequencer.md#pattern-files-as-built).

### 5.2 Voice architecture (target — partially implemented)

The target has `WAVEX_NUM_VOICE_INSTANCES` runtime voice instances (8 today, measured; one
constant in `hardware_config.h`, independent of the analog board's fixed 8). A
**voice instance** (`VoiceInstance`) is an allocated renderer, not a saved sound or UI entity. A note or
sequencer event is addressed to a Track, resolved through that Track's
Voice — one sample-player oscillator feeding one filter and an amp,
with three envelopes, two per-voice LFOs and a mod matrix
(`features/track-and-patch-model.md` §3) — and only then allocated a voice instance:

```text
note / step -> Track -> Voice -> oscillator -> filter -> amp/pan -> voice instance buffer -> output sink
```

An asset's PCM encoding does not determine its oscillator behavior. Sampler and
wavetable sources therefore remain distinct types behind a common source
boundary:

| Source | PCM contract | Runtime behavior | Residency |
|---|---|---|---|
| **Sampler** | Arbitrary-length recording | Region start/end, one-shot or user loop, playback-rate pitch; multisample zones and velocity/round-robin selection | Short assets resident; long assets may stream |
| **Wavetable** | Validated fixed-length single-cycle frames | Phase accumulator wraps one cycle; table position scans and interpolates between frames | Whole table resident before note-on |

Both source types feed the same downstream voice processing (gain, filter,
envelopes, modulation, routing), but source-specific state and modulation do not
leak into one another. In particular, a wavetable is not represented as a
sample Zone with a very short loop, and arbitrary sample loop markers do not
become wavetable frame metadata. The complete boundary and its real-time rules
are in `features/oscillator-sources.md`.

The sampler implementation targets a single Sample oscillator (streamed or
RAM-resident) per Voice, plus the common filter/envelope/modulation path.
The Voice has no oscillator type field. Optional VA, noise, and wavetable
sources remain deferred and none is part of the current roadmap phase.

**Implementation status (as-built sampler path):** the RAM sampler admits
whole musical notes, including up to four layers,
against the configured eight-channel budget. Native stereo consumes two channels;
explicit Mono consumes one. Stable group identities scope stealing and release.
Same-frame sequencer events plan from immutable zone metadata first, then copy
parameters/apply locks/initialize only layers that survive admission. Different
sample offsets remain separate batches. The foreground note queue publishes
compact routed presses with FIFO source/pitch identities, so layer fan-out does
not consume queue entries. Live releases preserve original ownership across
stealing and routing changes and cannot release sequencer groups. Immutable
prepared maps carry Voice allocation defaults or an explicit Track override.
Mono keyboard fallback uses a separate bounded held-key ledger, never render-slot
identity. Policies persist in WXI/Project records with explicit legacy defaults;
see the [allocation model](features/project-menu-and-voice-model.md#voice-and-kit-allocation-policy).

Each renderer supports region/loop markers, fades, native-rate compensation,
pitch, SVF/ladder filtering, three envelopes, two LFOs and the modulation matrix.
The callback receives prepared state through bounded handoffs and performs no
storage or peripheral I/O. Concurrent streamed voices, VA/noise and wavetable
sources remain unimplemented; the SD audition stream is separate and singleton.
Melodic Pattern rows add four note lanes per step with musical-tick gates and
explicit holds. The callback records live input and owns gate lifetime; live
keys remain independent of sequence Stop. Rendering advances to each event
before admitting its notes, so later steals preserve earlier samples in the
block. The fixed Pattern exchange buffer uses CPU-only D2 SRAM. See the
[melodic contract](features/melodic-sequencing.md) for capture, persistence and
validation boundaries.

Measured callback limits and remaining hardware checks are recorded in
[callback-performance-log.md](callback-performance-log.md) and
[hardware-validation.md](hardware-validation.md).

**Diagnostic exception (2026-10-16):** the default-disabled
[`WAVEX_RAW_DSP_BENCH`](performance_monitoring.md#isolated-raw-dsp-benchmark)
uses a separate startup/source list to isolate eight held voices from control,
storage and telemetry. Its second resident sample cursor is bench-only and
feeds the existing per-voice DSP chain; it does not change the production Voice
model or implement wavetable scanning. Hardware acceptance and subsequent
subsystem add-back remain in HV-051 and the Phase 2 capacity checkpoint.

The analog output section is deliberately **two-stage**, selected by build flags (see §5.4):

- **Stage A — retained paraphonic prototype (disabled; no board fitted)**: all voices render digitally and sum to the **stereo codec on SAI1** (`AudioOutputMode::StereoSAI1`). The stereo mix passes through **one shared analog VCF/VCA pair**, driven by a single **MCP4728** (I2C, 4 ch: cutoff, resonance, VCA, +1 spare). Paraphonic semantics: the shared filter/amp envelope retriggers on each note-on and releases when the last voice releases (classic paraphonic behavior).
- **Stage B — 8 discrete analog voices (later)**: each voice routes to a dedicated codec TDM slot (AD1938 candidate, §3.3; existing `AudioOutputMode::VoiceSAI2` and PCM1690 configuration are retained implementation scaffolding) → per-voice **analog VCF/VCA** → analog summing, with per-voice CV from SPI DACs. See `features/analog-voice-board.md`.

Digital send effects (delay/reverb) return into the stereo mix; per-voice character DSP (bit-crush, drive) runs digitally pre-DAC in both stages.

### 5.3 Musical ownership hierarchy (target design, revised 2026-10-08)

#### Target: Sample → Voice → Preset → Track (decided 2026-10-08)

This target replaces the Instrument Pool model described in the rest of this
section. The staged migration, the decisions behind it and the open questions
are in [voice-preset-roadmap.md](voice-preset-roadmap.md); it is carried out on
`feature/voice-preset`.

```text
Project
├── Sample Pool   <- Voice zones reference resident Samples
├── Voice Pool    -> Voices: one sample-player oscillator + zone map + filter/amp/envs/LFOs/mods + allocation
├── Preset Pool   -> Presets: up to 8 Voice references (key/vel range, volume, pan, tune) + master volume/transpose/send + drum|melodic type
├── Tracks[16]    -> one Preset slot + MIDI/performance/mix
├── Patterns      -> step rows addressed to Tracks; drum steps may hold several pad hits
├── Scenes, Songs -> unchanged
```

| Entity | Identity, ownership and lifetime |
|---|---|
| Voice | The stored sound recipe (formerly Instrument). One sample-player oscillator; a kit is a Voice whose zones are 16 pads on GM notes 36–51, each with an instance cap, a steal group and a do-not-steal flag. Referenced by Presets, never copied into them. |
| Voice instance | Callback-owned playback state admitted for one note (the engine object formerly called Voice). Never saved and never an editor target. |
| Preset | The playable patch selected by a Track and by Program Change. Owns the drum/melodic type; Tracks and Pattern rows store none. |

**Stage 6a (2026-10-09): Presets exist.** The Preset Pool (128 slots in
SDRAM), `Track.preset_id`, Preset flattening into each Track's prepared keys
(128 per Track), layer-keyed live edits, Program Change to Preset slots, the
Project 3.2 format and protocol 21's Preset messages are built and host-tested.
A Track no longer binds a Voice: since Stage 7a the Voice editors address a Voice
slot, its boot-scoped id and the expected revision (the ESP32's current Voice),
so an unassigned Voice is editable, and every path that used to
bind a Voice makes a one-ref Preset (the Voices page's Assign; the Presets page
and Preset editor, Stage 6b, build and bind multi-ref Presets). The
subsections below still describe the Voice Pool in terms of Tracks "referencing
a Voice"; read that as "through a one-ref Preset" until they are revised.

**Stage 6c (2026-10-09): Banks hold Presets.** A `.wxb` (Bank 3.0) saves up to
128 numbered Presets plus the Voices they reference, each Voice stored once; a
Voice no saved Preset references is not saved. Import copies chosen Presets into
Preset slots and their Voices into free Voice slots (never reusing a resident
Voice), remapping references; Replace complete set replaces both pools; Tracks
keep their Preset slot numbers. The "Numbered Pool slots" decisions below were
written for Voice slots and read the same over Presets, with Voices following their
Presets. See [bank-persistence.md](features/bank-persistence.md).

**Stage 7c (2026-10-09): Banks hold sounds, Projects hold the sequence** (decision 16,
revising decision 11). A `.wxb` (Bank 4.0) saves the **whole Voice Pool and Preset
Pool**: every Voice at its Voice slot number, including Voices no Preset references,
and every Preset naming those slots. Export selected writes a smaller Bank of the
selected Presets and only the Voices they name. Import keeps Add selected, Replace
selected slots and Replace complete set over Presets; Replace complete set brings
every Voice, Add and Replace bring the Voices the selected Presets name (and, on
request, the rest), and the result reports the Voices left behind. A `.wxp` (Project
4.0) holds Tracks, Patterns, Songs, Scenes, tempo, the global LFO, the master and the
per-path sample edits, and names its sounds as `sounds.wxb` in its own folder. Project
Save writes that Bank (the Bank writer) and the Project file; Project Load runs the
Bank's Replace complete set, then installs the sequence; New clears the sequence and
keeps the sounds. The Daisy owns the unsaved-changes state and refuses a Load or New
that would lose it unless the request says Discard. See
[bank-persistence.md](features/bank-persistence.md) and
[project-persistence.md](features/project-persistence.md).

Until each remaining stage lands, the code and the subsections below describe
the **Voice Pool implementation**. Its slot identity, revision and Pool
command infrastructure carry over to the Voice Pool and Preset Pool.

#### Current implementation: Voice Pool

The experimental `feature/instrument-pool` branch defines the model for
moving sound ownership out of Tracks. Project owns both its Sample Pool and its
Voice Pool. A Track
references a Voice and owns MIDI routing, performance controls, allocation
overrides and mixer state. Creating, importing, selecting or editing a sound must
not require an available Track.

```text
Project
├── Sample Pool       <- Sample-oscillator maps reference resident Samples
├── Voice Pool   -> 128 numbered slots -> Voices -> one sample Oscillator -> Sample maps
├── Tracks[16]        -> Voice slot references + MIDI/performance/mix
├── Patterns          -> note/trigger/lock rows addressed to Tracks
├── Scenes            -> performance-state snapshots; no duplicated content
└── Songs             -> ordered Pattern references

SD library: WAV / WXI / SFZ / WXB files import into the Project pools
Bank (.wxb): saved Presets plus the Voices they reference; Import fills the Preset and Voice Pools
```

| Entity | Identity, ownership and lifetime |
|---|---|
| Sample | Sample Pool owns PCM and metadata. Runtime IDs are boot-scoped; files use asset paths. Explicit imports remain resident until an explicit unload or Project replacement. |
| Sample map / Multisample | Each Sample oscillator initially owns its key/velocity Zones, root notes and playback overrides. Zones reference Samples; they do not own PCM. Reusable standalone maps are deferred. |
| Voice | Voice Pool owns one named sound definition in a numbered slot (1–128 on screen, 0–127 in files and on the wire), including its oscillator and sound controls. A Kit is a drum-mode Voice with a pad view of the maps. It survives zero Track references. Every occupied slot is fully resident and playable. |
| Track | Sixteen musical destinations; each references zero or one Voice slot by number. Unassign clears the reference and retires that Track's notes, retaining the Voice and its edits. |
| Bank | A saved copy of the sounds: one `.wxb` file of up to 128 numbered Preset slots and up to 128 numbered Voice slots, the whole Pools or a selected subset (Bank 4.0, Stage 7c). Import copies into the Preset and Voice Pools. It is a file only; there is no separately open or resident Bank. A Project's sounds are such a file in its folder. |
| Voice instance | Temporary callback-owned playback state admitted for a note, with its originating Track or audition owner. Never a saved user object or an editor target. |

#### Numbered Pool slots, Bank load and Program Change (decided 2026-10-06)

Three overlapping sound containers (a 128-slot Bank on the card, a 32-object
Pool in memory and 16 Tracks) were confusing, and the 32 had no recorded
rationale. The 2026-10-07 [groovebox survey](research/groovebox-sound-organization.md)
found no groovebox that keeps a Program-Change Bank beside its project sound
pool: rack samplers' banks were saved copies of RAM, and grooveboxes converged
on Track-owned sounds drawn from a 128-entry project pool. Decided (user
confirmed 2026-10-07 that a Bank is a saved copy of the Pool):

- **One number space.** The Voice Pool has 128 numbered slots, the same
  as a Bank and the MIDI Program Change range. Slot numbers are the user-visible
  address and are saved; boot-scoped identities and revisions still guard
  cross-MCU edits against a stale slot. Duplicate and import target a chosen
  or first empty slot.
- **A Bank is a saved copy of the Pool, not a second live container.** The
  Project's Pool is the only sound set in memory. Nothing plays "from a Bank".
- **Bank import: Add selected, Replace selected slots, Replace complete set**
  (refined 2026-10-07 by the [sounds, sets and memory study](research/sounds-sets-memory.md)).
  A `.wxb` holds up to 128 numbered sounds, need not be full and need not fit
  in RAM. Add selected is the default: it copies chosen sounds into the same
  slot number when free, otherwise the first free slot, lists any that moved
  and never replaces a working sound. Replace
  selected slots is confirmed and names affected Tracks. Every operation
  preflights the incremental audio memory and Sample Pool records and refuses
  before any change if they will not fit.
  Replace complete set loads all 128 slots and every sample they reference.
  It first preflights the Bank
  index and every referenced WAV header, counting audio memory and distinct
  Sample Pool records as if the outgoing set were already released (explicit
  pins and unsaved takes stay). If the new set will not fit, it refuses with a
  size report and changes nothing. After an explicit confirmation that names
  unsaved Voice edits, it stops all Track voices, releases the outgoing
  set and loads the new one. A late card or decode failure cannot roll back
  to the released set: affected slots load empty and the result lists them.
- **Tracks keep slot numbers.** A Track on slot 5 plays the new Bank's slot 5,
  like a multitimbral part keeping its program number. An empty slot leaves the
  Track silent. Track MIDI, mix, Arp and allocation settings are unchanged.
- **Program Change selects a resident slot** (slot n, not a separate program
  map; user 2026-10-07). Program 0–127 sets every matching
  Program-Change-enabled Track's reference to slot 1–128 with no card access.
  An empty slot is ignored and reported; the Tracks keep their current sound.
  Voices of the retargeted Tracks retire through the existing stop boundary.
- **MIDI Bank Select is retired.** CC0/CC32 no longer address Bank files and the
  Project's bank-number-to-file map is removed. Changing Banks is a deliberate
  UI operation because a full load takes card time.
- **Save as Bank** writes the whole Preset and Voice Pools to a `.wxb`; Export
  selected writes chosen Presets and the Voices they name (Stage 7c; Stage 6c saved
  only referenced Voices, and it first wrote all 128 Voice slots). Importing one Voice
  from a WXV or SFZ file into a chosen Voice Pool slot remains available, and one Bank
  Preset can be imported into a chosen Preset slot. Project Save writes the whole set
  into the Project's own folder as `sounds.wxb`, so a Project does not depend on a
  Bank in the Banks folder.
- No automatic purge of unused Voices; Remove stays explicit. A
  purge-unused command was recommended by the survey and declined by the user
  (2026-10-06). Show Pool memory use where Banks and Voices are loaded.
- **Pool slot commands** (user 2026-10-07, protocol in
  [inter-mcu-protocol.md](features/inter-mcu-protocol.md#voice-pool-slot-commands)):
  the Pool view addresses sounds by slot and names each by identity and
  revision. Remove asks, then unassigns the Tracks playing the sound. Move onto
  an occupied slot swaps the two; Tracks follow their sounds, so only the slot
  numbers (and what Program Change *n* selects) change. Copy onto an occupied
  slot asks, then the Tracks on that slot play the copy, as for a Bank Replace.
  Assign names the Track it takes and asks before replacing its sound.

Proposals from the survey, not yet decided: Program Change on a global auto
channel selecting a Pattern (the groovebox convention) alongside per-Track slot
selection; opening a Project whose samples do not all fit with the missing
samples flagged (MPC 3.x) instead of refusing; per-step sound locks drawn from
the Pool (Elektron); "Make unique" for a sound shared by several Tracks.

Retired by this decision, all removed 2026-10-07: Program Change recall from
the card, the Project Bank Select map, and Bank recall into a selected Track and
Bank sample Preload (Bank import subsumes them; see
[bank-persistence.md](features/bank-persistence.md#retired-features)).

Project 2.0 Voice indices 0–31 remain valid slots of the larger table, so
those files load without migration (implemented as Project 2.1, below); readers
skip their Bank-map chunks.

Several Tracks may reference one Voice. The foreground Voice owner is
its only writer; Track assignment does not create another mutable definition.
Sound edits update all referencing Tracks through complete prepared snapshots.
Duplicate creates an independent Voice while sharing referenced Sample
assets. Track mix, MIDI input, Arp and note/allocation identity remain independent.
Voice stealing/chokes must continue to distinguish Track bindings even when the
sound definition is shared.

The selected Voice for editing is separate from the selected Track for
performance. Sample Import affects only the Sample Pool. Voice Import/New
creates a pool object; Assign chooses a Track separately. Voice selection
must reveal referencing Tracks before an edit. Voice Save exports WXI;
Project Save must include every working Voice, including unassigned and
unsaved sounds, and preserve shared identities on reload. Remove from Project
and Delete saved file are separate operations. Referenced Samples cannot be
unloaded until both Voice ownership and active/retired playback leases
permit it; Track use bits alone no longer establish that permission.

The backend owns object identities, revisions and admission. Cross-MCU commands
must carry a boot-scoped Voice identity and expected revision, rather than
using a Track number as an editor address. Pool slots must not let a stale
command edit a newly allocated object. No screen owns sound definitions or raw
backend pointers. The callback continues to consume prepared immutable data;
it never walks the Voice library, loads files, or acquires ownership locks.

Audition of an unassigned Voice requires a separate bounded playback owner,
using the existing global resource budget and retained note-release identity.
It must not borrow a user Track or overwrite its unsaved sound. Define release,
replacement, link-loss and storage admission before exposing this operation.
Sample-file audition can continue to use the existing singleton stream.

**Resident preview as built (2026-10-18):** the Preset Add/Change Voice picker
uses a dedicated internal audition owner within the global channel budget,
immutable prepared keys and retained Sample leases. It never rebinds a Track.
Callback stop acknowledgement precedes PCM release; a renewable lease also
stops playback on lost UI servicing. Use checks both working revisions before
editing one ref. Card-file staging remains open. See
[Voice preview](features/voice-model.md#playable-resident-voice-preview-2026-10-18)
and [HV-052](hardware-validation.md#hv-052--playable-resident-voice-preview).

**Migration status (2026-10-06):** Sample Browse Import is independent of
Tracks. The backend now owns 128 working Voices
(`WAVEX_INSTRUMENT_POOL_CAPACITY`; Project Save/Load keeps each sound's slot number; Bank import, Save as Bank, the Banks page, resident Program Change and the Pool slot commands' backend are implemented; selected-Track recall and Preload are retired), with boot-scoped IDs,
revisions, shared Track bindings, Duplicate and guarded removal. Sound Undo
belongs to the Voice; Sample ownership includes unassigned Voices.
The fixed CPU-only SDRAM workspace (the Pool plus one sound undo point per slot)
uses 586,752 bytes inside a 640 KiB reservation sized from the capacity;
allocation refusal preserves the existing sound. Track playback still consumes
prepared snapshots, never mutable Pool records in the callback.

Project format **2.1** saves every working Voice into a WXI snapshot table
and stores compact Track references, preserving shared identities and unassigned
sounds; it still reads 2.0. Projects before 2.0 are deliberately rejected;
recreate them in the new format rather than maintaining migration code. WXI exports stamp file
version **1.1**; WXI/SFZ/WXB import remains available. File format versions are
independent of firmware and wire protocol versions.

Editors, import/New and quick Sample assignment still address a selected Track
through the existing wire commands. Those operations create/modify Pool-owned
objects, but separate Voice selection, identity-addressed commands, a Pool
browser and unassigned Voice audition remain migration work. See the
remaining steps in [roadmap](roadmap.md#phase-25--sampler-instrument-layer) and
[HV-048](hardware-validation.md#hv-048--voice-pool-and-project-20).

Patterns continue to own time and locks; changing Pattern does not replace
Project sounds. Scenes and Songs reference their defined content and retain
current roadmap placement. The feature documents describe legacy as-built
behavior until each migration step changes it.

### 5.4 Output/CV backend abstraction (design rule, seam implemented)

**Implementation status (as-built)**: the flags, sink split, and CV group router below exist as specified — `firmware/shared/config/hardware_config.h` (flags), `firmware/daisy/src/audio/output_sink.hpp` (`StereoMixSink` real, `TdmVoiceSink` a compiling stub), `firmware/daisy/src/cv/` (`CvGroupRouter`, `Mcp4728Backend` real I2C, `Mcp48Backend` a compiling stub). **Update 2026-07-05**: the CV group router is driven from the control tick with the MCP4728 flushed from the main loop (`AudioEngine::FlushCv()`); the output *sink* abstraction remains unwired — the voice manager mixes directly to stereo, which is `StereoMixSink`-equivalent, and routing through `TdmVoiceSink` lands with Stage B. The Stage A paraphonic envelope fold is also incomplete. Both flag-set combinations are proven to compile in CI (`make daisy` / `make daisy-stageb`).

So that Stage A → Stage B is a configuration change rather than a rewrite, the engine is structured around two seams:

1. **Output sink**: voices always render into per-voice block buffers; a sink stage consumes them. `StereoMixSink` sums into the SAI1 stereo stream (Stage A); `TdmVoiceSink` interleaves voice *i* into TDM slot *i* (Stage B). The existing `AudioOutputMode` enum remains the runtime switch; build flags set the default and exclude dead backend code from the build.
2. **CV group router**: upper layers (sequencer, param locks, UI) always address parameters **per voice**. A router folds voice-indexed CV targets onto *M* physical CV groups: Stage A has M=1 (paraphonic fold — shared envelope logic decides the group value); Stage B has M=8 (identity map). The CV backend behind the router is `Mcp4728Backend` (I2C) or `Mcp48Backend` (SPI chain), same `QueueGroup()/Flush()` interface, both flushed from the main loop per §7.

Configuration flags (defined in `firmware/shared/config/hardware_config.h`):

```c
// Voice output backend
#define WAVEX_VOICE_OUTPUT_STEREO_MIX 0   // Stage A: sum to SAI1 codec
#define WAVEX_VOICE_OUTPUT_TDM8       1   // Stage B: PCM1690 per-voice slots
#define WAVEX_VOICE_OUTPUT_BACKEND    WAVEX_VOICE_OUTPUT_STEREO_MIX

// CV backend
#define WAVEX_CV_BACKEND_MCP4728      0   // I2C, one shared (paraphonic) CV group
#define WAVEX_CV_BACKEND_MCP48        1   // SPI chain, per-voice CV groups
#define WAVEX_CV_BACKEND              WAVEX_CV_BACKEND_MCP4728

// Physical analog CV groups (1 = paraphonic, 8 = full voice board)
#define WAVEX_ANALOG_CV_GROUPS        1

// Calibration tables are always sized for this many groups, regardless of
// WAVEX_ANALOG_CV_GROUPS, so stored calibration data survives Stage A -> B.
#define WAVEX_ANALOG_CV_GROUPS_MAX    8
```

Invariants that keep the transition safe: voice index == TDM slot index == CV group index in Stage B; calibration tables are always sized for 8 groups regardless of backend; nothing above the router may branch on the backend flags.

### 5.5 Streaming vs RAM playback

- Short samples (drum hits) load fully into SDRAM sample RAM (slab/extent allocator) — zero I/O at trigger time.
- Long samples stream: triple-buffered SD slots, prebuffer before start (`IsPrebufferReady()`), pump in main loop. Worst-case SD latency must stay under (slots × slot duration); underruns are counted and logged from the main loop, never inside the callback.

---

## 6. Offline Sample Editing & DSP (target design)

**Rule: destructive editing and DSP "mangling" never run in the real-time path.** They are render jobs executed on the Daisy main loop in bounded chunks (or, for preview-only effects, on the ESP32 against decimated preview data). The full design — edit model, render-job scheduler, chunk budget, progress reporting, cancellation, temp-file/atomic-rename strategy, and the effect catalog (trim, normalize, fades, resample, time-stretch, pitch-shift, bit-crush, etc.) — is in `features/offline-sample-editing.md`.

Real-time-safe *playback-time* parameters (start/end/loop points, playback rate, per-voice filter/level) remain non-destructive and live.

The requested offline workflow (2026-09-29) renders a new immutable resident
sample and immediately publishes it to the addressed Voice binding, with
bounded Undo retaining the previous version. Acceptance is implicit; Save
persists the edited result separately. This applies to all PCM processes,
including EII preparation, normalize, compression and excitation. The
[edit transaction model](features/offline-sample-editing.md#immediate-offline-edits-with-undo-target-2026-09-29)
owns buffer leases, stale-target checks, publication and persistence. The basic resident process lifecycle is now implemented alongside the file-export
renderer; remaining processors and playback reconstruction retain separate gates.

---

## 7. DMA, Cache, and Timing Rules (normative)

These rules are mandatory for all new code. Most past instability (SPI corruption, SD glitches, display artifacts) traces to violations of one of them.

### 7.1 STM32H750 (Daisy)

1. **D-Cache is enabled.** Every DMA buffer must be 32-byte aligned and padded to a multiple of 32 B (`__attribute__((aligned(32)))`), and either:
   - placed in a **non-cacheable region** (libDaisy `DMA_BUFFER_MEM_SECTION` → D2 SRAM configured non-cacheable), or
   - explicitly maintained: `SCB_CleanDCache_by_Addr` before TX, `SCB_InvalidateDCache_by_Addr` after RX. Never invalidate a buffer that shares a cache line with unrelated data.
2. **DMA1/DMA2 cannot access DTCM** (0x20000000) or ITCM. Stack lives in DTCM by default — **never DMA to/from stack buffers**. SDMMC's IDMA requires AXI SRAM (D1); SDRAM is DMA-reachable but slow. All active SD paths, including `OnSampleLoad`, stage reads through aligned AXI-SRAM buffers before copying into SDRAM.
3. **SDRAM accesses from the audio callback** should be sequential/batched (the q15 ring buffer does this); random single-word SDRAM access in the hot loop destroys the budget.
4. **No blocking transactions on the main loop longer than ~10 ms** (lesson learned from the UART-era ESP32-restart hang: a 100 ms blocking TX froze the system when the peer disappeared). All link I/O needs a timeout and a stuck-queue recovery path.
5. **Interrupt priorities**: audio SAI DMA highest (5/6); UART RX/TX DMA below audio (7); SPI link DMA below UART (10); SysTick lowest. Any ISR added must be justified against the 1 ms budget. The sequencer context's PendSV runs at 7, the UART's level, so neither preempts the other ([design](features/sequencer-context.md#2-execution)).
6. **QSPI-resident code** (app runs from QSPI via bootloader, `BOOT_QSPI`): `WAVEX_ITCM_CODE` places measured hot functions in the copied-at-boot `.itcm_text` section. UART4 DMA RX position handling uses it; the IRQ entry points stay in QSPI so no vector can target ITCM during its early-boot copy. Audio callback code must move only after before/after DWT measurement. The generated QSPI script includes `wavex_itcm_sections.ld` before its generic `.text` rule to select measured vendor SAI dispatch bodies and the shared exponential coefficient and CMSIS sine lookup tables; startup-used accessors and memory routines remain in QSPI. The tables are copied with the code before audio starts; their math functions remain in QSPI. The concrete sequencer driver, render-slice helper and live-note drain/observer use the same placement; verify emitted ELF addresses because the former function-template instance remained in QSPI despite its attribute.

7. **Selected callback code in CPU D2 SRAM (as built):** `.wavex_callback_text`
   occupies a separate aligned section after the first 32 KiB DMA region.
   `InitCallbackSram` copies its QSPI load image after Seed/ITCM initialization,
   cleans the copied D-cache lines and invalidates I-cache with barriers before
   peripheral/audio startup. Early-boot code must not depend on it. Link assertions
   and `scripts/check_callback_placement.py` guard size/bounds and emitted body
   placement. This section is distinct from foreground data and DMA buffers.
   Mirage DOC32 source initialization, frequency conversion and reads use this
   section to keep the profiling image inside ITCM; callback-owned scan/held
   state remains in the existing voice object. See the [digital profile](features/vintage-sampler-math.md#mirage-doc32-as-built-2026-09-30)
   and HV-043i for scope and timing evidence.
8. **Callback-owned pending voice DSP (as built):** admission, identities,
   envelopes, releases and event offsets remain immediate. Per-slot owned trigger
   records can defer source/filter/LFO setup until its first observation in the
   same callback. Flush before modulation, render, live edits, raw voice inspection
   and callback exit. No prepared-map view escapes materialization. Slot writes
   invalidate the owned admission-group cache. See the
   [accepted optimization notes](callback-optimization-notes.md) for the measured
   bundle, memory budget and open hardware validation.
9. **Modulation octave table (as built):** five voice-owned exponent/value
   caches share a 4,100-byte q31 table in CPU-only D2 foreground data. Explicit
   initialization precedes audio startup; callbacks only read it. CMSIS linear
   interpolation returns the multiplier to the existing float DSP path. It is
   neither a PCM cache nor a DMA buffer. See the
   [modulation contract](features/param-locks-and-modulation.md) and
   [measured trials](callback-performance-log.md#2026-10-13--beads-inspired-modulation-and-playback-trials).

### 7.2 ESP32-P4

1. **SPI slave DMA buffers** must be in internal, DMA-capable memory (`MALLOC_CAP_DMA`), aligned to complete cache lines using the configured P4 cache-line size. The dormant adapter uses the fixed physical frame in `spi_transport.hpp` with ESP-IDF performing cache maintenance.
2. **LVGL framebuffers**: the BSP owns two native RGB565 DPI buffers in PSRAM
   (4,096,000 bytes). WaveX's `rotated_scanout.cpp` owns one cache-aligned
   1280×800 landscape image (2,048,000 bytes), drawn by LVGL in direct mode.
   PPA rotates completed damage into the inactive native buffer; it never writes
   the active scanout buffer. The buffers can differ only within the previous
   frame's damage. That region is repaired by DMA, or regenerated together with
   current damage from the complete landscape image when that moves fewer pixels.
   Only the final LVGL flush submits the native buffer to the DPI driver.
   IDF 5.5.4 samples the requested buffer before its frame-complete callback:
   two callbacks after submission are required before the old front can be
   reused, covering the sampling/submission race. A timeout fails closed.
   The ISR only increments an internal atomic counter and signals a semaphore;
   all rendering state belongs to the LVGL lock. IDF PPA/DPI APIs provide cache
   synchronization; native buffers are DMA-written, never CPU-dirtied.
   This replaces active-buffer partial copies; physical tear-free acceptance
   remains open in HV-018g. Log capability-specific heap around display creation.
   See [UI constraints](ui-design-constraints.md#display-bring-up-and-remaining-limits)
   for the legacy comparison switch and BSP limitations.
3. **PSRAM (hex-mode @200 MHz)** is fast but shared with display refresh — bulk copies during UI animation cause bandwidth contention; schedule waveform-preview decode between frames.
4. **Never call LVGL from a non-UI task** (deadlocks under lock contention); use the deferred-update pattern (`ui-architecture.md`).

### 7.3 Cross-MCU timing contract

- Parameter changes (UI → audio): target < 5 ms end-to-end (touch → UART → applied at next control tick).
- Meters/heartbeat: 20–50 ms cadence, coalesced, lowest priority.
- The link must degrade gracefully: either MCU rebooting must never wedge the other; recovery and resync are regression-tested. Daisy UART TX is asynchronous DMA with a bounded one-second retry/drop policy; it never waits for peer wire time in the main loop. `SequenceTracker` (`firmware/shared/spi_protocol/sequence_tracker.hpp`) is wired into **both live UART RX paths** (duplicate/out-of-order drop + peer-reboot resync, counted in link stats) as well as both compiled-out SPI RX paths. Dormant SPI uses a shared ownership/READY state machine (`spi_transport.hpp`), covered by host and mocked-device tests; it no longer uses `AttnWatchdog`. Its recovery requires exclusive ownership of libDaisy SPI DMA, and production timing/reboot behavior still needs the bench gate in [SPI notes](spi-notes.md#verification-and-remaining-gates).

---

## 8. Memory Architecture (as-built)

### Daisy Seed

Song playback borrows immutable Project Patterns. Its foreground owner prepares
an exit copy in the existing engine-lifetime Pattern exchange buffer; the callback
adopts it by pointer swap before acknowledging Project release. A preparation miss
stops scheduling and preserves the queued command suffix while the foreground
prepares the frozen final slot. It adds no Pattern allocation or callback bulk
copy; see [Song ownership](features/song-sequencing.md#data-and-ownership).

| Region | Size | Use |
|---|---|---|
| ITCM/DTCM | 64/128 KB | measured hot code/read-only tables / stack, **not DMA-reachable**; static DTCM is link-capped at 64 KB to preserve at least 64 KB for descending stacks |
| AXI + D2/D3 SRAM | 512 KiB AXI + 352 KiB D2/D3 | audio ring buffer, DMA slots, link buffers, foreground Track state, bss |
| SDRAM (external) | 64 MB | 60 MiB sample arena + 512 KiB Sample Registry + 32 KiB foreground WXI document + 640 KiB foreground Voice Pool and undo points + 2912 KiB offline-render scratch (`sdram_layout.h`) |
| QSPI flash | 8 MB | application (BOOT_QSPI via Daisy bootloader) |
| SD card | up to SDXC | samples, projects/presets, rendered files |

Daisy's foreground newlib heap is bounded by linker symbols (`end` through
`__wavex_heap_limit`). WaveX's `_sbrk` rejects growth past that region and shrink
below its base with `ENOMEM`; both linker profiles require at least 16 KiB of
reserve. The CPU-only WAV conversion/resampling scratch lives in CPU D2 and is
written before use. SDMMC staging stays in aligned AXI SRAM.
The direct-SWD debug profile reserves 512 KiB from offline-render scratch for
late CPU runtime; its sample arena is unchanged. That state is cleared and
constructed only after SDRAM initialization. A failed SDRAM initialization
stops the debug profile before audio starts. DMA placements remain internal;
see [debug profiles](flashing.md#debug-probe-workflows-swd-not-dfu).
The debug console's [memory counters](features/debug-harness-and-hil.md#10-as-built)
report heap-break high-water/failures and a reserved-stack watermark from entry
to `main`. These are workload measurements, not proof against all stack overflow
or allocator fragmentation; physical acceptance stays in HV-016n/HV-021e/HV-042.

The foreground sample arena uses 16 KiB extent pages above the small-slab
threshold. Its fixed free list has 2,048 four-byte records; arena admission
bounds both page handles and the worst possible number of separated free runs.
Release coalesces adjacent runs before consuming another metadata slot, and a
failed release retains the handle. Live PCM is never moved to recover space.
`SAMPLEMEM` reports requested/reserved bytes and live size bins for **all** arena
objects, including persistent sequencer state and Project/render work, not just
Pool PCM. Compare a workload against its own idle baseline; memory acceptance
and repeated replacement remain in HV-016o/HV-042.

Live note identities have separate storage by owner: the 32 × 128 foreground
press/release serial ledger lives in CPU D2; queued events, callback held-note
state and acquire/release overflow watermarks remain in DTCM. `Init` explicitly
clears both domains before audio starts. This recovers static DTCM without
reducing source/note coverage or the separate 64 KiB stack reservation.

### ESP32-P4

| Region | Size | Use |
|---|---|---|
| Internal SRAM (L2MEM) | 768 KB | tasks, LVGL working buffers, SPI slave DMA buffers |
| PSRAM | module-dependent (hex-mode @200 MHz) | framebuffers, UI assets, waveform preview caches |
| Flash | 16 MB | app + assets (partition table rework pending, §3.3) |

---

## 9. UI, Testing, and Feature Documentation Map

| Topic | Document |
|---|---|
| UI framework (navigator, pages, softkeys, LVGL threading, page how-to) | `ui-architecture.md` (canonical) |
| Inter-MCU protocol wire spec | `features/inter-mcu-protocol.md` |
| Offline sample editing & DSP | `features/offline-sample-editing.md` |
| Sequencer / groovebox engine | `features/sequencer.md` |
| Oscillator source types (sampler vs wavetable) | `features/oscillator-sources.md` |
| Track/Voice hierarchy and ownership | `features/track-and-patch-model.md` |
| Voice model (presets/zones/velocity layers, WXCF container) | `features/voice-model.md` |
| MIDI clock sync (tempo follower) | `features/midi-sync-tempo-follower.md` |
| Panel controls (keys, LEDs, endless pots, MIDI I/O ports) | `features/panel-controls.md` |
| Melodic sequencing / live record | `features/melodic-sequencing.md` |
| Param locks, mod matrix, LFOs | `features/param-locks-and-modulation.md` |
| Sampling & recording | `features/sampling-and-recording.md` |
| Arpeggiator | `features/arpeggiator.md` |
| Scenes, macros, param slew | `features/scenes-and-performance.md` |
| Tuning & scales | `features/tuning-and-scales.md` |
| Output routing & mixer | `features/output-routing-and-mixer.md` |
| Analog voice board (PCM1690 TDM, VCF/VCA, CV calibration) | `features/analog-voice-board.md` |
| Implementation order & upgrades | `roadmap.md` |
| Testing how-to | `testing_guide.md` |
| DWT/CPU profiling reference | `performance_monitoring.md` |
| Historical snapshots & superseded plans | git history (`git log -- docs/`) |

---

## 10. Known Design Gaps (summary — details and sequencing in `roadmap.md`)

1. **Sequencer integration**: the scheduler drives sample-offset triggers
   through prepared immutable zones and whole-note layer admission shared with
   live sampler triggers. The touch grid edits each step's note
   and velocity; clock sync/SPP, parameter locks and persistence are implemented.
   The full hardware Phase 2 gate remains open.
2. **Streamed polyphony**: the 8-voice RAM manager is wired and host-tested,
   while streamed playback remains a singleton path outside `VoiceManager`.
3. **Sampler Voice workflow**: the Zone model, SFZ import, the shared
   selected Track and the Sample Pool (one indexed, refcounted registry;
   imports on any number of Tracks share samples by path), pad mapping, WXI
   save/load, Banks, a single oscillator, saved polyphony controls and Mono held-key
   fallback exist. Melodic lanes, gates and note recording are implemented;
   hardware acceptance remains open. LFO-rate modulation
   destinations and live Play-control lock capture are implemented, with
   selected two-board checks recorded in HV-029. Codec-input and internal
   post-master recording, Track-performance arpeggiator, session-global LFO editing,
   held-step locks and eviction notices are implemented (HV-030–HV-032).
   The user authorized continuation ahead of measured callback remediation;
   physical acceptance and the capacity checkpoint remain open.
4. **Offline editing pipeline**: resident Trim, Reverse, Normalize, gain/fade
   baking and capture recipes use a bounded foreground render transaction,
   private PCM, one-step Undo and separate Save. File-only loop rendering still
   needs the common resident lifecycle; further destructive mangling remains
   deferred. Physical acceptance stays open in HV-043f; see
   [offline sample editing](features/offline-sample-editing.md).
5. **Analog Stage B**: no analog hardware is currently planned. The TDM/CV
   backend stubs remain buildable, but final codec confirmation and bench verification remain open; the
   updated peripheral target is recorded in §3.3.
6. **ESP32 event ownership**: `PacketRouter` owns routing, but listener
   registration still overlaps `StatisticsManager` and `inter_mcu`.
7. **SPI link**: macro-controlled startup and source-level ownership/recovery
   fixes are implemented for the opt-in experiment. The remaining production
   hardware gates are in `spi-notes.md`. UART is the transport of record (§4.4).
8. **MIDI**: DIN/USB input forwarding reaches the Daisy note path, pending
   hardware verification; MIDI clock in/out, SPP and tempo-following are
   implemented, with the physical timing gate still open.
9. **Persistence**: Voice (`.wxi`), Bank (`.wxb`), Project, kit, Pattern
   and Song save/load are implemented through foreground transaction owners
   and checked temporary-file publication. Host coverage and selected bench
   results do not close reboot, interrupted-save, SD recovery or loaded-audio
   gates. See [Project persistence](features/project-persistence.md),
   [Bank persistence](features/bank-persistence.md) and the roadmap.
10. **Wavetable source**: the typed boundary is
    defined as a design only (the Voice has no wavetable slot or type
    field), and the renderer is intentionally unscheduled until promoted from
    `roadmap.md` after the sampler/Voice/sequencer gates.

## Debug console transport (as-built, 2026-09-19)

Daisy's CDC class records have fixed per-device FS/HS storage in CPU D2,
initialized before USB IRQs start. The build binds the pinned driver's allocation
hooks to `usb/cdc_storage.cpp`; reconnect/configuration and teardown do not enter
newlib's heap. USB peripheral DMA remains disabled by libDaisy, so this state is
CPU-only and distinct from the non-cacheable DMA pool. See HV-021e for acceptance.

ESP32 logs, screenshots and acknowledged debug commands use native USB
Serial/JTAG; CH343 UART remains a ROM recovery/flash fallback. USB MIDI uses
the separate OTG controller. Daisy normally uses its bounded USB CDC log ring;
an optional foreground-only RTT mirror supports the SWD bench experiment.
See [logging](logging.md) for ownership, configuration and capture, and
[HV-021](hardware-validation.md#hv-021--usb-console-and-daisy-rtt) for evidence.
