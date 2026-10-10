WaveX · frontend board · rev A prototype · 1 build + \~20% spares

# WaveX Front Panel BOM

16 Hall-effect step/pad keys with velocity and per-key LEDs, about 28 menu tact switches, 16 indicator LEDs, 2 encoders and 4 endless pots, all on the ESP32-P4.

## Does the ESP32-P4 need help?

**No extra processor needed.** Scanning 16 Hall channels at 4 kHz each is about 64k samples/s. An external SPI ADC with auto-sequencing and DMA does the conversions, and the P4 only compares numbers against thresholds. Pin the scan task to the second HP core so LVGL never delays it.

**64 kS/s**16 keys × 4 kHz scan rate

**\~6 %**SPI bus time at 20 MHz (≈1 µs per 16-bit frame)

**\<1 %**one 400 MHz core: about 50 cycles per sample

**250 µs**timing resolution; a hard hit spans 12–40 samples

Use the ADC in Auto-1 mode (it steps through the channels itself and tags each result with its channel number). Queue SPI DMA transactions from a GPTimer and process each 16-channel frame in one pass. A small co-processor (RP2350 class, \~$1) is only worth it if both general-purpose SPI controllers end up in use (the backend link takes one) or if you want key timing fully separate from the UI.

**Correction:** earlier I suggested the Allegro A1324 Hall sensor. It runs only on 5 V. Use the TI DRV5056, which works at 3.3 V, instead.

## Parts and counts

| Function | Part | Need | Order | Notes |
| --- | --- | --- | --- | --- |
| Hall-effect step / pad keys (16) |  |  |  |  |
| Key switch | Gateron KS-20 magnetic (e.g. Magnetic White or Jade Pro)verify | 16 | 20 | Has a magnet in the stem and no electrical pins. Buy a heavier-spring version for drumming; the 30 gf Jade false-triggers easily. Needs a switch plate (\~1.5 mm) unless you buy the PCB-mount version with locating pegs. |
| Keycap | MX-stem 1u translucent (e.g. SparkFun R2 translucent) | 16 | 20 | Clear relegendable caps also work if you want printed labels. |
| Hall sensor | TI DRV5056A3, SOT-23new | 16 | 20 | Unipolar, analog, runs at 3.3 V. The A3 is rated 50 mV/mT over a 79 mT range at 5 V; it is lower at 3.3 V, so check the datasheet table. |
| Hall sensor (A/B test) | TI DRV5056A4, SOT-23 | — | 10 | 25 mV/mT over 158 mT at 5 V. Gateron doesn't publish its magnet strength, so build one key with each version and keep the one that uses more of the ADC range without clipping. |
| Key LED | Kingbright KPTR-3216SURCK, red, reverse-mount 1206 | 16 | 20 | Mounted on the back of the board, shining up through a cutout under the switch's LED window. |
| Sensor filter R | 1 kΩ 0603 1 % | 16 | 25 | RC low-pass filter, about 3.4 kHz with the capacitor below. |
| Sensor filter C | 47 nF 0603 C0G/X7R | 16 | 25 | Also acts as the charge reservoir for the ADC's sampling input, so no op-amp buffer is needed. |
| Sensor decoupling | 100 nF 0402/0603 | 16 | 25 | One per sensor, placed at its VCC pin. |
| Analog front end |  |  |  |  |
| Key ADC | TI ADS7953SBDBT, 12-bit, 16 ch, 1 MS/s, TSSOP-38new | 1 | 2 | About $5.17 at LCSC. All 16 channels go to the keys, so the pots stay on the MCP3208. |
| ADC reference | REF3030 (3.0 V) + 10 µFverify | 1 | 2 | Use range 1 (0 to VREF) with VA = 3.3 V. Confirm the allowed VREF range in the ADS7953 datasheet. |
| Clean 3.3 V rail | TI TPS7A2033 low-noise LDO | 1 | 2 | Feeds the sensors and the ADC's analog supply only. The LEDs and logic stay on the digital 3.3 V rail. The 16 sensors draw roughly 40 mA in total. |
| Pot ADC | MCP3208have | 1 | — | Reads 4 endless pots (8 wipers). Shares the SPI bus with the ADS7953 on a separate chip-select, at its own slower clock. |
| Menu / function switches |  |  |  |  |
| Tact switch | E-Switch TL1105SPF160Q (or the gold-contact version)verify | 28 | 34 | 2.8 mm square actuator. Check the datasheet: straight pins are SP, right-angle are JA. |
| Cap | E-Switch 1C series, rectangular concave (1CBLK, 1CRED…) | 28 | 34 | Mix colors by function group. |
| Keypad scanner | TCA8418have | 1 | — | Uses about 30 of its 80 matrix positions (28 tact switches plus 2 encoder push switches). |
| Anti-ghosting diodes | 1N4148WS (SOD-323) | 30 | 36 | Optional, but cheap insurance if you press several menu keys at once. |
| LEDs and drivers |  |  |  |  |
| LED driver | NXP PCA9956B, 24-channel constant-current sinkhave | 2 | 3 | 32 LEDs (16 keys + 16 indicators) need two chips (48 channels), which leaves 16 spare for lighting tact switches later. Each chip needs its own I²C address strap and one REXT resistor. |
| Indicator LED | 3 mm red THT, or 0805 red + light pipe | 16 | 20 | Same red as the key LEDs so the panel looks uniform. |
| Light pipe (optional) | Bivar PLP1-3MM-F or VLP series | 16 | 20 | Only needed with SMD indicator LEDs. Length depends on the PCB-to-panel distance. |
| Knobs |  |  |  |  |
| Encoder / pot knob | Sifam DRN170, 17 mm soft-feel, 6 mm D-shaft | 6 | 8 | 2 encoders + 4 endless pots. Check that the RV112F shaft is a D shaft before ordering.verify |

Not listed because they don't change: ESP32-P4-Core, the encoders and RV112F pots, the MIDI parts and the display.

## Per-key schematic block (×16)

One hierarchical sheet repeated 16 times. Each copy has four ports: `3V3A`, `AGND`, `HE_OUT` (to an ADS7953 channel) and `LED_K` (to a PCA9956B output).

### Footprint and layout rules

- **Sensor in the center.** Put U1 directly under the stem magnet, and take the position from Gateron's footprint drawing for the exact switch, not from a generic MX footprint. The SOT-23 version senses the field perpendicular to the board, which is the right direction here.
- **LED in the window.** D1 sits about 5.08 mm north or south of center (match the switch's LED window) in a 1206 cutout so the reverse-mount LED shines through.
- **Separate analog from LED PWM.** Keep `HE_OUT` traces on the inner layer over a solid AGND plane and the `LED_K` traces on the opposite side. Join AGND and digital ground at one point near the ADS7953.
- **Keep C2 at the ADC pin, not at the sensor.** The trace between R1 and the ADC can be long; the capacitor belongs at the ADC end.
- **Add test points.** One test point on `HE_OUT` per key makes calibration and scope checks easy.

### KiCad netlist for the hierarchical sheet

```
U1  DRV5056A3QDBZR   SOT-23   1:VCC→3V3A  2:OUT→N_HE  3:GND→AGND
C1  100n  0402       3V3A — AGND        (at U1 pin 1)
R1  1k    0603       N_HE — HE_OUT
C2  47n   0603       HE_OUT — AGND      (place at ADS7953 pin)
D1  KPTR-3216SURCK   1206 reverse   A→3V3  K→LED_K
Ports: 3V3A, AGND, HE_OUT, LED_K, 3V3
```

Check the DRV5056 SOT-23 pin order against the TI datasheet before drawing the symbol. DRV5056 pinouts differ between the SOT-23 and TO-92 packages.

### Firmware sketch (per key, running on core 1)

```
pos = (raw - rest[k]) / (bottom[k] - rest[k])     // 0.0 at rest, 1.0 bottomed out, per-key calibration
IDLE:     pos > 0.15 → t0 = now, ARMING
ARMING:   pos > 0.70 → vel = curve(now - t0), NOTE_ON(k, vel), HELD
          pos < 0.10 → IDLE                       // half-press abandoned
HELD:     pressure = clamp((pos-0.85)/0.15)        // optional pseudo-aftertouch
          pos < 0.45 → NOTE_OFF(k), IDLE          // hysteresis allows fast re-hits
```

## Sources

- [TI DRV5056 sensitivity options (Mouser)](https://www.mouser.in/new/texas-instruments/ti-drv5056-sensors/)
- [DRV5056 datasheet](https://www.ti.com/lit/gpn/drv5056)
- [ADS7953SBDBT at LCSC](https://www.lcsc.com/product-detail/C701092.html)
- [ADS7953 product page](https://www.ti.com/product/es-mx/ADS7953)
- [ADS7953 at Farnell](https://lt.farnell.com/texas-instruments/ads7953sbdbt/12bit-adc-sar-16ch-1msps-38tssop/dp/1645402)
- [Kingbright KPTR-3216SURCK at RS](https://uk.rs-online.com/web/p/leds/8624581)
- [Gateron Jade magnetic switch](https://mechanicalkeyboards.com/products/gateron-jade-magnetic-he-30g-linear-plate-mount-switch)
- [Gateron KS-20 Magnetic White](https://www.gateron.com/products/gateron-ks-20-magnetic-white-switch-set)
- [ESP32-P4 ADC continuous driver (ESP-IDF)](https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/api-reference/peripherals/adc/adc_continuous.html)
- [EEVblog: Hall-effect keyboard design review](https://eevblog.com/forum/projects/%28review-request%29-newbie-with-a-schematic-and-pcb-for-a-hall-effect-keyboard)
- [E-Switch 1CBLK at DigiKey](https://www.digikey.be/en/products/detail/e-switch/1CBLK/101370)
- [Sifam DRN170 at RS](https://uk.rs-online.com/web/p/potentiometer-knobs/2527020?gb=s)
- [Bivar PLP1-3MM-F at RS](https://nz.rs-online.com/web/p/led-light-pipes/9168742)
