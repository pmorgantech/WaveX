# USB sample import

As built on 2026-09-26: copy supported WAVs from a USB stick to the Daisy SD
card through Settings → Storage. This documents the software workflow and
ownership; physical acceptance remains open in [HV-042](../hardware-validation.md#hv-042--usb-sample-import).

## Prerequisites and workflow

Use matching frontend/backend images, a writable Daisy SD card and one FAT
USB mass-storage stick with a suitable powered adapter for the existing OTG
port. Port identity/configuration remains in the canonical
[hardware configuration](../../firmware/shared/config/hardware_config.h) and
[architecture](../architecture.md). This adds no second USB port.

1. In Settings → MIDI, select **Storage**, press **Save mode**, wait for the
   saved result, and restart. Device/Host MIDI and Storage are exclusive roles;
   the separate flash/debug console remains available.
2. Open Settings → Storage → **USB import**. Connect the stick; navigate folders
   with the eight cards and Up/Previous/Next controls. Touch a WAV or select it
   with the encoder and click to start copying.
3. Wait for **Imported**. The destination is `/wavex/imports/<source name>` on
   Daisy SD. Open Sample Browse to load it into the Pool and assign it normally.
   An import never replaces a Track or allocates resident sample memory.
4. **Cancel import** waits for a confirmed terminal result. **Back** leaves the
   background copy running; reopen the page for progress/result.

Existing names are refused, including case-insensitive FAT collisions. Rename
the source on a computer to import another copy. Refresh rescans the folder.
An unknown result requires checking the destination before an explicit retry.

## Supported content and limits

- One directly connected MSC stick, FAT filesystem, no formatting on mount
  failure. The application opens sources read-only and never writes USB files.
- PCM16 WAV, mono/stereo, nonzero sample rate, complete frames and nonempty
  in-file data. Copy preserves all source bytes; it does not resample, convert
  24-bit/float files, render edits, copy sidecars or import folders recursively.
- Maximum file size and chunk/name wire limits are centralized in
  [`protocol.h`](../../firmware/shared/spi_protocol/protocol.h). Current maximum
  is 512 MiB. Names are printable ASCII, at most 63 bytes including `.wav`,
  without path separators or FAT-invalid characters; hidden names are omitted.
- Browser paths fit 255 bytes. Eight entries are displayed per page in FAT
  directory order; each worker pass scans at most 16 entries. Unsupported WAV
  formats produce a clear refusal after selection.
- Space is checked before admission; actual short writes and filesystem errors
  still fail the job. Successful copying does not guarantee a file fits the
  resident Pool; normal sample-load admission applies afterward.

## Ownership and scheduling

| Entity | Owner | Lifetime / invariant |
|---|---|---|
| Saved USB role | ESP32 NVS settings service | Device-owned; restart applies, Project-independent |
| USB device, mount, directory and source file | ESP32 import worker | One mount and source; worker alone performs filesystem access |
| Browser snapshot / action | Worker / UI mailbox | Fixed-size copied values; listing revision rejects stale selections |
| Transfer ID and retained chunk | ESP32 sender | One transfer, one outstanding chunk, no heap growth with file size |
| Temporary file and received offset | Daisy foreground job | Exclusive storage lease; aligned block/FIL in AXI SRAM |
| Published WAV | Daisy SD | New destination only, verified before rename; no resident binding changes |

The pinned `espressif/usb_host_msc` component supplies MSC/SCSI and FAT VFS
integration; its driver owns USB transfers and DMA buffers. A separate library
service task keeps USB events moving while the worker blocks on file reads.
The UI never calls USB/FAT APIs. Existing LVGL/TinyUSB component versions stay
pinned while adding this dependency.

The sender submits BEGIN once after link queue admission and waits for status.
It reads/sends one chunk, waits for the acknowledged offset, then advances.
Up to five DATA sends use 500 ms retry spacing before read-only status polling.
Each sender stage has a 5 s deadline. COMMIT is submitted once; GET recovers
lost replies without replaying mutations. Cancel races with publication are
resolved by the receiver's retained terminal state.

Daisy writes through a create-new `.usb-<transfer ID>.part` in the destination
folder, closes it, reopens/parses the WAV, then renames without overwrite.
Its 10 s inactivity timeout removes the owned temporary file during normal
operation. Competing Project/Bank/sample saves, loads and card maintenance are
excluded by the existing storage lease. Resident notes, releases, expression,
clock, mix and transport remain admitted. Browser audition/envelope file work
is closed on admission.

Writes are chunked in the foreground; no filesystem or import processing enters
the audio callback. Individual SD operations/header parsing have no hard wall
time bound. This is not a streaming-soak or headroom acceptance claim.

## Failure and recovery

Normal cancel, invalid WAV, short write and publication failure close handles,
remove only the job's temporary output, and retain a correlated error. A final
close/cleanup error is reported as I/O failure. Existing destination files are
never truncated. A foreign ID cannot cancel an active import.

Disconnect sends a best-effort cancel and reports an unknown result if a BEGIN
was already submitted. Link timeout likewise avoids automatic restart. The
Daisy eventually expires an abandoned active job when its main loop resumes.
If power is lost, a `.part` file may remain: no automatic resume, publication
or orphan deletion is implemented. Inspect the card offline and remove only
confirmed abandoned temporary files. A power cut during FAT metadata updates
still requires the existing card-recovery procedures.

## Validation

Host tests exercise the production sender/receiver together with mocked FAT:
byte preservation, lost replies/chunks, duplicate offsets, busy/full/collision
refusal, malformed WAV, source read failure, short writes, close/rename failure,
late collision, cancel-after-publication and receiver restart. Wire round trips,
strict dispatch/router validation, saved-role behavior and real LVGL card
bounds/touch/reentry are covered separately. Both target builds are required.

USB enumeration, actual stick reads, SD readback/listening, power interruption,
physical controls and full-load latency/headroom remain **unrun** in HV-042.
