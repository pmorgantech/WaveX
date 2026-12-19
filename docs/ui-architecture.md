# WaveX UI Architecture and Navigation

**Status:** As-built framework reference, reviewed 2026-09-13. This document
owns navigation, page lifecycle and UI threading. Display dimensions, fonts,
palette and rendering limits live in
[ui-design-constraints.md](ui-design-constraints.md).

## Contents

- [Runtime owners](#runtime-owners)
- [Navigation structure](#navigation-structure)
- [Page contract and lifetime](#page-contract-and-lifetime)
- [Input and softkeys](#input-and-softkeys)
- [Cross-task updates](#cross-task-updates)
- [Adding a page](#adding-a-page)
- [Verification and remaining work](#verification-and-remaining-work)
- [UI generations](#ui-generations)

## UI generations

A UI generation names a design, not a firmware release; it never changes
`VERSION`. The last commit of each generation is marked with an annotated
`ui/<generation>-final` tag, and a new generation's first commit with
`ui/<generation>-start`.

| Generation | Defined by | Marker |
|---|---|---|
| v1 | Original page set before the redesign | none (pre-dates the scheme) |
| v2 | The WaveX UI v2 design: Graphite theme and role palette, 64 px header with chip tabs, six-card softkey bar, root 4x2 card menu, Project/Mixer/Voice/Sample/Settings roots, Track-addressed Voice editors | `ui/v2-final` at `0a833125` |
| v3 | Project Voice Pool workflow: the [Banks](#banks-ui-v3-2026-10-07) import grid (first page), then the Pool slot view, Pool-addressed sound editing, revised softkey and jump-key rules (jump keys were replaced by mode keys in Stage 7d) | `ui/v3-start` at the Banks page commit |

## Runtime owners

| Owner | Responsibility |
|---|---|
| `DisplayManager` | Starts the BSP display, configures PPA rotation, exposes panel/display handles and services brightness/blanking |
| `rotated_scanout.cpp` | Owns the complete landscape draw image, PPA rotation and frame-complete handoff of the BSP's native buffers; see [DMA ownership](architecture.md#7-dma-cache-and-timing-rules-normative) and [display constraints](ui-design-constraints.md#display-bring-up-and-remaining-limits) |
| BSP + `esp_lvgl_port` | Own the GT9271 controller through the GT911 driver, LVGL tick and rendering task; do not initialize a second touch driver or tick |
| `MultiTouchInput` + `multi_touch_port.cpp` | Adapt the BSP touch registration to five independent pointers, sampled together under the LVGL port lock |
| `UINavigator` | Owns the page stack and shared header/content/softkey chrome |
| `UITask` | Drains queued panel/encoder input and services deferred application updates |
| LVGL port task | Runs LVGL timers, touch events and rendering |
| UART receive task | Parses messages and publishes data; never calls page/widget APIs |

Both the application UI task and LVGL port task can execute UI code.
The shared `lvgl_port_lock()` / `lvgl_port_unlock()` serializes their
access to LVGL and UI state. Input dispatch takes this lock per event;
LVGL events and timers execute within the port's handler context. Do not
describe this as one FreeRTOS task owning every callback.

The two UI task stacks are configured independently; see the task inventory
in [architecture.md](architecture.md#43-esp32-frontend-runtime-model).
Page construction can execute through either input path, so inspect both
high-water marks on hardware.

`DisplayManager` is a singleton, as are the navigator and input dispatcher.
The UI component depends on `frontend_contracts`, a declaration-only component
containing `ICommInterface`, backend API declarations, statistics values and bounded
queue helpers. `main` supplies their implementations and depends on UI; UI does
not depend on `main`. Startup injects `UISharedContext` with the browser interface
and encoder/panel snapshot callbacks before UI tasks/listeners start. The debug
console belongs to `main`. Pages still use the public `inter_mcu_*` service APIs;
this is not a claim that every backend operation is virtualized.

The UI owns the atomic content-change signal. Background tasks set it without
accessing the application task object; the UI task consumes it.

## Navigation structure

The panel has six lit **mode** keys. A mode is the navigation root and one flat
row of **tabs**; the header shows the row, TAB_PREV/TAB_NEXT step it, and the
EDIT key jumps from a list to its editor. Above the modes sits the
[main menu](#main-menu-home), where the device boots. History: decisions 17-21,
Stages 7d and 7e in the [Voice/Preset roadmap](voice-preset-roadmap.md).

### Keys

| Key | Behaviour |
|---|---|
| SAMPLE, VOICE, PRESET, SEQUENCE, SYSTEM, PLAY (panel order) | `UINavigator::selectMode()`: opens the mode at its last-used tab (remembered per mode) and replaces the whole stack. Pressing the lit key again goes to the first tab and drops pushed sub-pages. The lit LED is `activeMode()`. |
| TAB_PREV, TAB_NEXT | Step the open mode's tabs and wrap. Ignored on a pushed sub-page (no strip is shown there). No LED. |
| EDIT | Edits the focused item: see [EDIT key](#edit-key). Lit when it would do something (`canEdit()` of the live tab). |
| BACK | `UINavigator::back()`: pops a pushed sub-page (picker, dialog, editor opened from a list); at a mode's root goes Home; does nothing on the main menu. |
| SHIFT | Latched modifier; selects the shifted softkey row. |
| SOFT1-6 | The displayed softkey. |
| NAV_A_PUSH | Select. On the EDIT lists it does what EDIT does where Select had no other meaning. |
| TRACK_PREV / TRACK_NEXT | Change the current Track. The header's Track chip is the touch route: it opens the [Track picker](#track-picker). |
| PLAY_STOP | Global transport (below). |
| REC | Global sequencer record (below). |

The matrix positions of the mode, TAB and EDIT keys are provisional until the
panel PCB exists; the one key-map table is in `hardware_config.h`
([panel controls](features/panel-controls.md#34-control-inventory-v1)). A tab
that cannot be left (an unsaved or in-flight edit, `canLeave()`) refuses a mode
key, a tab key, a tapped chip, BACK and the Home icon. Boot lands on the main
menu.

### Main menu (Home)

`createMainMenuPage()` is the page the device boots on, the Home icon opens and
BACK reaches from a mode's root (Voice/Preset decision 21). It is not a mode and
has no tabs: `UINavigator::activeMode()` is `UiMode::None` and `isHome()` is true,
so all six mode LEDs are off. Six cards, three by two, mirror the mode keys in
panel order (Sample, Voice, Preset, Sequence, System, Play). Each card shows the
mode name, the mode's tab names (from `ui_mode.h`, so the card and the strip
agree) and, for the modes that act on a cursor object, that object in the header
chips' text: Sample `S<id>`, Voice `V<slot> <name>`, Preset `P<slot> <name>`,
Sequence and Play the Track chip; System shows none. Touching a card, or Select
on the focused card (the encoder moves the focus), calls `selectMode()`, so it
opens the mode at its remembered tab exactly as the mode key does. The primary
**Load sample** softkey opens Sample -> Samples in Card view regardless of the
remembered tab; **Play** opens Play -> Perform. `goHome()` unwinds pushed sub-pages the way a mode switch does and
honours `canLeave()`; with the main menu already open it does nothing. There is
no Browse/Edit/Play grouping and no hub.

Boot shows the Init sound: the Daisy builds Voices and Presets 1 to 4 from the ROM
waveforms and binds Track 1 to Preset 1 (Stage 8b), so the header chips read
`T1 | P1 Init Saw | V1 Init Saw` and the Preset, Voice and Sequence pages open on a
playable sound instead of an empty session. The Track binding the Daisy pushes carries
the Preset's identity (`preset_id`, `preset_revision`; the Daisy had left both zero until
this stage, which kept the Preset cursor from following the Track).

### Tab rows

| Mode | Tabs |
|---|---|
| Sample | Record, Samples, Edit, Process |
| Voice | Voices, Osc, Map, Env, Amp, Filter, Mod, LFO, Tags |
| Preset | Presets, Edit, Banks |
| Sequence | Steps, Patterns, Songs, Tracks |
| System | Projects, Display, Storage, MIDI, System, Calibrate, Pots, Diagnostics |
| Play | Perform, Arp, Mixer, Global LFO |

The rows are `ui/ui_mode.h`; `UITabHostPage` (one per mode, registered in
`ui_navigation_integration.cpp`, tab pages in `ui_modes.cpp`) builds each tab
page lazily on first visit and keeps it for the life of the host. A hidden tab
releases its timers, listeners and widget pointers as any page does.

- **Voice:** the Voice editor's stages, one page each, all editing the cursor
  Voice. Map is Key Map or Pad Map according to the Voice's mode (the page
  rebuilds as the other kind). Voice-file import is Voices -> Import only.
- **Sample:** Samples is the merged Sample Manager and card browser (below).
  Process acts on the cursor Voice and the zone last chosen on Voice -> Map
  (its Process softkey sets it) and says so when there is no Voice.
- **Preset:** Edit edits the cursor Preset.
- **Sequence:** Steps is the sequencer grid (Notes stays a pushed sub-page of
  Steps); Tracks is [Track setup](#track-setup-page).
- **System:** Projects is [Project files](#project-files); Diagnostics is one tab
  with its own page selector (either encoder, or a numbered strip under the
  cards; the header context line names the page showing); the rest are the settings below.
- **Play:** Perform has a Pads/Keys toggle (SOFT1, labelled with the destination
  surface); Arp is its own tab; Mixer holds the Scene snapshots in its Scenes view.

### EDIT key

EDIT sets the global cursor from the focused item and opens the mode's editor
tab (`UINavigator::openModeTab`). Where a page already had a softkey for the
same action (Presets Edit, Samples Edit) the softkey and EDIT are one action.

| Tab | EDIT opens | Notes |
|---|---|---|
| Sample -> Samples (Memory view) | Sample -> Edit for the focused sample | Select was Assign, which is removed, so Select is EDIT too. Card view has no EDIT; Select opens a folder or starts Load & Play. |
| Voice -> Voices | Voice -> Osc | |
| Preset -> Presets | Preset -> Edit | Select is EDIT in Browse mode only; in Export mode it marks Presets. |
| Preset -> Banks | n/a | The grid shows the open Bank file, not working Presets (import them first). Select still toggles the mark. |
| Sequence -> Patterns | Steps | Selects the focused Pattern (`SEQ_SLOT_SELECT`) and opens Steps when the Daisy confirms; an already-working Pattern opens Steps at once. |
| Sequence -> Songs | Steps | Selects the focused section's Pattern and opens Steps. |
| Sequence -> Steps | n/a | Select toggles the step. |
| Play tabs | Preset -> Edit for the current Track's Preset | The cursor follows the Track first. n/a when the Track plays no Preset. |

The EDIT LED is `canEdit()` of the live tab; the tab host also consults its
mode's fallback. Cross-mode softkeys use the same API instead of pushing
duplicate list pages: Presets -> Voices, Presets Import -> Banks, Banks ->
Presets, Song -> Patterns/Projects, Steps -> Patterns, Patterns -> Songs, Mixer
-> Tracks, MIDI receive channel -> Tracks, Preset Edit's Edit Voice -> Voice ->
Osc, LFO -> Global LFO.

### Voice editor keys (2026-12-13)

On every Voice stage except Tags, `NAV_A` walks the parameters and `NAV_B`
changes the focused one; there is no Edit mode. Env, Mod and LFO lead with a
selector row (ENV, SLOT, LFO) that `NAV_B` turns; on Env the envelope pane
shows "ENV n OF 3", lights when that row has focus, and a tap moves to the
next envelope. The normal row is **Key Map** (0), the stage's actions (1–3)
and **Revert** (4), **Apply** (5): Osc has Sample Map, Playback... and
Polyphony; Env has Polyphony and Mod; Amp and Filter have Polyphony; Mod has
Polyphony and Clear; LFO has Polyphony and Global LFO. The Shift row is empty
on every stage. Tags: either encoder walks the categories, a push or
**Toggle** (3) flips one, then Revert (4) / Apply (5).

### Map and card picker keys (2026-12-13)

Stage C of the menu navigation redesign. The Actions overlay and the
Previous / Next, Previous 8 / Next 8, Previous 20 / Next 20 and `< Pad` /
`Pad >` keys are gone; the encoders choose and the softkeys act.

- **Pad Map.** `NAV_A` walks the sixteen pads; `NAV_B` changes the selected
  pad's choke group. A push of either encoder auditions a populated pad and
  opens Choose sample on an empty one. Normal row: Use Keys · Choose sample ·
  From card... · Sound · Process · Fill pads... (New drum kit... when no Voice
  is selected). Shift: Rename... · Save copy... · Clear pad · New drum kit...
- **Key Map.** `NAV_A` walks the 32 zones; `NAV_B` jumps a page of 8 zones,
  keeping the row within the page. A push auditions. Normal row: Use Pads ·
  Choose sample · From card... · Audition · Process · (New keys... when no
  Voice is selected). Staged ranges replace slots 4 and 5 with **Revert** and
  **Apply**. Shift: Rename... · Save copy... · Clear zone · New keys... · New
  drum kit...
- **Prompts.** Names, Confirm New, Confirm Mode and the Samples overlay put
  **Cancel** in slot 0 and the commit (**Confirm**, **Create drum kit**, **Use
  Keys** / **Use Pads**, **Apply samples**, **Assign**) in slot 5. The Save copy
  name sheet's **Include WAVs** toggle is slot 1.
- **Samples overlay.** `NAV_A` moves a highlighted Pool sample one at a time,
  crossing the eight-sample pages; `NAV_B` moves a page of 8. A push (either
  encoder) toggles the sample in Multiple or assigns it in Single, as a tap
  does. Slots: Cancel · Single / Multiple · From card... (Spread keys / Keep
  ranges for a Keys batch) · · · Assign / Apply samples.
- **Pad Sound.** `NAV_A` chooses the pad (the PAD card in the eighth grid cell
  shows it, and a drag steps it); `NAV_B` changes the highlighted field, which a
  tap on a card moves. A push auditions. Softkeys: Audition (1), Inherit (2).
- **Card picker** (From card, also Samples → Card and Voice import). Both
  encoders walk the list: `NAV_A` one entry. In the Map picker `NAV_B` moves
  a page of listing rows and a push is **Use sample** / **Open folder**
  (slot 5), with Cancel in slot 0, Audition in slot 1 and an empty Shift row.
  In Samples → Card `NAV_B` pages a listing (stage G) and its Previous 20 /
  Next 20 keys are gone; Voice import keeps them.

### Sequencer keys (2026-12-13)

Stage D of the menu navigation redesign. The `< Tracks` / `Tracks >`,
`< Pads` / `Pads >`, `< Lock` / `Lock >`, `< Step` / `Step >`, `< Lane` /
`Lane >`, `Field >`, `Mode:` and `Quant:` keys and every Play / Stop / Arm key
on these pages are gone. PLAY_STOP is global and starts or stops the sequencer
from any page.

- **Steps grid.** `NAV_A` moves the step, crossing step windows as it goes.
  `NAV_B` moves the Track row, or the pad row on a kit Track, one at a time;
  it stops at the first and last. A push of either encoder toggles the step
  under the cursor (the grid is two-dimensional, so `NAV_B` takes the other
  axis rather than changing a value; values stay on the pots and cards). A tap
  on a row label or a cell still moves the cursor. Normal row: Steps n-m (0)
  · Mute · Solo · Locks · Patterns · Notes (5). Shift: Clear row... ·
  Clock INT / MIDI. Mute, Solo and Locks are common, so they are not on Shift.
- **Clear row prompt.** Cancel in slot 0, Confirm in slot 5, empty Shift row.
- **Locks.** `NAV_A` moves the step. `NAV_B` turns the lit card of LOCK SLOT,
  PARAMETER and VALUE (the SLOT card is lit first, so turning picks the slot);
  a push of either encoder moves the light to the next card. Tapping or
  dragging a card lights it, and the four slot cards and the E1-E4 pots behave
  as before while a step is held. Row: Grid (0) · Clear lock (1). The Shift row
  is empty.
- **Notes.** `NAV_A` walks the step and `NAV_B` changes the lit card: LANE,
  NOTE, VELOCITY, GATE TICKS, MODE or QUANTIZE. A push of either encoder moves
  the light, so the lane is reached by pushing to LANE and turning. Mode has
  four values and Quantize three, so both are encoder cards (a drag also
  steps them, and they stop at their ends) rather than cycling keys. The
  normal row is empty. Shift: Clear lane (1).

### Browser and file keys (2026-12-13)

Stage E of the menu navigation redesign. The `Page n/8`, `Page >`, `< Track` /
`Track >`, `Open name` and `Previous 20` / `Next 20` keys are gone from these
pages. `NAV_A` moves one item and `NAV_B` a larger unit; either push opens or
runs the selection.

- **Voices, Presets and Banks.** `NAV_A` walks the 128 slots and crosses the
  16-slot pages; `NAV_B` moves a whole page and lands on the same cell of
  the next, wrapping at the ends. Touch reaches a page through a strip of the
  numbers 1-8 under the cards (a tap lands on the same cell of that page); it
  is idle while a prompt, Assign or a name sheet is open. A push opens the
  focused sound or Preset for editing (Voices, Presets), offers the import on
  an empty slot, or toggles the selection (Banks, and marking in the Presets
  export mode). In a Voice picker a push is Choose, and in the picker with
  preview a push loads the focused Voice for playing (Preview) rather than
  committing it.
- **Assign** (Voices, Presets): `NAV_A` picks the Track, `NAV_B` a row of four,
  a push runs the commit key (Assign to / Replace on / Unassign Tn). The row is
  Cancel (0) and the commit (5) only.
- **Voices.** Normal: New Keys... · New Kit... · Duplicate · Rename... · Assign...
  (Import... on an empty slot). Shift: Copy/Move... · Remove... (the rare and
  destructive ones). The picker with preview is Cancel · Preview · Audition ·
  Octave + · Use.
- **Presets.** Normal: Voices (0) · Edit · New... · Duplicate · Save as Bank... ·
  Assign... (Import... on an empty slot). Shift: New from Voice... · Rename... ·
  Remove... · Import... (multi-select Bank grid). The export mode is Cancel ·
  Mark / Unmark · Mark all · Clear marks · Whole set... · Export marked...
- **Banks.** Normal: Open... (0) · New... · Select page / Clear page · Replace... ·
  Save as Bank... · Add selected (5). Shift: All Voices / Named Voices ·
  Replace all... · Clear all... · Clear selection · Save copy... The single-slot
  import is Open... (0) and Import to slot n (5) with no Shift row.
- **Bank Files.** `NAV_A` walks one Bank, `NAV_B` a page of 20, a push opens.
  Saved / Retry is slot 0 and Open slot 5; the typed-name Open name key is gone.
- **Projects and Pattern Files.** The name field is the one selectable item: a
  push of either encoder opens its keyboard, which now names only a Save as /
  Save copy. Projects: Save as... · Load · New · Save (5); Pattern Files:
  Load · New · Save copy (5). Their Shift rows, which repeated the normal row,
  are empty. Every prompt (Confirm Load / New, the unsaved-changes question) is
  Cancel in slot 0 and its commit in slot 5.
- **Load lists the saved files (2026-12-14).** Load pushes a list page (Load
  Project, Load Pattern) of the files in the Projects or Patterns folder, shown
  without their extension: `NAV_A` walks one file, `NAV_B` a page of 20, a push
  or Load (5) chooses it and Cancel (0) leaves; Shift is empty. It shows
  "Loading..." while the listing arrives and says so when the folder holds
  none. The choice returns to the page, which reads its status afresh and then
  asks the usual question (Projects: Save / Discard / Cancel when there are
  unsaved changes, else Confirm; Patterns: Confirm) before the existing Load
  runs. The page is `ui_saved_file_list_page.*`, driven by the `Projects` and
  `Patterns` `BrowseFilter` values (files only: a Project's same-named sounds
  folder is not listed); console `SELECT name` (searches the loaded window
  only: the browser keeps one window resident) and `SEEK index` (selects an
  entry and fetches its window), state keys `listready`, `listfailed`,
  `listcount`, `listwindow`, `listsel`.
- **Every prompt** on these pages (Remove, Replace, Replace all, Save copy,
  Clear all, name sheets) has an empty Shift row.

### Play, mixer, save and settings keys (2026-12-13)

Stage F of the menu navigation redesign. `NAV_A` selects and `NAV_B` changes
on every page below; a push of either encoder runs the selection.

- **Perform.** `NAV_A` walks CUTOFF, RES, ATTACK, DECAY, SUSTAIN, RELEASE,
  TRACK, OCTAVE and SEMI (OCTAVE and SEMI transpose the pad or key root and are
  fields now, so the `Oct -/+` and `Semi -/+` keys are gone); `NAV_B` changes
  the field. Both encoders used to step the value, so `< Param` / `Param >` and
  `Value -` / `Value +` are gone. Dragging an Octave or Semi tile is the touch
  route. Normal: Pads/Keys (0) · Arp On/Off (1) · All Off (4) · Latch On/Off
  (5). All Off (panic) is one press with no Shift; the Shift row is empty. The
  four pots still drive the first four fields.
- **Arp.** `NAV_A` walks the eight fields (ENABLE, MODE, DIVISION, OCTAVES,
  GATE, LATCH, VELOCITY, FIXED VEL); `NAV_B` changes one; a push flips ENABLE or
  LATCH. The only key is Arp On/Off (5); the Shift row is empty.
- **Mixer.** `NAV_A` chooses the strip (the eight shown, then Master), `NAV_B`
  changes its level, or its pan after a push. Normal: Tracks 1-8 / 9-16 (0) ·
  Tracks (1) · Clear solos (2) · Scenes (3) · Master (5). The Scenes view
  (above) has Mixer (0) · Recall (1) · Store (5), and Clear... on Shift. The
  Mixer's Shift row is otherwise empty.
- **Save Sample As.** Under the name field are four rows: Range (All / Trim /
  Loop), Level (Keep gain / Print gain / Normalize), Fades (Keep / Print) and
  Reverse. `NAV_A` chooses a row, `NAV_B` or a tap or a push changes it (the name
  row opens its keyboard), so the `Use ...`, gain, fades and reverse cycling keys
  are gone. Review copy (1) is live once the copy has saved, Cancel job (4)
  while one runs, and the commit (5) is Save copy, Render loop or (Save Sample
  Edits) Save edits. The Shift row is empty. The name sheet is Cancel (0) /
  Confirm (5).
- **Settings pages** (Display, MIDI, System, Calibrate). There is no Edit /
  Done. `NAV_A` walks the rows, `NAV_B` changes the focused row's value, and a
  push flips a two-value row or runs an action row (MIDI's Receive channel).
  Display: Save display (5). MIDI: Save curve (3), Save mode (4), Save clock (5),
  one commit per setting group, and `Use Host` / `Use Device` is the row itself.
  Calibrate: Start / Stop test (2), Cut=0 (3), Cut=1 (4), Save (5). System has
  no keys.
- **Pots.** `NAV_A` (or tapping a row) chooses the pot and a push runs the
  step; Cancel (0) and Start / Verify / Save (5). Disable is rare and is on Shift.
- **USB import.** `NAV_A` walks the entries, `NAV_B` turns the listing's pages
  (no Previous / Next keys; touch has no paging yet), a push opens or imports.
  Parent (1), Refresh (4), Cancel copy (5). Storage keeps USB import (1),
  Clean up... (4) and Format Card... (5), with prompts as Cancel (0) / Confirm (5).
- **Diagnostics.** Either encoder walks the seven pages and a push freezes; a
  numbered strip under the cards is the touch route. Freeze / Live is slot 0;
  the Panel page adds LED walk (4) and LED all/off (5).

### Sample, pattern and song keys (2026-12-13)

Stage G of the menu navigation redesign, the last page stage. Rows list slots
0 to 5; Shift rows not listed are empty.

- **Sample Record.** `NAV_A` moves the field (source, monitor, threshold,
  pre-roll), `NAV_B` changes it, a push moves to the next field. Normal: Arm /
  Stop (1) · Start (2) · Audition (3) · Save (4, becomes To Voice once saved) ·
  Discard / Done (5). The Shift row is empty.
- **Samples > Memory.** `NAV_A` moves one row, `NAV_B` a page of eight, a push
  runs Edit. Normal: Card (0) · Play on keys (1) · To Voice (2) · Edit (3) ·
  Audition / Stop (4). Shift: Unload (3) and Refresh (5). The Replace prompt is
  Cancel (0) / Replace Tn (5). The Card view keeps Memory (0), Load & Play or
  Open folder (1), Audition (2) and Load (3); `NAV_B` pages a listing and its
  Shift row is empty.
- **Sample picker** (Sample Edit's Select...). Cancel (0) / Select (5); the
  encoders walk and a push selects; Shift is empty.
- **Sample Edit.** `NAV_A` chooses the parameter, `NAV_B` changes it, a push
  runs Audition / Stop. Zoom is the last parameter (`NAV_B` zooms about the last
  marker you focused). Normal: Select... (0) · Audition / Stop (1) · Loop (2) ·
  Snap / Gain 0dB / Check Seam (3) · Save as... (4) · Save (5). Shift: Reset (5).
- **Review.** A: Source (1) · B: Result / Load result (2) · Stop (3) · To Voice
  (5); Shift is empty.
- **Patterns.** `NAV_A` moves a slot, `NAV_B` eight, a push opens Steps. Normal:
  Files (0) · Create (1) · Copy active (2) · Rename (3) · Songs (4) · Launch (5).
  Shift is empty.
- **Songs.** `NAV_A` walks sections; `NAV_B` changes the focused field, or pages
  sections by six when Section is focused; `NAV_A` push is EDIT and `NAV_B`
  push the next field. Normal: Patterns (0) · Insert after (1) · Remove (2) ·
  Play here / Stop (3) · Loop (4, Revert while an edit is pending) · Apply /
  Create (5). Shift: Rename (1) · Move up (2) · Move down (3) · Project (4).
- **Tracks.** `NAV_A` picks MIDI IN or Program Change, `NAV_B` changes it, a
  push moves to the next control. Polyphony (1) · Program On / Off (2) ·
  Assign... (5). The Track picker is Cancel (0) / Use Tn (5).
- **Polyphony.** `NAV_A` picks the field, `NAV_B` changes it, a push moves on.
  Revert (4) · Apply (5).
- **Preset Edit.** `NAV_A` picks the field, `NAV_B` changes its value, a push
  moves to the next Voice ref. Normal: Add Voice... (1) · Change Voice... (2) ·
  Edit Voice (5). Shift: Remove ref (1).
- **Every prompt and name sheet** here has Cancel in slot 0, the commit in slot
  5 and an empty Shift row.

### Back and softkeys

No page has a Back softkey: Back is the BACK key plus the header icon. Softkey
slot 0 is used only where a page function needed it: Perform (Pads/Keys),
Mixer (Tracks 1-8 / 9-16), Steps (window `Steps 1-16`... cycles), Presets
(Voices) and Banks (Open...) as the view or context, Voice -> Map (Pads/Keys
map type), Samples (Memory/Card). The Song page's slot 0 is Revert while the
draft is dirty. A prompt that takes over the row (a name sheet, a picker, a
Replace or Clear confirmation, a running calibration) puts **Cancel in slot 0**
for its duration, displacing the page's slot-0 key; the Samples tab's toggle
yields to a view's Cancel the same way. Label conventions (step pairs, trailing
dots, job cancels) are in the
[design brief](ui-design-constraints.md#the-paste-ready-brief). Pages that
block leaving while a command is in flight (polyphony, pad sound, pad map
assignments, the Preset editor, pot calibration, display save) do so through
`canLeave()`.

### Header

Right to left: SHIFT chip, Back icon, Home icon, CPU readout, eight meters,
status pill, tab strip, cursor chips, context line, title with accent rail. The
title is the mode name, or Home on the main menu.

- **Tab strip** (`HeaderTabs`, owned by `UINavigator`, filled by the open mode's
  host): the current mode's tabs as chips, right-anchored left of the status
  pill. It clamps its width, keeping a minimum of room for the Track and Voice
  chips, then scrolls by touch and keeps the current tab in view (up to nine
  chips, Voice's row; a dense form from six tabs). Tapping a chip selects it.
  The navigator clears it on every page change, and a pushed sub-page shows none.
- **Back and Home icons:** two small buttons immediately left of the SHIFT chip,
  Back (left arrow) nearest it and Home (house) outboard of it. Both are 52 px
  wide and 40 px high with an 8 px gap (`UI_HEADER_ICON_GAP`, `UI_BACK_CHIP_*`,
  `UI_HOME_CHIP_*` in `ui_theme.h`). Touch on Back is `back()`: pop a sub-page,
  else go Home. Touch on Home is `goHome()` from anywhere. Each is dimmed, not
  hidden, only where it would do nothing: Back and Home on the main menu itself.
  The meters and CPU readout positions derive from `UI_HOME_CHIP_X`.
- **Cursor chips:** Track, Preset and Voice ([Global cursor](#global-cursor-and-header-chips-voicepreset-stage-7a)).
  The tab strip is placed before the chips and yields to the minimum width above.
  Touch on the Track chip opens the [Track picker](#track-picker); the Preset and
  Voice chips are read-only.

### Track picker

`UINavigator::openTrackPicker()` pushes Track setup's sixteen cards in pick mode
(`createTrackPickerPage()`, page name "Choose Track") over the active page. Each
card names what the Track holds. One tap on a card, Select on the encoder focus or
the primary **Use Tn** key makes that Track current (the cursor follows, exactly as
TRACK_PREV / TRACK_NEXT) and returns to the page underneath, which gets
`onTrackChanged()` as it would from the panel keys. Cancel and BACK leave the Track
unchanged. The picker loads, binds and replaces nothing: the action on the page
underneath still confirms an occupied Track
([track-and-patch-model.md §1.3](features/track-and-patch-model.md#13-nothing-claims-a-track-without-asking-rule-2026-09-03)).
Routes: the header's Track chip from every page, and the destination cards on
[Sample -> Samples](#samples-tab). A page that cannot be left (`canLeave()`)
refuses it, and a second tap while it shows does nothing. The console STATE carries
`trackxy=` (the chip's centre, while the header shows it), `pick=1` and `pickfocus=`
on the picker, and the picker's `PAGE SELECT n` picks Track n.

### Global keys

**PLAY_STOP** and **REC** (`ui/transport_control.h`, dispatched in
`InputDispatcher`, never forwarded to a page) work on every page. PLAY_STOP
starts and stops the sequencer. REC arms or disarms live sequencer recording on
the current Track by sending the Notes page's two messages (a record target,
then the input mode: live record, or play when a record mode is already on),
using the newest sequencer session settings and the same short wait as PLAY. It
does nothing with the link down or while a Song is playing (read-only). The REC
LED shows the armed record mode on every page; Sampling's Record is its own
control on the Sample pages. The console STATE reply carries `recarmed`,
`ledrec`, `mode=`, `edit=` and, at a mode root, `tab=`/`tabN`/`tabNxy`. Console
`MODE <name> [tab]` opens a mode and tab, `HOME` opens the main menu (STATE then
reports `mode=Home` and no `tab=`; `PAGE open <mode>` does what touching a card
does), STATE carries `homexy=` and `backxy=` for the header icons, and the
KEY names follow the enum (SAMPLE VOICE PRESET SEQUENCE SYSTEM PLAY TAB_PREV
TAB_NEXT EDIT).

### Samples tab

Sample -> Samples merges the Sample Manager (the resident Pool) and the card
browser behind a Memory/Card toggle (SOFT1). The tab remembers its view across
tab switches and mode changes. The key names the destination (Memory while
viewing Card, Card while viewing Memory) on both normal and Shift rows; the
header context names the current source before the child page's context.

- **Memory:** resident samples, with unsaved recordings/rendered edits badged
  "unsaved". The primary **Play on keys** uses the selected sample to create a
  full-keyboard Voice and Preset on the current Track, rooted at C4. A **PLAY ON
  KEYS** card in the detail pane names that Track and what it holds (`Track 3 -
  Init Saw`); tapping it opens the [Track picker](#track-picker). An occupied
  Track offers **Replace Tn** / **Cancel** first; the previous sound remains in
  the Pool. Confirmed Track readback opens Play -> Perform in Keys view.
  **To Voice** opens the cursor Voice's map with the sample ready to assign;
  choose the destination and **Assign sample**. It follows that Voice's actual
  Pads/Keys mode and keeps existing ranges and sound settings. **Edit** and
  **Audition/Stop** remain visible. **Unload** moves to Shift beside Previous,
  Next and Refresh. Track/session changes cancel pending play intent; a timeout
  unlocks navigation and reports an unconfirmed result without replaying it.
- **Card:** the folder browser; files already resident carry a `[loaded]` label.
  The primary softkey (and encoder Select) opens the selected folder or chooses
  **Load & Play** for a WAV. An empty current Track loads directly; an occupied
  Track offers **Replace Tn** / **Cancel**, retaining the previous sound in the
  Pool. After the correlated resident load succeeds, the existing SampleSelect
  operation creates a keyboard Voice and Preset with a full-range zone rooted
  at C4 and binds the Track. Confirmed Track readback opens Play -> Perform in
  Keys view. No manual mapping is needed. Other softkeys: Audition and **Load**
  (memory-only import); either encoder walks the list one entry at a time, and
  `NAV_B` pages long folders. The **LOAD & PLAY** destination card names the
  current Track and what it holds (`Track 3 - Init Saw`), so a Replace prompt is
  never a surprise; tapping it opens the [Track picker](#track-picker).
  A Track/session change cancels the pending intent; an unconfirmed bind is not
  retried automatically. Navigation waits while the load/bind is in flight.
- Voice-file (.wxv, SFZ) import and the Track-targeting Voice browser are not
  part of this tab.

### Scenes

Scenes are Mixer snapshots in Play -> Mixer's Scenes view (the Scenes key): a
panel of the eight slots, chosen by either encoder or a tap, with Mixer (0),
Recall (1) and Store (5); Clear... is the one Shift key. Store over an occupied
slot and Clear ask for a second press as a prompt: Cancel (0) and Confirm store /
Confirm clear (5). A push recalls the chosen slot. The hint line names the slot
and result. A Store keeps the slot's name or
uses "Scene N". The wire (MSG_SCENE_OP / MSG_SCENE_STATUS) and the Project
format are unchanged.

### System tabs

Settings tabs are two-column row cards whose control follows the row's kind and
range (toggle, segmented, stepper, text or chip; unimplemented rows are dimmed
with a COMING SOON chip), with optional section headers and a hint line.
Unimplemented rows use theme colours preblended against the page's opaque
background, so their static dimming needs no intermediate opacity layer. They
remain non-editable; this does not change input handling.

Display offers brightness preview and Off/1/5/10/30-minute blanking with
explicit Save display (`pages/ui_display_settings_page.cpp`). Leaving unsaved
restores confirmed brightness; the saved timeout controls the backlight without
stopping audio. The blanking service snapshots published activity before
reading its clock; a newer activity timestamp cannot be mistaken for
counter-wrap inactivity.

MIDI offers a saved USB Device/Host choice, applied after restart. The page
keeps its draft separate from saved/active values and polls connection and
asynchronous NVS-save status. Save work runs in the application main loop;
unchanged status rows do not repaint. See [USB port roles](features/panel-controls.md#usb-midi-port-roles-2026-09-23).
MIDI input offers Linear/Soft/Hard/Fixed 100 velocity curves with Save curve;
only future DIN/USB presses use the confirmed device preference. MIDI clock
output also offers Off/DIN/USB/Both with explicit Save clock; a successful save
applies immediately and stops removed outputs.

Storage also opens Daisy USB import: explicit Refresh, eight folder/WAV cards,
local SD copy progress and Cancel. Browsing/preparation requires idle audio;
copying permits resident playback, and finalization/cleanup waits for idle.
Leaving does not cancel; timeouts never replay; controller failures require
restart. See [USB import](features/usb-sample-import.md). Storage offers Format
Card, followed by a separate **ALL CARD DATA WILL BE LOST** confirmation with
Cancel and Erase all data. The backend owns the expiring confirmation and format
result; read-only polling recovers lost replies without replaying erasure. See
[card maintenance](features/inter-mcu-protocol.md#card-maintenance).

### Tab groups and the Voice Browser

`UITabHostPage` serves the modes. `tabGroupCreate()` / `tabGroupAddTab()` remain
for a page whose stages share state across tab changes and draw as the page's
own body (Diagnostics builds its bodies lazily to bound entry work); they have no
header bar mode. Change a group's tab from code with `tabGroupSetActive()`, which
raises `LV_EVENT_VALUE_CHANGED` only when the tab actually changes;
`lv_tabview_set_active()` raises nothing in LVGL 9.5. A page without a tab group
may populate the strip directly (`headerTabs().set()`) when its "tabs" are views
of one thing.

The Voice Browser loads WXV/SFZ Voices into a Pool slot (Voice -> Voices ->
Import). Presets and Banks are the [Presets](#presets-voicepreset-stage-6b-2026-10-09)
and [Banks](#banks-ui-v3-2026-10-07) tabs; the Presets tab returns from Banks
(Banks has no Presets softkey). The Bank Manager page and its slot tools were retired with
Bank 3.0 (Stage 6c); Open, New and Save copy live on the Banks grid
([Bank persistence](features/bank-persistence.md#retired-features)). Further
Bank, Scene and Song work is tracked in the
[roadmap](roadmap.md#composition-and-performance-workflows).

## Page contract and lifetime

`UIPage` lives in `components/ui/include/ui/ui_page.h`.
`UINavigator` keeps `shared_ptr<UIPage>` entries on its stack:

- `name()` and `onEnter(parent)` are required.
- `onExit()`, `onInput()`, `onTrackChanged()`, softkey definitions,
  context and debug-console methods are optional overrides.
- `push()` exits the current page before entering the new one.
  `pop()` exits the top and re-enters its predecessor.
- Persistent model state may remain in the page object; LVGL widgets are
  recreated on entry. Never use widget pointers retained from a prior entry.
- Tear down timers and listeners before destroying their target state.
  Clear listener registrations through their owning API so an in-flight
  callback cannot outlive the page.
- `contextLine()` identifies the Track, Voice or sample being edited.
  The navigator copies its text; call `refreshContext()` when it changes.
- `headerStatus()` supplies the header's one status pill (text and tone).
  Read with the context line; the navigator caches text and tone and
  re-places the context, pill and tab strip only when one of them changed.

Sample Edit creates its four visible parameter cards on entry and creates later
cards when their parameter window first appears. Play creates the piano keys on
first Keys entry. Naming (Record's take name, Pattern slots, Project files,
Banks, sample copies, kit names) opens the shared name sheet
(`ui_name_sheet.h`) on a field tap or Rename key: a modal bottom sheet over
dimmed content whose softkey row is Cancel / Confirm while it is open; Confirm
stores the text and the page's own action key (Save copy, Create, Rename) still
commits it. Each page initializes these controls from current state, reuses
them until exit, and clears their pointers on exit. Tab changes still release
Play notes. First-use timing remains a hardware check alongside page-entry
timing.

Sequencer Locks mode reuses its grid and cards. It invalidates the seven card
bounds before relabeling, keeping LVGL's dirty-area list bounded without forcing
a full-screen refresh. See [rendering evidence](ui-latency-notes.md#menu-entry-and-locks-invalidation-follow-up--2026-09-21).

The selected Track (`ui/current_track.h`) and selected sample
(`ui/current_sample.h`) are explicit shared UI state. Pages must not infer
them from the previous page. Replacing an occupied Track follows the
confirmation policy in the Track/Voice model.

Sample Edit → Select... opens a resident-sample picker using the Sample
Manager’s bounded Pool pages. Touch a card or use Previous/Next/the encoder,
then Select; Cancel leaves the current sample unchanged. Selection changes only
the shared editor sample, never a Track binding. The editor publishes pending
marker edits and stops its audition before leaving, then recreates the waveform
for the selected sample on return. Physical checks are HV-017.
Shift → Save/Save As opens the correlated standalone save page. Save As uses
an on-screen basename keyboard and copies the complete WAV plus edits to the
source folder; Save only publishes the sidecar. Polling continues independently
of copy length, stale status disables writes, and reconnects never replay a
mutation. See [the save model](features/offline-sample-editing.md#standalone-edits-as-built)
and HV-025 for recovery and remaining hardware checks.

EII preparation lives only in Process (below); Save As has no EII option. See
[EII preparation](features/offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28)
and HV-043.

Key Map / Pad Map → Shift → Process now opens the selected zone's resident
processing page. Its operations are one scrolling list grouped Edit, Ensoniq
Mirage, E-mu Emulator II, E-mu Emax and Korg DSS-1 (2026-12-13). The encoder
or a tap picks a row, the list stops at both ends, and the encoder click or
Process runs it. Softkeys are Hear original/processed (slot 0), Process or
Cancel process (3, primary), Undo (4) and Save sample... (5); slots 1–2 stay
free. While a job runs, a spinner, a bar and the Daisy's percentage show its
progress. Completed edits become playable immediately, Undo restores the
preceding sample, and Save sample persists the current PCM separately. Shift →
Waveform opens the current result. GET polling is correlated, stale state disables
mutations, reconnects do not replay processing and unchanged replies do not redraw
labels. Processing and Undo survive page navigation. See the
[resident workflow](features/offline-sample-editing.md#resident-process-workflow-as-built-2026-09-29)
and HV-043f. Interpolated/Held and EII rate conversion remain the next stages.

Sample Edit has eight paged controls, including a 0–20 ms Crossfade card.
If the link rejects an edit enqueue, the page retains the latest desired values
and retries admission from its UI timer. Stale metadata cannot overwrite those
unsent values. Navigation and seam/audition requests require admission before
proceeding; an
admitted edit is never automatically resent. Backend/session loss retires the
unsent edit before a reused sample ID can receive it.
Shift's third key is Snap for a focused marker, Gain 0dB for gain, and Check
Seam for fade/crossfade controls. Snap/check replies are correlated value
snapshots, never LVGL callbacks from the receive task. Pending snap operations
hold further edits and time out without replay. The seam view is explicitly
raw L/R; the numeric readback accounts for playback crossfade. See
[the edit policy](features/offline-sample-editing.md#stereo-markers-seam-checks-and-playback-crossfade).

The header status strip owns its LVGL timer and reads meter snapshots from
`inter_mcu_get_meter_data()`. There is no second `UITask` meter timer.
Backend uptime comes from the heartbeat; storage diagnostics have one
authoritative source on the Storage tab.

Sample metadata and selection belong to a backend boot and a local heartbeat
lease epoch. `inter_mcu_sample_session()` snapshots them under a short SMP lock;
64-bit identity is never published through a potentially non-lock-free atomic.
A boot change or heartbeat expiry makes cached metadata unavailable and retires
the global selected sample. Sample Edit drops pending drags/seam requests and
requires explicit reselection. Browser discards pending load intent while
keeping its directory. `EnvelopePanel` resets the shared cache from the UI domain
before a different boot/epoch uses it; RX stages only matching tagged chunks.
The [protocol contract](features/inter-mcu-protocol.md#sample-boot-identity-protocol-11)
defines the backend rejection of stale edit commands.

## Input and softkeys

The GT911 adapter reads one complete snapshot per LVGL refresh period and
routes up to five contacts to separate pointer devices by tracking ID, not
array index. Releases are delivered before a slot is reused. Each pointer
uses LVGL's existing display rotation, and any finger can wake the screen.
This supports simultaneous interactions with separate controls; pinch/rotate
gestures are not enabled. I2C errors release all contacts. The integration
wraps the public `lvgl_port_add_touch` / `lvgl_port_remove_touch` entry points,
leaving the BSP's controller initialization and managed sources intact.
The adapter owns its sampling timer and pointers; removal stops the timer
before deleting them. Physical two-finger behavior still needs the bench
checks in [roadmap.md](roadmap.md#outstanding-hardware-verification).

`InputDispatcher` has a bounded queue for keypad and debug input. The UI task
processes at most one queue capacity per pass, locking LVGL per event. It then
captures PCNT and the four pot deltas and dispatches them synchronously under
one LVGL lock. Older queued navigation takes effect first; mailbox consumption
cannot lose movement to queue pressure or leave whole steps for later replay.
Nav B retains fractional detent counts. Each source emits at most one event per
pass; magnitudes above `INT16_MAX` saturate and increment the existing input-drop
counter instead of wrapping direction. Physical delivery timing remains HV-045.

Panel feedback is derived under the UI lock by `ServicePanelLeds()`: cached
softkey metadata (`active` is explicit), navigator state, confirmed transport,
and the optional `UIPage::panelLeds()` value. Tab hosts forward the page hook.
Play reports held pads; Sequencer reports the selected Track's confirmed steps
and matching Pattern playhead. Other pages default to no pad state. A fixed
brightness frame crosses a short locked mailbox to `panel_task`; no UI/page
code selects a chip, performs SPI, or shares the DMA buffer. See
[panel controls](features/panel-controls.md#led-output-implementation-stage-3-2026-09-17).

The global `PanelKey` mapping handles Back, Shift, six softkeys, mode keys,
TAB keys, EDIT and Track changes before forwarding page input. Hardware driver status and
future LED/pot work live in [panel-controls.md](features/panel-controls.md).

System → Display previews brightness through `DisplayManager`. **Save
brightness** queues one NVS commit on the application loop; leaving the page
with an unsaved preview restores the last confirmed value. Boot reads that
value before display initialization, defaults to 100% for absent/invalid NVS,
and reports a save/read error on the page. Brightness callbacks publish one
atomic requested awake level; they never write the BSP. After the initial
startup write, the UI task alone services brightness, blank and wake outside
the LVGL lock. `BacklightState` commits the policy and confirmed level only
after a successful write, retries failure on the next service pass and never
overwrites a newer request. The page reports a backlight error while retrying.
The UI timer reads a synchronized
status snapshot; it never performs flash writes or LVGL updates from the
application loop. USB mode and pot calibration have separate device NVS keys;
Project settings remain with Project Save/Load.

Sample and Voice browsers publish a directory change only when the
correlated first page arrives. Re-entering the Voice browser restores its
confirmed index, including a selection beyond the first 20-entry window;
leaving during a pending or failed listing keeps the prior confirmed state.

`SoftkeyBar` always has six positions. Touch and mapped panel SOFT keys
invoke the displayed action. Encoder events are handled by the active page;
there is no implemented encoder-focus traversal of the softkey bar.
Labels name the action or destination of a press, including toggles and
multi-option cycles. A page/step-window cycle names the next window, wrapping
at the end. Current values belong in page content or the header; `active`
continues to describe current LED state independently of the action label.
Save Sample As shows its selected range, gain, fade and direction options in
the header, while its softkeys name the next option.
A key's `SoftkeyRole` picks its card: neutral, primary (the accent fill, at
most one per row) or destructive (error-coloured text). Empty slots are
ghost outlines and disabled keys dimmed cards. Each look is a shared style
pair from `ui_styles.h`; the bar caches the look drawn per slot and swaps
styles only when it changes.

Shift toggles on touch-down so a second finger can press a shifted action
while the first remains on Shift. A tap still latches it: the header chip and rule indicate it, a shifted action
consumes it, and navigation clears it. Pages may supply
`getShiftedSoftkeys()`; use the navigator's shifted-key query rather than
implementing a second modifier policy.

Softkey callbacks wait in an eight-entry queue owned by the bar. Navigation
and tab changes cancel queued callbacks before exiting their page; an action
already running is removed from the queue before it can navigate. Queue-full
or LVGL scheduling failure rejects the press without running it inline.

When action labels or enabled states change, update the page model and call
`UINavigator::refreshSoftkeys()`. The bar replaces actions and metadata on
every refresh, but changes LVGL labels/styles only when their appearance
changes. The Shift chip/rule use the same visual-state caching policy.
Cache lifetime ends when widgets are recreated; identical labels do not
mean identical callbacks.

Sequencer cells toggle once on touch-down. Their UI model retains the last
confirmed row while readback is pending; that retained picture does not
make the row editable. A matching validated Daisy reply authorizes further
toggles. Window/link invalidation discards the picture. Page servicing runs
every 16 ms while background row requests retain their existing cadence.
See [UI latency measurements](ui-latency-notes.md) for hardware evidence.

Shared value-tile and dial setters compare their current LVGL properties
before invalidating widgets. Widget properties remain the visual source of
truth because page-owned handles can be copied. Play keys separately cache
applied base colours: the temporary pressed-state colour is not the latched
base colour. Voice curves keep page-owned point arrays and only reset
LVGL's points when geometry changes or a new line widget needs its array.

Pads and Keys must release notes on release, `PRESS_LOST`, exit and changes
that invalidate their held-note map. Latch and panic share that lifecycle. Each accepted press retains its note and
originating Track; changing selection never redirects its release.
The inter-MCU client reserves one of 128 fixed note-address slots before
admitting a press. Matching releases survive page exit and link queue pressure;
the transport service retries up to eight per pass, stopping at backpressure. Repeated
press counts are retained, and a pending release blocks a same-address retrigger.
This covers Play and DIN/USB forwarding; it guarantees retry of rejected enqueue
attempts, not acknowledgment of arbitrary wire loss. Rejected note-ons are never
replayed. Samples (Card view) audition streams a file. **Load** admits a resident
Sample to the Pool and selects it for Sample Edit, without changing any Track.
Pending
load tags/geometry remain separate from the confirmed resident selection;
only successful completion adopts the Daisy-assigned ID. Resident replies echo
nonzero request IDs that survive page recreation. The UI matches request and
backend boot before applying progress, failure or editor identity. Legacy load
statuses cannot affect UI imports; rejected sends/failure/navigation discard
pending selection. Load remains disabled while awaiting its result. Pool Instrument ownership/editor selection are the separate
[architecture migration](architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08).

Play uses MIDI note 60 = C4 consistently in key names and the octave tile.
Its header shows the active surface's range: sixteen chromatic Pads or the
25-note Keys surface. This is presentation only; note numbers are unchanged.

Play reads the selected Voice's filter and Env 1 through the existing
correlated edit/modulator snapshots. Entry, Track changes and link transitions
invalidate edit readiness. A successful CC enqueue waits for fresh readback
before another edit in that family. Read-only polls are paced, stale/failed
replies cannot authorize edits, and values outside the existing Play CC range
remain unavailable (edit those through Voice). Panel tiles and softkeys
show unavailable values as `--`, rather than fabricated defaults.

## Cross-task updates

A background callback copies a complete value into a synchronized mailbox or
bounded queue. A UI service point consumes it, releases the mailbox lock,
then changes widgets in the LVGL context.

File Browser receives bounded complete packet copies and storage values; its
UI service drains these queues before changing directory entries or selection.
Directory overflow invalidates the listing and requires refresh.
Sample/Voice Browser instead keeps four synchronized latest-value mailboxes:
audition, sample load, Voice inspection and Voice load. Each correlated
mailbox admits only its current request, replaces progress and retains the first
terminal result even after consumption. Audition updates cannot displace a load
completion. The UI consumes at most one value per mailbox per pass before
changing persistent state or widgets. Request IDs survive page recreation;
listener teardown waits for RX callbacks before canceling mailbox admission.
Mailbox/queue locks never enclose callbacks, LVGL or link sends.

A directory page has a 1.5-second deadline and at most three send attempts,
including rejected queue admissions. Every attempt gets a fresh reply ID;
responses from an earlier attempt cannot append entries. Exhaustion clears the
partial listing and selection, stops the spinner and offers Retry by touch or
softkey. Navigation and card removal cancel outstanding retries. Current storage
and wire limits still cap directories at 256 entries; larger paging remains in
the roadmap.

Busy-overlay timeouts and load failures become terminal, non-spinning messages
with an explicit Dismiss button. Late progress or queued completion cannot erase
that explanation; a new operation resets it. A timeout does not cancel an admitted
backend operation, so its result must be checked before retrying a mutation.

A `volatile` struct plus a pending flag is not synchronization. Even a
release/acquire flag does not protect a slot if the producer can overwrite
its fields while the consumer is copying them. Use explicit slot ownership,
a queue, or a short mutex-protected snapshot. Scalars that do not form a
joint invariant can use atomics.

Lock order is **LVGL → UART**. UART receive callbacks must not acquire the
LVGL lock. Snapshot locks must not be held while sending a packet or invoking
arbitrary callbacks, to avoid a reverse lock dependency.

`lv_async_call()` itself uses LVGL's mutable timer/allocation state; it is
not a thread-safe escape hatch for a UART callback. Queue data to an existing
UI service point instead. See the upstream
[LVGL threading contract](https://lvgl.io/docs/open/9.5/integration/overview)
and use WaveX's port lock, not a separate unrelated mutex.

The port lock is recursive in the vendored integration. Existing navigator
entry points may acquire it while a caller already holds it; keep those
pairs balanced. Avoid adding redundant nesting inside page callbacks.
Never call LVGL from an ISR or hold a UI lock across long file/link waits.

## Adding a page

1. Implement a `UIPage` in `components/ui/pages/`; place public
   declarations in `include/ui/`.
2. Create widgets in `onEnter()`; release listeners, timers and owned
   resources in `onExit()`.
3. Register a factory in `ui_navigation_integration.cpp`, then add it as a tab of
   its mode (`ui/ui_mode.h` row and `ui_modes.cpp`), or push it from a tab.
   The navigator owns the resulting page; do not add a global page pointer.
4. Bind labels, dimensions and fonts through `styles/ui_theme.h`.
   The constraints guide owns their concrete values. Compose the shared
   controls (`ui_controls.h`: card, caps label, badge, segmented, toggle,
   stepper, cycle, hint), value tiles and the name sheet (`ui_name_sheet.h`)
   before drawing anything page-specific; their setters compare before
   writing, and a control reports a press rather than changing itself, so
   the page draws the confirmed readback.
5. Route remote data through a complete synchronized handoff and refresh
   softkeys/context from the same UI model used to render the page.

Use current pages as examples: `ui_play_page.cpp` for notes and live
parameters, `ui_sample_browser.cpp` for request-driven browsing,
`ui_diagnostics_page.cpp` for subscription lifetime.
The Sample tabs share `EnvelopePanel`, which owns waveform requests,
caching and retry policy; do not start a second preview pipeline. Window
changes draw cached data on the next UI service, while only missing-data
requests wait for the 150 ms settle. Complete finer-tier runs also satisfy
coarser views without a transfer. The router expands the 8-bit wire extrema
onto the renderer's signed 16-bit scale. The renderer emits clipped, merged fills; a full waveform bitmap is not
retained.
Transfer scheduling is documented in
[inter-mcu-protocol.md](features/inter-mcu-protocol.md#waveform-transfer-scheduling-as-built).

Diagnostics keeps its existing live sample and sparkline cadence, while card
text, warning colours and table cells update only when their displayed values
change. Its cards are a 4x2 grid per tab (caps label, tab tag, hero mono value,
context line, sparkline, gauge); a threshold crossing flips one warning state on
the card and the header carries a LINK OK / LINK DOWN pill. The shared header similarly avoids resetting identical title/context
text; geometry is recomputed when either string changes. Context stays on one
line and ends with an ellipsis before the meters and CPU readout. Its bounded
source-text cache is separate from the LVGL label because ellipsis rendering
can modify the label text; unchanged backend updates must not trigger a redraw.

## Verification and remaining work

Use the real-LVGL leaf-widget tests described in
[testing_guide.md](testing_guide.md#lvgl-widget-tests). Page navigation,
listener teardown under traffic, real touch coordinates and panel memory
headroom still need the relevant host boundary tests or HIL/bench checks.

Open UI ownership work stays in [roadmap.md](roadmap.md); panel acceptance
and rendering/audio measurements stay in
[roadmap.md](roadmap.md#outstanding-hardware-verification) and
[performance_monitoring.md](performance_monitoring.md).
Do not copy those task lists into this reference.

## Related

- [UI design constraints](ui-design-constraints.md)
- [ESP32-P4 coding guide](esp32p4_coding_guide.md)
- [System architecture](architecture.md)
- [Track/Voice model](features/track-and-patch-model.md)


## Touch sequencing and kits

Sequence → Steps is a mode tab with a paged four-Track/sixteen-step grid:
a row of seven parameter cards (the four encoder-bound ones badged E1-E4)
above row-label cards and flat step cells whose fill, lock dot and
playhead/held/cursor borders each repaint only the cells that change. The
step window (1-16, 17-32, ...) cycles on softkey 0 (`Steps 17-32`...); Notes and the
clock-source toggle are softkeys (the clock toggle on Shift,
see [Sequencer keys](#sequencer-keys-2026-12-13)); the PLAYING pill is the header status.
Voice → Map (Pad Map) opens the selected Track's kit editor as a 4x4
pad grid beside an inspector card (sample, choke stepper) with the shared name
sheet for naming and new-copy saves; Key Map shows eight zone rows beside a
zone map drawn from the draft key and velocity ranges. Both pages consume
synchronized backend snapshots on UI timers. Their touch workflows do not
require physical panel wiring.

## Mixer page

Mixer is Play → Mixer. It shows
eight Track strips plus master; the two halves (Tracks 1-8 / 9-16) toggle on
softkey 1. Scene snapshots are in its Scenes view (see [Scenes](#scenes)). Each strip is a card with a colour rail (accent on the selected
Track), the bound Voice name, a pan marker, the fader beside its peak
meter, the level readout and lit Mute / Solo buttons; "Clear solos" is a
softkey while a solo is active and Master is the primary key.
Track selection shares Project/Voice/Sequencer's current Track; selecting
master leaves that Track intact. Faders commit on release and a tap on a pan bar
sets the pan under the finger; `NAV_A` chooses the strip (the Tracks shown, then
Master), `NAV_B` adjusts level by 0.5 dB or pan by 1%, and an encoder push
switches level/pan focus (there are no Level/Pan -/+ keys). Mute and Solo have separate buttons. Master affects the final
stereo output; its stereo meters remain in the header.

Visible strips use one outstanding correlated request at a time, at most one
new read per 50 ms. Edits prioritize readback and block another change to that
strip until its reply; timed-out, stale and disconnected state cannot authorize
edits. Widget setters run on the UI timer and skip unchanged values. Page exit
deletes that timer and every widget. Solo has one UI-domain selection shared
with Sequencer, survives navigation, and never replaces stored manual mutes.
Per-Track peak bars consume whole cached snapshots at the UI timer cadence.
The page renews a meter lease every second and unsubscribes on exit; stale
data clears, and unchanged levels do not redraw. Rendering/touch and callback timing need
[HV-006](hardware-validation.md#hv-006--mixer-controls-and-master).

<a id="performance-page"></a>

## Track setup page

Track setup (formerly Project; Sequence → Tracks) shows all
sixteen Tracks as cards (number, bound Preset, channel and a peak meter from the
same meter lease the Mixer renews) and reads the selected Track's binding and MIDI
input from the Daisy; bindings for the other cards refresh round-robin, one request
per tick. The selected Track's row of cards is a MIDI stepper, a Program Change
toggle and the Track's Preset name, each with its encoder badge. A selection change
invalidates old readback; request ids reject late replies, and controls remain
unavailable until current data arrives. Omni and Off are explicit choices alongside
MIDI channels 1-16. Internal pads and sequencer steps continue to address their
Track directly. The focused two-board HIL verifies routing, external setting
refresh and preservation of another Track's held note. Physical panel operation
remains a separate roadmap gate.

Tap or drag a control to focus it; encoder click cycles MIDI and Program Change,
with encoder rotation adjusting the focus. Softkeys: **Assign** opens
[Presets](#presets-voicepreset-stage-6b-2026-10-09) for the selected Track (a Track
plays a Preset, not a Voice), where the picker names what the Track plays now and
asks before replacing it; **Polyphony** opens the Track allocation override;
**Program** toggles Program Change. Level, pan and mute left this page for the
[Mixer](#mixer-page); Banks, Presets browsing and Project files are tabs of the
Preset and System modes, and Edit sound is the Voice mode.

### Voice Browser (as built, 2026-09-11; moved 2026-10-09)

Voice browsing and import are Voice → Voices': the Voice editor has no Browse button
and no Browse softkey. The
Voices page opens the browser from **Import...** on an empty slot,
then **From file...**, targeting that slot. The browser reuses the existing
lifecycle with independent directory and selection state, initially `/wavex/voices`.
Later visits restore the last confirmed folder and selection.
The Daisy filters WXV/SFZ before pagination; Sample → Samples (Card view)
lists WAV files. Saved opens /wavex/voices, Root opens /. Selecting a
Voice inspects its referenced samples; Load asks for confirmation before it fills
the slot. (The Track-targeting browser variant has no caller since the Voice
editor lost its Browse button; Tracks get Voices through a Preset.)

The Daisy retains terminal load/probe results until the transport queue accepts
them; new cursor probes cannot displace a completed load. The browser admits
one Voice load at a time. After 120 seconds without a matching result it
reports **Load result unconfirmed; check the destination Track** and releases
its pending request. This does not cancel the backend job, infer success from a
Track name, or replay a load. A reply already admitted to UART can still be
lost on the link; acknowledged readback remains separate recovery work.

Voice audition remains unavailable in this file browser: selection inspects,
and Load imports to the selected Pool slot. Card-file preview needs cancellable
staging; the resident Preset picker now has playable preview (below).

Voice → Tags stages the eight category bits with explicit Apply/Revert;
Voice Save persists them. Browser Shift selects All or one category using
All tags / Tag < / Tag >. Folders stay visible, and SFZ imports appear under All.
See [tag ownership and filtering bounds](features/track-and-patch-model.md#34-tags).

### Sample maps (as built, 2026-10-06)

Voice → **Map** opens the cursor Voice's current
Pad Map or Key Map. Slot 0 is **Use Keys** or **Use Pads** for the other map
type (confirmed for a populated map), and the normal softkey row exposes **Choose
sample**, **From card**, **Sound** (Pads) or **Audition** (Keys), **Process** and
either **Fill pads** (Pads) or the staged **Revert** / **Apply** (Keys). Eight of
32 stable keyboard slots appear per view; the encoders walk destinations and
cross pages (see [Map and card picker keys](#map-and-card-picker-keys-2026-12-13)).
A populated pad or zone tap selects and auditions. The Pad Map's Choke stepper
stays visible. There is no Actions overlay: Shift holds Rename, Save copy, Clear
pad / zone and the New Voice actions.

**New drum kit** confirms creating a kit on the current Track, keeps its previous
sound in the Pool, names the kit automatically and opens ordered Sample Pool
selection after creation is confirmed. **Fill pads** opens the same selection
on an existing kit, starting at the selected pad. Rename stays in the Voice tools.

**From card** embeds the existing sample browser and names the destination Voice
and pad/zone. Select a WAV, then **Use sample** (or an encoder push) loads and
assigns it after correlated completion. It returns to the map without a detour
through Sample mode. Cancel does not assign; a changed Voice/map rejects the
pending assignment, retaining any successfully loaded asset in Memory. Browser
teardown occurs in the map service pass after the result callback returns.
Bulk selection currently uses resident samples; card/folder batches remain backlog.

Choose sample opens the resident Sample Pool picker (also offering From card). A single tap, a push
or **Assign** assigns and returns to the map. **Multiple** toggles an ordered selection retained across
picker pages; numbered rows show tap order. **Apply samples** fills consecutive
pads/zones starting at the selected destination, with a visible replacement
summary. It is disabled if the selection cannot fit. Keyboard batches default to
**Spread keys**: divide MIDI 0-127 evenly, full velocity, root at each span's
midpoint for multiple samples. A single sample spans all 128 keys, full velocity,
root C4, matching the default empty zone and Play on keys. **Keep ranges** preserves the destinations' existing key/velocity/root
values instead. Cancel leaves the map unchanged before Apply. Stop batch waits
for the admitted edit, then leaves the confirmed prefix in place. Errors,
unconfirmed edits, Track switches and link loss never replay the batch.

Per-pad Sound edits the pad's overrides; the Voice sound editor controls the
Voice. Mode belongs to the Voice. Keys retains the current map ranges and
enables pitch tracking/held notes. Pads explicitly confirms remapping slots 1-16
to the sixteen GM drum pad notes, full velocity and one-shot playback. Any occupied later slot rejects Pads
conversion without changing the map. Converting
back to Keys retains the pad ranges, rather than restoring the previous splits.
Save a copy before conversion to retain the original mapping.

The backend owns maps and revisions; the UI owns only selection and delivery.
Assignment waits for one correlated completion at a time, with revision checks
at admission and the voice-stop boundary. A batch is a sequence of confirmed
edits, not an atomic multi-zone transaction. Keyboard spread assigns the Sample
and range together in each publication. See the centralized
[protocol](features/inter-mcu-protocol.md#sample-map-authoring-protocol-13) and
[HV-047](hardware-validation.md#hv-047--sample-map-authoring-without-shift).

The Instrument Pool migration remains separate: these editors still address the
selected Track's legacy-owned Voice. Sample import does not assign a Track.

Five draggable controls stage key low/high, velocity low/high and root note;
Apply publishes the ranges and Revert discards them. Inclusive limits stay
ordered. A replacement revision discards a stale draft.

Shift → New keys... confirms replacement before naming an empty keyboard Instrument.
Shift provides Clear zone and Rename...; a populated zone tap auditions. Range edits preserve
held voices; assignment/clear stops only the edited Track. Replacing a sample
resets its zone's sample-specific region/loop markers, retaining key ranges,
tuning, gain and sound settings. Save copy preserves sparse slots and ranges in
WXI; Voice Browser recalls the result. The Banks grid imports Bank Presets and
their Voices; MIDI Program Change selects resident Preset slots. No physical panel gate is implied by these touchscreen controls.

The final editor regression selection passed 17 two-board HIL tests, covering
Key Map, Pad Map overrides, Track routing, Voice/Sample loading, shared pool
ownership and the sequencer grid. The historical pre-migration Key Map capture was inspected on
2026-09-11 after adjusting control heights to separate values from their fill
bars. The capture is local at logs/key-map-20260911.png (gitignored).

### Voice LFO (as built, 2026-09-12)

Voice → LFO presents two selectable per-voice LFOs. Each selection uses
eight value tiles arranged in two rows of four: the LFO selector plus waveform,
rate (0.01–100 Hz or musical duration), Sync Off/On, retrigger, delay, fade and
pitch-follow. Rate adjustment is logarithmic in Hz; synchronized durations
include 3/16. Switching Sync preserves Hz. These extended controls require
HV-015; the earlier two-board result below covers the prior control set. The page
uses the shared revisioned transport and common sound Apply/Revert actions, so
edits preview automatically and a WXI save persists the audible working copy.
Navigation waits for an outstanding delivery but does not require Apply/Revert
before leaving the tab. Held LFO, oscillator, gain and Env 2/3 edits use the
bounded live handoff, preserving source cursors, loop state and envelope/LFO
phase. Map/sample assignment and Instrument replacement retain their
stop/next-note boundary.
The Filter tab's third control selects the Voice-owned response mode:
LP, HP, BP or Notch. It replaces the former inert Env Amount placeholder and
coalesces mode, cutoff and resonance into the typed filter-settings edit;
Apply/Revert and WXI save use the same audible working-copy path. The fourth
control, MODEL, selects which filter renders that mode - SVF or Ladder (the
zero-delay-feedback ladder; see voice-model.md) - and travels
in the same edit, so it previews on held notes, undoes with Revert and
persists with the Voice. The console exposes it as `filtertopology` and
`MODEL <0|1>` on the Filter tab. The fifth and sixth controls, SLOPE (12 or
24 dB) and DRIVE (0-100%), complete the Voice-owned filter: same edit,
same preview/undo/save path, `filterslope` / `filterdrive` in the console
state and `SLOPE <0|1>` / `DRIVE <0-1000>` on the tab. The Filter tab row is
six tiles wide; the three word-valued tiles use the smaller mono value font
so "Band-pass" and "Ladder 2x" fit (`logs/filter-tab-20260914.png`).
The frontend suite passes 274 tests, and the two-board LFO HIL passes the
save/readback flow (11.70 seconds). The historical pre-migration capture is
`logs/instrument-lfo-20260912.png`.


### Sequencer Solo

Solo (normal row) on the Sequencer page solos the selected row's Track: the page
sends one `MIX_OP_SET_SOLO_MASK` selecting the audible Track, so the
engine never passes through a wrong intermediate mute set. The soloed row's
Track button turns green and its steps take a green outline; every other row
dims to half, as a row-muted row does, and the label reads `/ SOLO` or
`/ MUTE`. Unsolo (or Solo on another row) sends the new mask; un-solo
clears it. Solo is frontend-owned and sticky - leaving the page does not
clear it - and the UI re-sends its mask whenever the backend link comes up,
so a reboot of either board cannot leave the engine muted behind a page that
shows nothing. It is separate from the row Mute, which stops a row triggering
and is saved with the pattern. It replaced the Step off softkey, which only
duplicated tapping the step. Console: `seqsolo` (display Track number, 0 =
none) and `SOLO <0-16>`.

### Sequencer Locks

Locks (normal row) switches the existing grid's detail controls to four lock slots.
Slot/Parameter/Value drags and per-slot clearing use the same backend readback
and preview lifetime as note/velocity edits. Tapping the grid in this mode
selects a step without changing its trigger state. Grid restores normal editing.
An asterisk marks steps with locks. The focused two-board test covers four-slot
editing, individual clearing, navigation and pattern save/load.

### Stereo Mono setting

Voice > Osc exposes Mono (Off/On) beside Keytrack. Off preserves native
stereo; On downmixes stereo. This setting uses authoritative oscillator
readback and the existing Apply/Revert baseline, but affects new notes only.
Console `MONO 0|1` and `oscmono` use the same path. Project pan is labelled
Pan / Balance: mono pans, stereo balances. The Project `MUTE 0|1` command and
`mixmute` readback use the same control as its Track Mute tile.

Project mute readback is the user's stored mute target, independent of Solo.
The backend combines that target with the temporary Solo mask in one handoff;
manual mute has priority, and clearing Solo retains edits made while soloed.

### Project files

System → Projects opens named Save / Save as... / Load / New (Stage 7c, Project 4.0).
A Project is the sequence plus its sounds Bank (`sounds.wxb`, in the Project's
folder). **Save** (key 6, the main commit) overwrites the Project the session is, by its own name, and
is disabled until it has one; **Save as...** (key 2) saves under the typed name, never
over an existing one. **Load** opens a list of the saved Projects (see
[Browser and file keys](#browser-and-file-keys-2026-12-13)); Load and New
replace what is in memory. When the Daisy reports
unsaved changes (`ProjectStatusMessage::dirty`: sounds, sequence or both) they ask
**Save / Discard / Cancel** instead of the plain confirmation: Cancel (key 1) changes
nothing, Discard (key 2) sends the request with the discard flag, Save (key 6) saves
the current Project first and then runs the Load or New only if the Save succeeded.
A Project never saved has no name, so Save asks for one (the name sheet) and saves as
it. When the Daisy refuses a request because unsaved work appeared after the page
last read it (`PROJECT_UNSAVED`), the question is asked again. New clears the sequence
and keeps the current sounds. The decision logic is `spi_protocol/project_flow.hpp`.
The page polls correlated retained backend status, disables actions on stale
readback and keeps long jobs pending without replaying mutations. The "Last
saved/loaded" line shows `(unsaved ...)` while the Project is dirty. Errors say what
happened: a missing `sounds.wxb`, a sounds Bank that is damaged or from an older
WaveX version, or a Load that replaced the sounds but could not restore every Voice or
sample edit. Successful recall clears transient Solo through an atomic UI-domain reset
intent and invalidates sample metadata caches; neither comm callbacks nor storage jobs
call LVGL. Console: `NAME text` (for Save as), and `SAVE`, `DISCARD`, `CANCEL` to answer the
question; state keys `projectready`, `projectbusy`, `projectpending`, `projecterror`,
`projectconfirm`, `projectunsaved`, `projectdirty`, `projectmsg`, `projectname`. See
[Project persistence](features/project-persistence.md) and
[HV-007](hardware-validation.md#hv-007--project-save-load-and-recovery).


### Project Pattern slots

Sequence → Patterns shows 128 stable Project slots. Previous/Next and
the encoder choose a destination; Create and Copy active require an empty slot,
while Rename and Launch require an occupied one. Create/Copy/Rename require
stopped, unarmed playback. Launch selects while stopped or queues at the next
loop while playing; Stop cancels the queue. Launch retains outgoing edits without changing Voices,
mixer or tempo. Files opens standalone import/export for the active slot.
The page uses correlated status snapshots and retained completion, disables
stale actions, never replays a mutation on reconnect, and deletes its timer on
exit. Project Save persists the complete collection. See
[Pattern management](features/pattern-management.md).

The Sequencer grid uses Pattern-scoped pages and edits. Each whole-Pattern
replacement advances an epoch; an incoming epoch clears other cached rows, and
edits echo the displayed epoch/slot so a delayed command cannot alter a newly
selected Pattern. The heading identifies the displayed slot. Grid edits remain
available while a launch is queued and are captured in the outgoing Pattern.

### Song arrangement

`UISongPage` (Sequence → Songs), follows the
same correlated polling and retained-completion pattern as the slot/file pages.
It displays six arrangement rows, a separate section/Pattern/repeat/tempo edit
column, and the actual playing section. Draft edits require Apply/Revert; playback
freezes arrangement edits. Widgets compare values before repainting on each poll.
See [Song sequencing](features/song-sequencing.md) for operation and timing rules.

### Recording and performance controls (as built, 2026-10-01)

Sample → Record owns only the visible configuration/readback; its take name is
entered through the shared name sheet from the Rename key, and the record state
is the hero card's pill and border.
Capture continues on Daisy across navigation. Source meters, pending actions and
take identity come from typed status; Save/Done selects the resulting Pool sample
for existing editing and assignment. See [recording](features/sampling-and-recording.md).

Play → Arp edits Track performance with independent revisions and automatic
application. Shift → Arp toggles it on Pads/Keys. Project save/load owns the
settings; sound Apply/Revert and replacement preserve them. Global LFO is Play → Global LFO (also opened from Voice → Mod), with independent
session settings and reset; Voice saves do not own it. Unchanged polling
replies reuse tile values and do not rewrite status labels.

Sequencer short taps toggle on release; long presses enter held-step lock mode
without toggling. Encoder bindings target the four displayed slots only during
the hold. Scoped Pattern identities reject stale edits. A callback-owned eviction
notice crosses the frontend mailbox and is displayed in the header context for
three seconds, then the normal page context returns. UI-task servicing owns all
LVGL changes; transport callbacks only publish values.
The frontend mailbox tags each received notice with the observed Daisy boot
identity. The navigator consumes only its current boot's notice and retires
the cached count/header notice when that identity changes or becomes unavailable.

### Banks (UI v3, 2026-10-07; Bank 4.0, 2026-10-09)

`UIBankGridPage` shows the open Bank as a 4x4 grid of **Preset** slot cards,
matching the pads, on eight pages. A Bank holds the Voice
Pool and Preset Pool, or a subset (Voice/Preset Stage 7c, decision 16).
`NAV_A` moves the focus ring across all 128 slots and changes page at the
edges, `NAV_B` moves a whole page; a push of either encoder or a tap toggles an
occupied slot's selection, and a strip of page numbers under the cards is the
touch route to a page (selected
cards fill with the accent). Cards show the slot number, the Preset name or
"empty", and its type and Voice count (`KEYS 2v`, `DRUM 1v`), or SELECTED, or
"-> PRESET n" after an Add moved that Preset. The inspector shows the Bank name,
how many Presets are selected out of how many the Bank holds, sample memory in use
(polled `MSG_STATUS` sample memory) and the last result, or during a confirmation
the Tracks that will switch Presets. The page is Preset → Banks, also opened from the Presets page (Import).

| Key | Normal | Shift |
|---|---|---|
| 1 | Open... (Bank file browser) | All Voices / Named Voices |
| 2 | New... (name sheet) | Replace all... |
| 3 | Select page / Clear page | Clear all... (destructive; see below) |
| 4 | Replace... | Clear selection |
| 5 | Save as Bank... (name sheet; the whole set) | Save copy... (name sheet, then Include/Exclude WAVs) |
| 6 | **Add selected** (primary, no confirmation); **Add Voices** when importing all Voices with no Presets selected | (none) |

Add selected and Replace bring the Voices the selected Presets name. **All Voices**
(Shift, key 1) selects importing the Bank's other Voices (`BANK_IMPORT_ALL_VOICES`), and with
nothing selected Add imports just the Voices. Without it the result line says how many
Bank Voices no selected Preset used were not imported. Replace all always brings every
Voice. **Save as Bank...** here writes the whole Pools (every Preset and every Voice,
referenced or not); to save a subset use the Presets page.

**Clear all...** (Shift, key 3; Stage 8a) empties the Voice Pool and the Preset Pool and
unbinds every Track. It opens a confirmation that first reads the Daisy's unsaved state
and the Pool counts, then names what is lost ("Clear 12 Voices and 9 Presets? Tracks 1-4
go silent."). Unsaved sounds: Cancel (key 1), **Save as Bank...** (key 3: name sheet, the
ordinary Save as Bank, then the clear) and **Clear** (key 6, destructive: discards).
Otherwise Cancel and Clear. Samples stay loaded. Afterwards the cursor's Preset and Voice
are dropped and the Pool views re-read. The Shift > Presets key it replaced is gone: the
Preset tab strip and the Presets tab reach that page. See
[Clear all sounds](features/bank-persistence.md#clear-all-sounds).

Replace and Replace all open a confirmation: the inspector lists each Track whose
Preset slot changes (`TrackBindingMessage.preset_slot`) with its current Preset
and the incoming one (or "(none)" when the Bank has nothing in that slot), reading
any Bank slot it needs first; Cancel (key 1) or Replace / Replace all (key 6).
Tracks keep their Preset slot numbers. Save copy asks for the name, then shows a
confirmation with Include/Exclude WAVs (key 4) and Save copy (key 6). Names are read one
slot per request, at most every 50 ms with one outstanding: preview slots first,
then unread cards on the page, then the focused card every 300 ms, which keeps
status fresh. Readback older than 1.5 s disables actions; a changed Bank revision
or name clears the cache and the selection. Completion is matched by request id
and operation, never replayed; the import result then lists moved Presets and the
Voices copied, or the shortfall (Voice slots, Preset slots or sample memory) with
the counts and the Bank Voices left behind. A Save as Bank result counts the Presets
and Voices saved. Ten seconds without completion reports the outcome as unconfirmed.

Opened from the Presets page's Import... on an empty slot, the page targets that
one Preset slot instead: one Bank Preset can be selected and **Import to slot n**
(key 6) sends an Add with that `destination`; Open... stays in key 1, and New..., Replace, Save
as Bank and the whole Shift row are not offered. A slot filled in the meantime is refused and nothing changes.

Console: `SELECT n` (Bank Preset slot), `NAME text`, `OPEN name`; state keys
`bankready`, `bankpage`, `bankfocus`, `bankselected`, `bankpresets`, `bankvoices`,
`bankallvoices`, `bankconfirm`, `bankpending`, `bankbusy`, `bankerror`, `bankfocusname`,
`bankfocustype`, `bankwill`, `bankmsg`, `bankname`, `bankclear` (0 none, 1 reading, 2
asking) and `bankclearunsaved`. Widget tests cover reading,
Add, Replace preview and confirm, Replace all, Clear all (counts, Tracks, the unsaved
choice, Save as Bank then clear, Cancel, a stale refusal), Save as Bank (with the omitted
count), Save copy, size reports, Bank changes and paging; panel, link and audio
acceptance are HV-048 step 6 and HV-050 step h.

### Sounds (UI v3, 2026-10-07)

`UIPoolPage` shows the Project's 128-slot Voice Pool as a 4x4 grid of
slot cards on eight pages. `NAV_A` moves focus across all slots and changes page
at edges, `NAV_B` moves a whole page, a tap focuses a card and a strip of page
numbers under the cards is the touch route to a page; a push opens the focused
sound (EDIT), or the import on an empty slot. Cards show the slot number, the sound name or "empty", mode (KIT/KEYS),
and the Tracks playing it. The inspector shows the focused sound (slot, mode,
zone count, Tracks that play it), Pool occupancy n/128, sample memory used and
the last result; during Assign it shows the Track picker and what that Track
plays now and will play; before a Copy replaces a sound it shows which sound
is replaced and which Tracks will play the copy.

| Key | Normal | Shift |
|---|---|---|
| 1 | (none) | (none) |
| 2 | New Keys... (name sheet) | Copy/Move... |
| 3 | New Kit... (name sheet) | (none) |
| 4 | Duplicate (to first free slot) | (none) |
| 5 | Rename... (name sheet) | Remove... |
| 6 | **Assign...** (primary); **Import...** on an empty slot | (none) |

Assign opens a 4x4 Track picker (T1–T16) starting at the selected Track; tap,
`NAV_A` (one Track) or `NAV_B` (a row of four) change it, and a push runs the
commit key. Key 6 names what it does:
**Assign to Tn** for an empty Track, **Replace on Tn** when the Track plays
another sound (the key is the confirmation), **Unassign Tn** when it already
plays this one. Cancel is key 1.

Import... (key 6 on an empty slot) fills that slot from a file without touching
any Track: **From file...** (key 4, primary); Cancel is key 1. It opens the Voice
browser with an IMPORT TO card naming the slot in place of the Track picker; its
**Import to slot n** key loads the WXV/SFZ there (`VOICE_OP_FLAG_POOL_SLOT`). A
Bank holds Presets, not Voices (Stage 6c), so Bank import and Save as Bank moved
to the [Presets page](#presets-voicepreset-stage-6b-2026-10-09); the Voices page
has no From Bank... or Export... key.

Copy/Move... marks the focused sound as the source; focus a destination, then
Copy here (key 4) or **Move here** (key 5, primary). Move onto an occupied
slot swaps the two; Tracks keep their sounds. Copy onto an occupied slot asks
first: Cancel (key 1) returns to choosing a destination, Replace (key 6)
overwrites it. Remove... asks first; Remove (key 6) unassigns the Tracks using
the sound. New Keys/Kit names a new sound into the focused empty slot.

The page reads Pool pages via `MSG_POOL_PAGE_REQ`/`MSG_POOL_PAGE`, at most one
outstanding every 50 ms: the page the Track picker needs first, then the shown
page while stale, then a refresh every 300 ms. Readback older than 1.5 s, a
pending command or a changed Pool generation disables actions until re-read.
Commands go out as `MSG_POOL_OP` with request id; completion is matched by
operation on `MSG_POOL_STATUS`. Five seconds without completion reports the
outcome as unconfirmed.

Console: `FOCUS n`, `TRACK n`, `NAME text`; state keys
`poolready`, `poolpage`, `poolfocus`, `poolcount`, `poolmode`, `pooltrack`,
`poolpending`, `poolname`. Widget tests cover reading, Assign/Replace/Unassign,
Move, Copy with Replace confirmation, Remove, Duplicate, New, Import from a file
(not the Voice browser's load), the absence of Bank keys, generation changes and
opening Presets; panel, link and audio acceptance are HV-048 step 8.

### Presets (Voice/Preset Stage 6b, 2026-10-09)

`UIPresetsPage` shows the Project's 128-slot Preset Pool exactly as the
Voices page shows the Voice Pool: a 4x4 grid on eight pages (`NAV_A` one slot, `NAV_B` a page, a page strip for touch), tap to focus, the same Track picker. A Preset stacks up
to eight Voice references and carries a drum/melodic type; Tracks play Presets
(see [roadmap](voice-preset-roadmap.md)). Cards show the slot number, the
Preset name or "empty", its type (DRUM/KEYS), its Voice count and the Tracks
playing it. The inspector shows the focused Preset's name, slot, type, Voice
count, the Voices it uses (one line per ref, named from the Voice Pool; the refs
come from a `PRESET_EDIT_GET` for the focused slot) and the Tracks that play it,
the Pool count n/128 and the last result. During Assign it shows the Track
picker and what the Track plays now and will play; during Remove it names the
Tracks that go silent and says the Voices stay in the Voice Pool.

| Key | Normal | Shift |
|---|---|---|
| 1 | Voices (jumps to Voice → Voices) | (none) |
| 2 | Edit (opens the Preset editor) | New from Voice... (Voice picker) |
| 3 | New... (empty Preset; name sheet) | Rename... (name sheet) |
| 4 | Duplicate (to first free slot) | Remove... |
| 5 | Save as Bank... (export mode) | Import... (Bank grid, multi-select) |
| 6 | **Assign...** (primary); **Import...** on an empty slot | (none) |

On an empty focused slot, key 6 is **Import...** (primary) in place of Assign: it
opens the [Banks](#banks-ui-v3-2026-10-07) grid to import exactly one Bank Preset,
with its Voices, into that slot. Shift → Import... opens the grid for a multi-select
Add or Replace. Save as Bank... opens the export mode (Stage 7c): tapping or
pushing either encoder on an occupied Preset marks it (MARKED, accent fill), and the keys become Cancel, Mark / Unmark, Mark all, Clear marks,
**Whole set...** and **Export marked...** (primary, needs a mark). Whole set names a new
Bank and writes every Preset and every Voice, including Voices no Preset uses; Export
marked writes the marked Presets and only the Voices they name and says how many Voices
it left out. Each reads the open Bank's revision first, then sends `MSG_BANK_EXPORT`
(an empty selection is the whole set); completion arrives through `MSG_BANK_STATUS`, the
new Bank becomes the open Bank and a successful save leaves the mode.

Assign works as on the Voices page: **Assign to Tn** for an empty Track,
**Replace on Tn** when the Track plays another Preset (the key is the
confirmation and carries `PRESET_CONFIRM` with the Preset the Track must still
be playing), **Unassign Tn** when it already plays this one; Cancel is key 1 and
no `< Track` / `Track >` keys exist.
New from Voice... opens the Voice picker (the Voices page in pick mode, which
offers only Cancel and Choose); the chosen Voice makes a one-ref Preset named
after it, bound to no Track, in the focused slot when empty, otherwise the first
free one. The Track page's **Assign** key opens this page already focused on the
Preset the current Track plays, with Assign aimed at that Track.

Reads, pending commands and timeouts follow the Voices page (`MSG_PRESET_PAGE_REQ`
/ `MSG_PRESET_PAGE`, `MSG_PRESET_OP` matched by operation on `MSG_PRESET_STATUS`).
The Daisy's refusal reasons are shown in the last result. Console: `FOCUS n`,
`TRACK n`, `MARK n` (export mode), `NAME text`; state keys `presetready`, `presetpage`,
`presetfocus`, `presetcount`, `presetmode`, `presetmarked`, `presettrack`,
`presetpending`, `presetbankbusy`,
`presetmsg`, `presetname`. Widget
tests cover reading, Assign/Replace/Unassign, New, New from Voice, Duplicate,
Rename, Remove, Edit, Import, Save as Bank (whole set and Export selected), the full-pool limit and the
Track-page entry; panel, link and audio acceptance are HV-050 step 4 (Bank checks
in step h).

### Preset editor (Voice/Preset Stage 6b, 2026-10-09)

`UIPresetEditPage` edits one Preset. Add Voice and Change Voice open its
resident picker with playable preview; the editor itself does not play notes. From the top: a list of up
to eight ref rows (number, Voice name and Pool slot, key range as note names,
velocity range, volume, pan, tune), the focused ref's eight value tiles (KEY LO,
KEY HI, VEL LO, VEL HI, VOLUME, PAN, TUNE, FINE), the Preset's four tiles
(MASTER, TRANSPOSE, EFFECT SEND, TYPE) and the E1-E4 encoder strip. The empty
row after the last ref is a tap target that opens the Voice picker. EFFECT SEND
is stored but inert and says so on the tile (no effect engine yet).

| Key | Normal | Shift |
|---|---|---|
| 1 | (none) | (none) |
| 2 | < Ref | < Field |
| 3 | Ref > | Field > |
| 4 | Add Voice... (Voice picker) | Value - |
| 5 | Remove ref | Value + |
| 6 | **Edit Voice** (primary) | Change Voice... (picker replaces the focused ref's Voice) |

The main encoder edits the focused tile; push moves to the next tile. E1-E4 (the
pots) edit the four tiles of the focused group: key and velocity range, then
volume/pan/tune/fine, then the Preset's four. Touch: tap a row or a tile to
focus it, drag a tile to edit it. Values are percent for volume, pan, master and
send; semitones and cents for tune and transpose; a range's low end never
passes its high end.

Edits follow the revisioned-editor pattern: the page keeps a desired copy,
sends the first field that differs through `MSG_PRESET_EDIT_OP` (set ref, set
globals, set type) carrying the Preset's identity and revision, and replaces its
copy with the whole Preset in `MSG_PRESET_EDIT_SYNC`. Rapid turns of one field
send only the last value; only one request is outstanding; a lost reply is
recovered by reading again, never by replaying the edit. Add, replace and remove
of a ref wait until nothing else is outstanding. A refusal (the 128-key limit,
an empty Voice slot, a stale revision, a busy Daisy) is shown on the hint line
and as a REFUSED header pill for six seconds, and the values fall back to the
Daisy's. A Preset replaced or removed under the editor stops it editing.

**Edit Voice** selects the focused ref's Voice as the current Voice and opens
Voice → Osc. It needs no Track: a Preset no Track plays is editable, and so is
a Voice no Preset references (see [Global cursor](#global-cursor-and-header-chips-voicepreset-stage-7a)).

Console: `ROW n`, `FIELD n`, `ADJUST field steps`, `ADD voice-slot`, `REMOVE`;
state keys `editready`, `editslot`, `editcount`, `editrow`, `editfield`,
`editdirty`, `editerror`, `edittype`, `editmaster`, `edittranspose`, `editsend`,
`editkeylo`, `editkeyhi`, `editvol`. Unit tests cover the delivery
model and command builders; widget tests cover the page. Panel, link and audio
acceptance are HV-050 step 4.

### Global cursor and header chips (Voice/Preset Stage 7a)

The ESP32 holds one cursor that every editor acts on: the current Track
(`ui/current_track.h`), Sample (`ui/current_sample.h`) and, in
`ui/current_cursor.h`, the current Preset and current Voice. Each of the last two
is a Pool slot plus the Daisy's boot-scoped identity and a label.

- Selecting or changing the Track sets the Preset to the Track's bound Preset
  and the Voice to that Preset's first ref (both none when the Track has no
  Preset). The values come from the Track binding the Daisy pushes; the lookup
  repeats until the binding is known. Re-selecting the same Track does not move
  the cursor (the Sequencer page does it on every step); the Track page's select
  does, through `followCurrentTrack()`.
- Focusing or opening a Preset on the Presets page sets the Preset and its first
  ref's Voice.
- Selecting a Voice on the Voices page, or a ref row in the Preset editor, sets
  the Voice only. The Voices page's picker mode never moves it.
- A backend session or sample epoch change clears both, like the current
  Sample; the cursor then follows the Track again. Removing the cursor Voice
  clears it.

The 6b "current layer" is gone. **Voice editors address the current Voice by
Voice slot**, with its identity and the expected revision: every Voice tab, Apply
and Revert, Polyphony (Sound scope), Key Map, Sample Map, Pad Map, Pad Sound,
Tags, Save and Rename. Each page reads the cursor every tick and resets its
models when the Voice changes; with no Voice it says "No Voice selected" and
sends nothing. An unassigned Voice is fully editable (Key Map, Sample Map, Pad
Sound, Tags and Browse are no longer limited to a Track's first layer). The
Track allocation override, Arp, MIDI, mix and the Play page's knobs stay
Track-addressed; the Play page reads the Track's own first Voice.

Editor note keys and pads play the current Track. When the cursor Voice is not
one of the refs of the current Track's Preset, the editor shows "Not on Track n -
notes play Track n's Preset". The Preset Add/Change Voice picker is the
explicit exception: it auditions a resident Voice with a separate playback owner.

**Header chips.** The header shows the cursor as up to three chips right-anchored
left of the mode's tab strip: the Track (`T3`), the Preset
(`P7 Warm Pad`) and the Voice (`V12 Kick`), slots 1-based. A none Preset or Voice
shows no chip. They use the existing header layout constants. When the header is
crowded the Preset chip hides first (a Track and Voice remain), then the Voice
chip is clipped, then all hide; the page's context line keeps at least its
minimum width unless that would remove the Track and Voice chips. The chips refresh
from the UI task's notice pass. The debug console STATE reply carries `cpreset`,
`cvoice` and `transport`.

**PLAY_STOP** is global (`ui/transport_control.h`, dispatched in
`InputDispatcher`): it starts or stops the sequencer from any page and is never
forwarded to a page. REC is global as well since Stage 7b (above).

### Oscillator playback selection

Voice → Osc → **Playback...** (or an encoder push on Osc) opens the Playback
picker: one scrolling list grouped Smooth, Held, Ensoniq Mirage, E-mu
Emulator II and Korg DSS-1, whose rows are the nine playback values
(Interpolated, Held, Mirage DOC32, EII, DSS-1 12/10/8/7/6-bit). The right
panel describes the mode and, for EII and DSS-1, the shared note limit.
Either encoder turns the selection; a push or **Use** applies it, **Cancel**
or Back leaves. The Osc status displays the current reconstruction and
"next note". Selection is independent of
sample ownership. It follows authoritative oscillator readback, revision,
pending/reconnect handling and sound Revert. Console `PLAYBACK 0..8` and
`oscplayback` permit repeatable keyboard/sequence comparisons. Streamed Sample
Edit audition retains interpolation; mode comparison uses Voice notes.

### Note release ownership

The application note owner retains admitted source/address counts, timed pad
auditions and queued releases independently of pages. The UART worker pumps it
before its idle wait and after freeing TX queue capacity, outside the link
mutex. UI/LVGL startup and servicing are not prerequisites. Source retirement
transfers counts to this owner; it never calls LVGL. Physical congested release
latency remains open in HV-014, HV-034 and HV-035.

### Playable Voice picker (2026-10-18)

Preset Edit → Add Voice and Shift → Change Voice open `UIPoolPage` in preview
mode. The grid selects resident Voices without moving the editor cursor. The
inspector has twelve press/release keys; panel pads and the selected Track's
MIDI input also play the candidate. The six softkeys are Cancel, Page >,
Preview (retry), Audition, Octave + and Use. Audition is available through the
existing SOFT4 mapping. New from Voice retains its ordinary Choose picker.

Select/Keep/Use replies are copied through the inter-MCU snapshot lock and
consumed by the page timer. Matching boot, local lease epoch, session, request
and operation are required. Keep polling does not redraw unchanged content or
retire edit readiness. Use holds navigation until confirmation or an explicitly
unconfirmed timeout. Exit retires local presses and requests Cancel; rejected
Cancel sends are covered by the backend lease. Reconnect and Track changes
require reopening. The page never restores a Preset by copying old UI values
back: preview has not changed it. See [ownership and Use semantics](features/voice-model.md#playable-resident-voice-preview-2026-10-18)
and [HV-052](hardware-validation.md#hv-052--playable-resident-voice-preview).
