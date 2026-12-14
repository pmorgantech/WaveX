# WaveX UI Design Constraints

A brief for design work (human or AI). Display configuration updated for
8-DSI-TOUCH-A bring-up on 2026-09-16;
RGB565 scanout was confirmed working on 2026-09-18; the remaining panel
checks are tracked in HV-018. Other constraints are checked
against the code as of 2026-09-05 — file references inline so it can be
re-verified when things change. If a design conflicts with this page, the
design loses.

Companion doc: [`ui-architecture.md`](ui-architecture.md) — how the UI code is
structured, and how to build a page.

## The paste-ready brief

> Design screens for a hardware groovebox/sampler with an **8-inch 1280×800
> landscape touchscreen** (800×1280 panel, PPA-rotated 90°), rendered
> with **LVGL 9.5** at **RGB565** (16-bit color, no alpha-heavy effects).
>
> **Fixed chrome, not negotiable:** a 64 px header (an accent rail and the
> page title left, then the page's context line; output meters, engine-CPU
> readout and the SHIFT chip anchored right), a 3 px rule beneath it that
> turns shift-coloured while Shift is latched, and a 96 px softkey bar at the
> bottom holding **exactly 6 equal-width cards**. A tabbed page draws its tabs
> as chips in the header between the context line and the meters (a 56 px
> in-content bar is the legacy form), and a page may add one status pill
> there (PLAYING, LINK OK, APPLIED) filled in the ok/warn/error/accent tone.
> The context line yields to both and hides below a readable width.
> Softkey labels are the page's primary actions and can change with state
> (e.g. "Audition" ↔ "Stop"). Labels always name the action or destination of
> a press, never the current state: Card view offers "Memory", an enabled arp
> offers "Arp Off", and a page cycle names its next page, including wraparound.
> Current state belongs in the header or page content; LED state is explicit
> metadata independent of the label. **Step pairs** follow what they step: a
> value gets `-` / `+` (`Value -`, `Oct +`, `Zoom -`), a choice among items
> such as a field, pad, lane, lock, Track or page gets `<` / `>` with the arrow
> on the outside (`< Param`, `Param >`, `< Pad`, `Pad >`), and a list walks
> with `Previous` / `Next` (`Previous 20` when it pages). Use a pair only
> where no encoder does the job (navigation conventions below). A key whose press
> opens a further step before the action completes (a name sheet, picker or
> confirmation) ends in `...` (`Rename...`, `Save as...`, `Clear row...`); a
> destination key (`Files`, `Notes`, `To Voice`) and an immediate action do
> not. A prompt that takes over the row puts **Cancel in slot 0**, displacing a
> page's own slot-0 toggle for its duration; a job cancel is an action named
> with its job (`Cancel copy`). At most one key per row is **primary** (filled
> in the accent); a **destructive** key keeps the neutral card and reads in
> the error colour; an action that is unavailable leaves its cell as a ghost
> outline; one that exists but is disabled stays a dimmed card. Either way
> the row never reflows. The usable content area is therefore
> **1280×637 px**.
>
> **Input model:** capacitive touch, plus a **rotary encoder** that moves
> page-defined selection/values and clicks to activate, plus a hardware
> keypad whose SOFT keys invoke the displayed actions. There is no encoder
> focus traversal of the softkey bar. Preserve panel access to interactions. No hover states or pinch/rotate gestures. Independent touches on separate
> controls are supported (up to five contacts); two-finger panel verification
> remains open in the roadmap.
>
> **Typography:** two faces, eleven sizes, and nothing else exists on the
> device — naming another size is a link error. Montserrat for prose at 14
> (micro), 18 (small: hints, caps field names), 22 (body, tab chips), 26
> (title: card titles, softkey labels), 30 (heading: page title, row titles)
> and 36. JetBrains Mono for anything read as a number at 14,
> 18, 26, 38 and 48 (hero values). Use the mono face for
> values that update live: it is tabular, so a changing digit does not shift
> the widgets beside it. Roles are named `UI_FONT_*` in `ui_theme.h`; snap a
> design to the nearest existing step rather than adding a font table.
>
> **Color:** a theme built from named roles, not literals — background,
> chrome (header and softkey bar), card, card-alt, line, foreground, dim,
> dimmer, accent, accent-foreground, ok, warn, shift, error. One accent per
> theme marks focus, selection and the primary key; green, amber and red are
> reserved for status, and red also means record or destructive. Six
> palettes (`neutral` — the design's Graphite — `midnight`, `stagelight`,
> `amber`, `teal`, `contrast`) are selected at compile time with
> `-DWAVEX_UI_THEME=<name>`; they re-map colours only, so a design that fits
> one fits all of them. Design against the roles, never a hex value.
> Gradients and large blended areas still consume rendering bandwidth.
>
> **Rendering budget:** LVGL draws a complete landscape image in PSRAM;
> PPA rotates damage into an inactive native buffer and the driver switches
> buffers at frame completion. Physical tear-free acceptance remains open;
> **large animated regions remain expensive**. UI runs
> at 30 FPS max. Fine for: audio meters (already
> update at 30 FPS), progress bars, list scrolling, small spinners. Avoid:
> full-screen animations, parallax, large moving images, video-like effects,
> per-frame full redraws.
>
> **Pick the control by how many values it has:** two → a toggle (96×56),
> three to five → a segmented control, six to sixteen → a cycle (tap to
> advance, dots show the position), a channel or slot number → a stepper,
> continuous → a value card with a fill bar. No two-position sliders. Help
> text is one hint line above the softkeys. Naming uses one keyboard sheet
> over dimmed content, on every naming screen. Touch targets are at least
> 64 px. Encoder focus is a 2 px accent ring plus an E1–E4 badge on the
> card. All of these exist as shared widgets (`ui_controls.h`,
> `ui_name_sheet.h`, `ui_value_tile.h`); compose them before drawing.
>
> **Build from these LVGL widgets** (all enabled in this firmware): label,
> button, button-matrix, bar, slider, arc, chart, table, list, roller,
> dropdown, checkbox, switch, spinner, line, image, canvas (for custom drawing
> like waveforms — one already exists for waveform preview), tabview. Custom-
> drawn widgets are possible but each one is C code someone must write and
> maintain — prefer composing standard widgets. `lv_line` in particular is
> enabled and is the cheap way to draw an envelope or response curve; it does
> not need a canvas.
>
> **Screens are stack-navigated**: pages push/pop with the header title
> updating; Back is the panel BACK key and the header icon, never a
> softkey. Widgets are recreated on every page entry, so designs should not
> depend on preserved off-screen state.
>
> **Navigation conventions (2026-12-13):** the encoders choose and the
> softkeys act.
> - `NAV_A` moves the selection: parameter, step, slot, pad or list row.
> - `NAV_B` changes the selected value. There is no edit mode.
> - Pushing either encoder opens or runs the selection.
> - No softkey pair duplicates an encoder (`< X` / `X >`, `Value -` /
>   `Value +`).
> - Softkey slot 0 is the view or context (Hear A/B, Keys/Pads, Grid/Locks),
>   slot 5 the main commit (Apply, Use, Save, Confirm) and slots 1–4 the
>   page's actions. In a prompt, Cancel is slot 0 and Confirm slot 5.
> - Shift lasts one press. Its row holds only rare or destructive actions:
>   never a copy of the normal row, and nothing used often.
> - A choice of more than three values is a scrolling pick list, as on
>   Sample → Process, not a key that cycles.
>
> Pages are converting in stages (roadmap, "Menu navigation redesign").
>
> **Data freshness:** values from the audio engine (meters, playback state,
> file lists) arrive asynchronously and update at most at 30 FPS; file
> listings arrive in pages of 20 entries and may take visible time — lists
> need a "loading" presentation, not a blank flash.

Voice's in-content tab strip is 64 px high (the touch-target minimum) and carries
only the seven sound-editor tabs, across the full width. It once held a separate
128×64 **Browse** button; Voice browsing and import moved to Browse mode's Voices
page (Stage 7b). Compared with the shared 56 px strip, its editor bodies have 8 px
less height. See [Voice Browser](ui-architecture.md#voice-browser-as-built-2026-09-11-moved-2026-10-09).

## Where each claim comes from

| Claim | Source |
|---|---|
| 800×1280 panel, 8-inch, MIPI DSI | `CONFIG_BSP_LCD_TYPE_800_1280_8_INCH_A` in `firmware/esp32/sdkconfig`; Waveshare ESP32-P4 Nano BSP |
| PPA rotation to landscape | `rotated_scanout.cpp`, RGB565 direct image with `LV_DISPLAY_ROTATION_90`; `DisplayManager` starts the BSP |
| LVGL 9.5.0, RGB565 | `main/idf_component.yml` pins `lvgl/lvgl: >=9.4,<10`; `firmware/esp32/dependencies.lock` resolves **9.5.0**. `CONFIG_LV_COLOR_DEPTH=16` |
| Complete draw image and native front/back buffers in PSRAM | `rotated_scanout.cpp`; ownership in [architecture §7](architecture.md#7-dma-cache-and-timing-rules-normative) |
| Header 64 px / rule 3 px / softkeys 96 px / 6 cards / content 1280×637 | `UI_HEADER_HEIGHT`, `UI_SHIFT_RULE_HEIGHT`, `UI_HOTKEY_HEIGHT`, `UI_CONTENT_HEIGHT` in `components/ui/styles/ui_theme.h`; `NUM_SOFTKEYS = 6` in `ui_softkey.h` |
| Header tab chips, status pill, context yielding | `HeaderTabs` (`ui_header_tabs.h`), `UIPage::headerStatus()`, `UINavigator::layoutHeader()`; `tabGroupCreate(parent, TabBar::Header)` |
| Softkey roles; empty vs disabled | `SoftkeyRole` in `ui_softkey.h`; `SoftkeyBar::applyLook()` in `ui_softkey_bar.cpp` |
| Shared static styles | `uiStyles()` in `components/ui/styles/ui_styles.h` |
| Toggle / segmented / stepper / cycle / hint / card / badge | `components/ui/components/ui_controls.h` |
| Name-entry sheet and keyboard maps | `components/ui/components/ui_name_sheet.h` |
| Fonts | `CONFIG_LV_FONT_MONTSERRAT_*` in `sdkconfig.defaults`; mono tables in `components/ui/fonts/` (regenerate with `scripts/gen_ui_fonts.sh`); role mapping in `ui_theme.h` |
| Palette, six compile-time themes | `WX_RGB_*` in `components/ui/styles/themes/`, roles in `ui_theme.h`, selection in `components/ui/CMakeLists.txt` |
| Widget set | `CONFIG_LV_USE_*` in `firmware/esp32/sdkconfig` |
| 30 FPS cap | `vTaskDelay(pdMS_TO_TICKS(32))` in `main/ui_task.cpp` |
| Encoder + touch + keypad | `InputDispatcher`, GT9271 touch via the GT911 driver, TCA8418 keypad component. Note the encoder moves focus *within a page* (`UIPage::onInput`); there is no focus concept on the softkey bar, so a softkey is reached by touch or by a panel SOFT key, never by scrolling to it |
| Pages recreated on entry | `ui-architecture.md` "Known Limitations" #2 |
| Browse pagination, 20/page | `file_browser.cpp` (`entries_per_page = 20`) |

## Avoiding unnecessary redraws

LVGL local-style setters invalidate widgets even when the value is unchanged.
Cache visible state before calling them from recurring page services. Keep
callback/action replacement independent of this visual cache. Dense grids use
explicit flat styles without inherited blurred shadows or transitions; remove
inherited styles before setting geometry because coordinates are style-backed.
The [UI responsiveness measurements](ui-latency-notes.md) quantify this cost.

## Display bring-up and remaining limits

The [8-DSI-TOUCH-A wiki](https://www.waveshare.com/wiki/8-DSI-TOUCH-A)
identifies JD9365 and GT9271. The existing Waveshare BSP selects the 8-inch
JD9365 driver, its vendor DPI timing preset and two DSI lanes at 1500 Mbps.
It owns panel/touch initialization and I2C brightness; WaveX does not create
another driver or bus. No dependency upgrade is needed.

RGB888 produced a stable scrambled physical image despite a clean LVGL
snapshot. The 2026-09-18 RGB565 comparison restored a readable display with
the same geometry, PPA rotation and timing, so RGB565 is the default. The
specific RGB888 failure remains undiagnosed; see [HV-018](hardware-validation.md#hv-018--8-inch-display-bring-up).

The BSP owns two native RGB565 DPI buffers (4,096,000 bytes). WaveX's
first-party DSI adapter owns a cache-aligned complete landscape image
(2,048,000 bytes), renders in direct mode with 16 LVGL tiles, and rotates
completed damage into the inactive buffer. It repairs prior damage before
switching buffers and waits for safe retirement of the old front. See the
[architecture's DMA rules](architecture.md#7-dma-cache-and-timing-rules-normative)
for ownership, cache and callback ordering. Board pixel comparisons verify
rotation and preservation of unchanged regions; physical tearing, orientation,
colours and sustained load still require HV-018b/d/f/g.

`WAVEX_DISPLAY_FRAME_HANDOFF_ENABLED` in `hardware_config.h` selects this path.
Setting it to zero is a legacy measurement control: the port uses two
800×80-pixel partial buffers and PPA scratch, then copies into active scanout,
which can tear. The BSP's own tear-avoidance option still disables rotation;
do not enable it for this landscape panel. The first-party adapter wraps the
public DSI add/remove entry points without modifying managed components or
using private port data. The LVGL task, tick and touch handling remain in the
port/BSP. Display restart/complete BSP teardown remains E-STOP1.
See the [pinned port documentation](https://components.espressif.com/components/espressif/esp_lvgl_port/versions/2.8.0~1/readme).

The controller supplies native 800×1280 coordinates; LVGL rotates pointers
to the landscape canvas. Corner taps and simultaneous controls still need
panel verification. WaveX exposes five contacts; the pinned GT911 driver
rejects reports containing more than five even though GT9271 hardware
supports ten. Raising the configuration limit alone does not fix that.
The BSP writes backlight register `0x96` at I2C address `0x45`, whereas the
wiki says `0x86`. Retain the BSP behavior until brightness and blank/wake
are verified on the actual panel. The screenshot transport deliberately
captures RGB565 through a separate LVGL snapshot, not the scanout framebuffer.

## Iterating with Claude Design

1. Paste the brief above, plus a screenshot or description of the current
   screen, plus what is wrong with it.
2. Ask for the design as a **wireframe with px dimensions and widget names
   from the list above** — not a bitmap mockup. A design expressed as "bar
   widget, 400×24, x=40 y=180, green #4CAF50 on #333333 track" translates to
   LVGL directly; a Figma-style rendering does not.
3. Reject anything that needs per-frame animation of large areas, fonts
   outside the list, alpha compositing, or more than 6 bottom actions.
4. Ask for colours as role names (accent, card, dim, ok, warn), not hex. A
   design pinned to specific hex values silently only works in one theme.
