# USB sample import

**As built, 2026-09-27 — host tested; physical acceptance open.** Daisy owns
USB mass storage and local SD copying. ESP32 provides the browser and keeps its
OTG port for MIDI. The initial implementation is **idle-only maintenance**:
stop transport, stop audition and release all voices before browsing or copying.

## Workflow and ownership

Open **Settings → Storage → USB import**, then **Refresh** to enumerate the
Daisy-connected stick. Browse folders and eight entries per page using touch or
the encoder. Select a WAV to copy it to Daisy SD `/wavex/imports`. Progress and
Cancel remain on this page; Back leaves the job running. After confirmed success,
use Sample Browse to load the file and assign it through the existing Pool flow.
Import does not change Instruments or Track assignments.

The data path is **USB stick → Daisy → Daisy SD**. Only browser/control/status
messages cross the inter-MCU link. ESP32 has no source-file handle or PCM buffer.

| Entity | Owner | Invariant |
|---|---|---|
| USB host and source volume | Daisy foreground adapter | Read-only; source generation changes on connection/loss |
| Copy job and temporary output | Daisy foreground storage job | One operation; create-new temporary; no destination overwrite |
| Audio/storage maintenance lease | Daisy engine | Stop/ack fence before USB/FAT work; exclude new notes, transport starts and competing storage mutations |
| Browser/status snapshot | ESP32 communication mailbox, then UI task | Correlated requests; no automatic mutation replay |
| USB MIDI role | ESP32 | Existing saved Device/Host setting remains independent |

### Supported media and files

- A single MSC logical unit with 512-byte sectors and a filesystem supported by
  the pinned FatFS configuration. SD reserves logical drive zero; USB uses one.
- PCM16 mono/stereo WAV, nonempty complete frames, nonzero sample rate, at most
  512 MiB. The normal sample loader still applies its own load/capacity limits.
- Printable ASCII names up to 63 bytes; source paths up to 159 bytes. Hidden,
  dot/traversal and invalid FAT names are excluded. Only folders and `.wav`
  entries appear. Files are copied byte-for-byte; sidecars are not imported.
- Existing destination names are refused. Rename the source externally before
  retrying; no automatic replacement or suffix generation.

## Implementation boundaries

`UsbHostStorage` lazily starts libDaisy's HOST_HS controller using its embedded
full-speed PHY. Daisy CDC continues using FS_INTERNAL. Controller pins and the
host feature flag live exclusively in [pin_config.h](../../firmware/shared/config/pin_config.h)
and [hardware_config.h](../../firmware/shared/config/hardware_config.h).
A host-safe external VBUS supply/adapter is required; firmware does not control
an assigned power switch. Wiring, power and CDC coexistence remain HV-042 checks.

A read-only FatFS driver receives USB DMA into one aligned, non-cacheable
512-byte sector buffer, then copies to the caller's FatFS buffer. It never
invalidates cache lines belonging to arbitrary caller buffers. SD registration
is reserved even when no card is mounted so USB cannot claim the SD volume.
USB IRQ priority is below audio DMA priority.

`UsbStorageJob` advances directory scanning and 512-byte copy read/write steps
in the foreground, outside the audio callback. It validates the source WAV,
checks SD space, creates an exclusively owned `.usb-<request>.part`, closes it,
reopens and validates its length/header, then renames to the final basename.
Normal cancellation/failure closes handles and removes only that job's temporary
output. A late Cancel after publication retains success. The source is never
written. Interrupted power can leave a temporary file; there is no automatic
resume or orphan deletion. SD generation loss abandons the invalid destination
handle without unlinking a same-named file on replacement media.

**Blocking limitation:** the pinned MSC read routine can block for its sector
retry timeout (up to ten seconds), and FatFS calls are synchronous. Splitting
copy work into small steps does not bound those calls. USB initialization and
host processing therefore run only while an admitted maintenance job owns the
stop/ack lease. New notes and transport starts are refused until it finishes;
releases remain admissible. A blocked read can delay foreground status and
Cancel processing. This is not concurrent performance-mode import. Bounded USB/SD
I/O and measured loaded-playback support remain roadmap work.

The wire contract is centralized in [protocol.h](../../firmware/shared/spi_protocol/protocol.h)
and described in [inter-MCU protocol](inter-mcu-protocol.md#daisy-usb-storage).
Requests carry identities, canonical source paths and media generation; Cancel
names its target operation. GET only observes. The UI rejects stale replies,
disables duplicate actions while awaiting acknowledgement, and reports an
unconfirmed result on timeout. Returning to the page queries state without
replaying work. Reboot ends backend job history; no persistent resume is implied.

## Concurrent import: implementation requirements (open)

The current maintenance lease remains required. Inspection of the pinned local
libraries found several independent blocking paths, not just the copy chunk:

| Path | Current blocking behavior | Required boundary before playback admission |
|---|---|---|
| USB host startup/enumeration | Host processing and port reset contain delays; initialization can also wait | Idle-only preparation or an elapsed-time host state machine |
| MSC sector read | `USBH_MSC_Read` loops around BOT/SCSI progress, with a ten-second sector timeout | One foreground poll per pass, explicit completion/cancel ownership and DMA retirement before buffer reuse |
| Source FatFS calls | `f_open`, header seeks and directory traversal may read several sectors | A resumable filesystem operation; a short caller buffer alone does not bound metadata work |
| SD target preparation | `f_getfree`, directory creation and cluster allocation can traverse/write FAT metadata | Prepared destination or resumable metadata work under a single volume owner |
| SD data/close/publication | The current SD driver starts DMA and then waits; card-ready/command polling and filesystem flushes can block | Scheduled transfer completion and bounded command/error handling, including flush/rename/cleanup |

The pinned FatFS API is synchronous, with shared per-volume state and a static
long-filename work buffer. Returning a temporary disk error is not an async
continuation: it can poison a `FIL` or leave a write partially advanced. Do not
retry such operations as if they had no effects, or call FatFS recursively from
a storage wait loop. Any bridge must define the lifetime of the file, volume
metadata and DMA buffers across every yield.

### Ownership and admission

- Each physical transfer needs a device, direction, sector range, media
  generation, owned buffer, deadline and terminal result. Cancellation ends
  hardware ownership before releasing the buffer; a timeout is not evidence
  that DMA has stopped.
- One foreground owner advances the import job and publishes copied bytes only
  after successful target completion. Temporary-file ownership and no-overwrite
  publication remain unchanged. Generation loss must not clean up replacement
  media.
- Resident playback needs prompt foreground note/release, clock and transport
  service as well as an uninterrupted callback. Keeping interrupts enabled
  during a synchronous wait does not establish that requirement.
- Streamed audition additionally shares SD and FatFS with the destination. Its
  refill deadline takes priority over import, with explicit volume/controller
  arbitration. Holding a volume lease while waiting for USB must not starve it.
- Admission must describe which phases support playback. If preparation or
  publication still needs idle time, report that state and wait for it explicitly;
  do not silently stop playback or call a blocking cleanup after cancellation.

The implementation scope still needs a choice between **resident playback
first** and **resident plus streamed playback**. Both require bounded USB and
target I/O; the latter also requires integrating the existing stream reader
with the shared storage scheduler. This is software work, not a hands-on
validation prerequisite. Keep it in the roadmap until implemented.

Host acceptance must cover repeated busy responses, slow/failing devices,
cancellation at each transfer stage, disconnect/generation races, exact copied
bytes, no-overwrite publication and scheduling under refill pressure. Use the
real pinned FatFS implementation for filesystem continuation tests. Hardware
latency, throughput, cache/DMA behavior and listening remain HV-042f; no bound or
concurrent-playback result is claimed from this investigation.

## Validation and remaining work

Host coverage exercises exact local copies, WAV rejection, collisions, full SD,
write/close/rename failures, cancellation/publication ordering, USB generation
changes, destination replacement, pagination, wire validation/routing, and real
LVGL interaction/correlation. Device builds check the HAL integration; they do
not prove physical enumeration, file integrity on real media, responsiveness,
CDC/MIDI coexistence or memory headroom.

[HV-042](../hardware-validation.md#hv-042--usb-sample-import) owns hands-on setup,
copy/load/listening, recovery and performance acceptance. The loaded-playback
case is blocked on bounded USB/SD I/O. Preserve the 85.3713%/86.5040% capacity
findings and the open Phase 2 gate.

## Withdrawn implementation

The ESP32-hosted import from `5d3ba00` was removed in `21a2da5` because it occupied
the MIDI OTG port and sent bulk audio over UART. Its results do not validate this
Daisy implementation. Settings ownership from `bd0d255` remains intact.
