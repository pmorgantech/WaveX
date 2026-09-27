# Hardware datasheet library

Manufacturer documentation for the requested WaveX hardware parts is stored in
[`../datasheets/`](../datasheets/). Use this index to select the document for the
exact component, package, temperature grade, and silicon revision being used.
Downloaded on **2026-09-16**; revisions below describe the saved copies.

## Module and processor references

| Local document | Revision | Download source |
| --- | --- | --- |
| [VisionSOM-RT117x datasheet and pinout](../datasheets/VisionSOM-RT117x_Datasheet_and_Pinout.pdf) | 20241115180840 | [SoMLabs](https://wiki.somlabs.com/extensions/JZPDFGen/pdf/VisionSOM-RT117x%20Datasheet%20and%20Pinout-720.pdf) |
| [RT1170 consumer datasheet — B silicon](../datasheets/IMXRT1170BCEC.pdf) | 1, May 2025 | [NXP](https://www.nxp.com/docs/en/data-sheet/IMXRT1170BCEC.pdf) |
| [RT1170 processor reference manual](../datasheets/IMXRT1170RM.pdf) | 3, November 2024 | [NXP document hosted by DigiKey](https://mm.digikey.com/Volume0/opasdata/d220001/medias/docus/6465/568_IMXRT1170RM%20manual%20REV3.pdf) |
| [RT1160/1170 hardware development guide](../datasheets/MIMXRT1170HDUG.pdf) | 2, September 2021 | [NXP Community attachment](https://community.nxp.com/pwmxy87654/attachments/pwmxy87654/imx-processors/208569/1/MIMXRT1170HDUG.pdf) |
| [RT1170B silicon errata](../datasheets/ES_IMXRT1170BCE.pdf) | 1.0, 10 June 2025 | [NXP](https://www.nxp.com/docs/en/errata/ES_IMXRT1170BCE.pdf) |

The selected module is `SLS14RT1176_800C_128R_16QSPI_0SF_E`. The retained
processor datasheet and errata assume consumer-grade B silicon
(`MIMXRT1176DVMAB`) for planning; the fitted processor remains unverified until
the backordered module arrives. Confirm its marking against the datasheet then.
Use the SoMLabs document for module connector details; MCU ball numbering is
not module connector numbering.

NXP's direct reference-manual and hardware-guide URLs did not provide PDFs
during this download. The saved reference manual is NXP's document from
DigiKey's mirror; the hardware guide is NXP's document hosted on NXP Community.

## Peripheral datasheets

| Requested component | Local document | Revision | Download source |
| --- | --- | --- | --- |
| MCP48CMB28-20E/ST | [MCP48CXBX4/8 family datasheet](../datasheets/MCP48CXBX4_8.pdf) | DS20006556B, July 2021 | [Microchip document hosted by DigiKey](https://media.digikey.com/pdf/Data%20Sheets/Microchip%20PDFs/MCP48CxBx4_8_2021.pdf) |
| TCA8418 | [TCA8418 datasheet](../datasheets/TCA8418.pdf) | SCPS215G, June 2018 | [Texas Instruments](https://www.ti.com/lit/ds/symlink/tca8418.pdf) |
| TLC5947 | [TLC5947 datasheet](../datasheets/TLC5947.pdf) | SBVS114B, January 2015 | [Texas Instruments](https://www.ti.com/lit/ds/symlink/tlc5947.pdf) |
| PCA9956BTWY | [PCA9956B datasheet](../datasheets/PCA9956B.pdf) | 1.2, 10 June 2020 | [NXP](https://www.nxp.com/docs/en/data-sheet/PCA9956B.pdf) |
| MCP3208 | [MCP3204/3208 datasheet](../datasheets/MCP3204_MCP3208.pdf) | DS21298E, 2008 | [Microchip](https://ww1.microchip.com/downloads/en/DeviceDoc/21298E.pdf) |

“TCL5947” in the request is interpreted as **TLC5947**, matching the TI part
and existing project documentation. Both requested LED-driver alternatives
are included. The PCA9956B ordering table explicitly lists PCA9956BTWY.

The MCP48CXBX4/8 family datasheet covers MCP48CMB28 and its 20-lead TSSOP
package. Revision B updates the TSSOP package drawing; this copy was obtained
from DigiKey because Microchip's reachable PDF was revision A and the attempted
revision-B links returned HTTP 403.

**Target correction (2026-09-24):** MCP48CMB28 is an **eight-channel,
12-bit DAC with nonvolatile MTP memory**. The requested volatile-only variant is
**MCP48CVB28**, with at least four devices (32 CV outputs with four devices).
The retained family datasheet covers both variants; its original requested-part
row above records the downloaded reference, not the updated component choice.
See the [updated analog target](../../docs/features/analog-voice-board.md) and
[Microchip's CVB28 page](https://www.microchip.com/en-us/product/mcp48cvb28).

## Frontend, control and analog datasheets (added 2026-09-25, 2026-09-27)

Added for the end-state hardware target in
[architecture §3.1.1](../../docs/architecture.md). The feature branches
`feat/rt1176-backend` and `feat/esp32-p4-core` held the same ten files as
`develop` (identical blobs), so these came from the vendors directly.

| Component | Local document | Revision | Download source |
| --- | --- | --- | --- |
| ESP32-P4 (frontend MCU) | [ESP32-P4 series datasheet](../datasheets/ESP32-P4_datasheet.pdf) | Pre-release v0.7 | [Espressif](https://www.espressif.com/sites/default/files/documentation/esp32-p4_datasheet_en.pdf) |
| Alpha RV112FF 20 kΩ endless pot | [RV112FF catalog](../datasheets/RV112FF.pdf) | undated, 3 pages | [Taiwan Alpha](https://www.taiwanalpha.com/downloads?id=79&target=products) |
| PEC11R navigation encoder | [PEC11R datasheet](../datasheets/PEC11R.pdf) | as downloaded | [Bourns](https://www.bourns.com/docs/Product-Datasheets/PEC11R.pdf) |
| Waveshare 8-DSI-TOUCH-A | [outline drawing](../datasheets/8-DSI-TOUCH-A_dimensions.pdf) | 2025-10-25 | [Waveshare](https://files.waveshare.com/wiki/8-DSI-TOUCH-A/8-DSI-LCD-A-Size-20251025.pdf) |
| Waveshare ESP32-P4-Core-DEV-KIT (frontend target, 2026-09-27) | [carrier schematic](../datasheets/ESP32-P4-Core-DEV-KIT_schematic.pdf) | 2 sheets, PDF dated 2026-06-07 | [Waveshare](https://files.waveshare.com/wiki/ESP32-P4-Core-DEV-KIT/ESP32-P4-Core-DEV-KIT.pdf) |
| SSI2140 voice VCF (likely, 2026-09-27) | [SSI2140 datasheet](../datasheets/SSI2140.pdf) | Rev. 3.1.1, March 2023 | [Sound Semiconductor](https://www.soundsemiconductor.com/downloads/ssi2140datasheet.pdf) |
| SSI2190 VC mixer (likely, 2026-09-27) | [SSI2190 datasheet](../datasheets/SSI2190.pdf) | Rev. 2.0, December 2024 | [Sound Semiconductor](https://www.soundsemiconductor.com/downloads/ssi2190datasheet.pdf) |

The ESP32-P4 technical reference manual (about 3700 pages, 23 MB) is not
stored; use [Espressif's copy](https://www.espressif.com/sites/default/files/documentation/esp32-p4_technical_reference_manual_en.pdf).
The RV112FF catalog covers linear tapers from 1 kΩ to 500 kΩ and 1 MΩ; WaveX
uses the 20 kΩ value (order code `0B20K`). TLC5947 is retained for the temporary bench LED backend;
PCA9956B is the end-state LED driver.

### Not yet held

Downloads failed from this environment (analog.com timed out; Mouser and the
Electro-Smith CDN refused). Add them with the same checks when available:

| Component | Where to get it |
| --- | --- |
| AD1938 codec (selected) | [Analog Devices, Rev. E](https://www.analog.com/media/en/technical-documentation/data-sheets/ad1938.pdf) |
| Daisy Seed (current backend) | [Electro-Smith hardware docs](https://daisy.audio/hardware/) |
| JD9365 panel controller, GT9271 touch controller | Waveshare, [8-DSI-TOUCH-A wiki](https://www.waveshare.com/wiki/8-DSI-TOUCH-A) |
| DIN MIDI optocoupler | part not yet chosen |

## Verification and updates

All 17 retained files were checked for a PDF signature, parsed with `pdfinfo`, and had
their identifying text inspected with `pdftotext`. These checks establish
document identity and readability; they do not validate a circuit or select
a replacement component.

The PDFs are unchanged vendor documents and retain their original copyright
notices. The project's software license does not replace those notices.
The download-source column records the actual source of each saved copy.
[`SHA256SUMS`](../datasheets/SHA256SUMS) records their downloaded bytes. From the
repository root, verify the local copies with:

```sh
cd hardware/datasheets
sha256sum -c SHA256SUMS
```

When updating a PDF, check its document ID, revision, and applicable parts,
then update this index and its checksum together.

## Related

- [SoMLabs VisionSOM-RT117x documentation hub](https://wiki.somlabs.com/index.php/VisionSOM-RT117x)
- [Live SoMLabs module datasheet and pinout](https://wiki.somlabs.com/index.php/VisionSOM-RT117x_Datasheet_and_Pinout)
- [Hardware working instructions](../AGENTS.md)
- [Canonical WaveX architecture](../../docs/architecture.md)
