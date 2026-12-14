"""Host-side driver for the boards' debug consoles (tests/hil).

One Target per board. Every call is acknowledged: the driver writes
"WAVEX-DBG <seq> <VERB> ..." to the console port and waits for the line
"WAVEX-DBG: <seq> OK ..." / "... ERR <reason>" carrying its own sequence
number, so a test never sleeps-and-hopes
(docs/features/debug-harness-and-hil.md §3). The grammar itself is pinned
by firmware/shared/tests/debug/.

Transport: the same arrangement scripts/wavex_log.py uses - the port is
written without being claimed for reading, and replies are read from the
serial logger's file (logs/<board>.log, `make logs-start`). That keeps the
loggers running through a HIL run so every board line lands in one place,
and it means the logger must be alive: Target.probe() checks that a PING is
answered *and* that the log file moved, which is the stale-logger symptom
the bench notes warn about.
"""

import os
import re
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO_ROOT, "scripts"))

from serial_ports import DAISY_CDC, ESP32_CONSOLE, find_tty  # noqa: E402

BOARDS = {
    "daisy": {"vidpid": DAISY_CDC, "log": "logs/daisy.log"},
    "esp32": {"vidpid": ESP32_CONSOLE, "log": "logs/esp32.log"},
}

# Kit pads occupy the General MIDI drum range: pad i (0-based) is note
# GM_PAD_FIRST_NOTE + i. Mirrors VOICE_PAD_FIRST_NOTE in
# firmware/shared/spi_protocol/protocol.h, the single source of truth.
GM_PAD_FIRST_NOTE = 36

_ACK = re.compile(rb"WAVEX-DBG: (-?\d+) (OK|ERR)(?: (.*))?$")


class TargetError(Exception):
    pass


class LogTail:
    """Follows a logger's file from its current end; survives rotation."""

    def __init__(self, path):
        self.path = path
        self.fh = open(path, "rb")
        self.fh.seek(0, os.SEEK_END)
        self.ino = os.fstat(self.fh.fileno()).st_ino

    def _reopen_if_rotated(self):
        try:
            st = os.stat(self.path)
        except OSError:
            return
        if st.st_ino != self.ino:
            self.fh.close()
            self.fh = open(self.path, "rb")
            self.ino = st.st_ino
        elif st.st_size < self.fh.tell():
            # make esp32-reset restarts loggers with the same file truncated
            # in place. Do not wait at its previous session's byte offset.
            self.fh.seek(0)

    def lines(self, timeout):
        """Yields complete lines (bytes, stripped) for `timeout` seconds."""
        deadline = time.monotonic() + timeout
        partial = b""
        while time.monotonic() < deadline:
            chunk = self.fh.readline()
            if not chunk:
                self._reopen_if_rotated()
                # Directory cleanup awaits an acknowledgement per entry. Keep
                # host polling short without busy-spinning or sending ahead.
                time.sleep(0.002)
                continue
            if not chunk.endswith(b"\n"):
                partial += chunk
                continue
            line = (partial + chunk).rstrip(b"\r\n")
            partial = b""
            yield line

    def close(self):
        self.fh.close()


class Target:
    # wait_state() poll period. Each poll is one console round trip.
    POLL_S = 0.025

    def __init__(self, board, run_log=None):
        if board not in BOARDS:
            raise ValueError(board)
        self.board = board
        self.port = find_tty(*BOARDS[board]["vidpid"])
        if self.port is None:
            raise TargetError(f"no {board} on USB")
        self.logfile = os.path.join(REPO_ROOT, BOARDS[board]["log"])
        if not os.path.exists(self.logfile):
            raise TargetError(
                f"{self.logfile} missing - start the serial loggers "
                "(make logs-start)"
            )
        self.tail = LogTail(self.logfile)
        self.seq = int(time.time()) % 100000 * 10
        self.run_log = run_log

    # -- transport ---------------------------------------------------------

    def _write(self, line):
        # Re-resolve on every write: the Daisy re-enumerates on reset.
        port = find_tty(*BOARDS[self.board]["vidpid"]) or self.port
        self.port = port
        fd = os.open(port, os.O_WRONLY | os.O_NOCTTY)
        try:
            os.write(fd, (line + "\n").encode())
        finally:
            os.close(fd)
        if self.run_log:
            self.run_log.write(f"{self.board} > {line}\n")

    def cmd(self, verb, *args, timeout=3.0):
        """Sends one verb; returns the OK dict. Raises on ERR/timeout."""
        self.seq += 1
        seq = self.seq
        line = " ".join(["WAVEX-DBG", str(seq), verb] + [str(a) for a in args])
        self._write(line)
        want = str(seq).encode()
        for raw in self.tail.lines(timeout):
            if self.run_log:
                text = raw.decode(errors="replace")
                self.run_log.write(f"{self.board} < {text}\n")
            m = _ACK.search(raw)
            if not m or m.group(1) != want:
                continue
            body = (m.group(3) or b"").decode(errors="replace")
            if m.group(2) == b"ERR":
                raise TargetError(f"{self.board}: {verb} -> ERR {body}")
            return _parse_kv(body)
        raise TargetError(
            f"{self.board}: no ack for '{line}' within {timeout}s",
        )

    def probe(self):
        """True when the board answers and the logger is actually moving."""
        before = os.stat(self.logfile).st_mtime
        try:
            self.cmd("PING", timeout=2.0)
        except TargetError:
            return False
        return os.stat(self.logfile).st_mtime >= before

    def expect_log(self, pattern, timeout=5.0):
        """Waits for a log line matching `pattern` (regex, str). Returns it."""
        if isinstance(pattern, str):
            pattern = pattern.encode()
        rx = re.compile(pattern)
        for raw in self.tail.lines(timeout):
            if rx.search(raw):
                return raw.decode(errors="replace")
        raise TargetError(
            f"{self.board}: no log line matching {pattern!r} within {timeout}s"
        )

    # -- conveniences ------------------------------------------------------

    def state(self):
        return self.cmd("STATE")

    def wait_state(self, timeout=5.0, **conds):
        """Polls STATE until every key=predicate holds; returns the state.

        A predicate is a callable on the string value, or a plain value that
        must compare equal (as strings).
        """
        deadline = time.monotonic() + timeout
        last = None
        while True:
            last = self.state()
            ok = True
            for key, want in conds.items():
                have = last.get(key)
                if callable(want):
                    ok = ok and have is not None and want(have)
                else:
                    ok = ok and have == str(want)
            if ok:
                return last
            if time.monotonic() > deadline:
                raise TargetError(
                    f"{self.board}: state never met {conds}; last {last}",
                )
            # Bound repeated STATE queries separately from log-tail polling.
            time.sleep(self.POLL_S)

    def close(self):
        self.tail.close()


class Esp32(Target):
    def __init__(self, run_log=None):
        super().__init__("esp32", run_log)

    def key(self, name, action="TAP"):
        """Presses a panel key by PanelKey name (SOFT3, SAMPLE, PAD16...)."""
        return self.cmd("KEY", name, action)

    MODES = ["Sample", "Voice", "Preset", "Sequence", "System", "Play"]
    MODE_TABS = {
        "Sample": ["Record", "Samples", "Edit", "Process"],
        "Voice": ["Voices", "Osc", "Map", "Env", "Amp", "Filter", "Mod"]
        + ["LFO", "Tags"],
        "Preset": ["Presets", "Edit", "Banks"],
        "Sequence": ["Steps", "Patterns", "Songs", "Tracks"],
        "System": ["Projects", "Display", "Storage", "MIDI", "System"]
        + ["Calibrate", "Pots", "Diagnostics"],
        "Play": ["Perform", "Arp", "Mixer", "Global LFO"],
    }

    def open_mode(self, mode, tab=None, timeout=5.0):
        """Opens a mode (MODE verb), optionally on one of its tabs.

        Returns the STATE once it shows mode=<Mode> at its root (depth 1)
        and, when `tab` is named, tab=<tab> (compared case-insensitively).
        Without a tab the mode opens on its remembered tab.
        """
        # MODE takes one word for the tab; "Global LFO" goes via PAGE TAB.
        spaced = tab is not None and " " in tab
        args = (mode,) if tab is None or spaced else (mode, tab)
        deadline = time.monotonic() + timeout
        while True:
            try:
                self.cmd("MODE", *args)
                break
            except TargetError as error:
                # A page with a request in flight (a save, a Voice edit)
                # refuses to be left until the reply lands.
                if (
                    not str(error).endswith("ERR refused")
                    or time.monotonic() >= deadline
                ):
                    raise
                time.sleep(0.2)
        if spaced:
            return self.select_tab(tab, timeout)
        conds = {"mode": mode.capitalize(), "depth": "1"}
        if tab is not None:
            want = tab.lower()
            conds["tab"] = lambda have: have.replace("_", " ").lower() == want
        return self.wait_state(timeout=timeout, **conds)

    def select_tab(self, tab, timeout=5.0):
        """PAGE TAB <title> within the open mode; waits for tab=<title>."""
        self.page("TAB", tab)
        want = tab.lower()
        return self.wait_state(
            timeout=timeout,
            tab=lambda have: have.replace("_", " ").lower() == want,
        )

    def tab_titles(self, state=None):
        """Header-strip tab titles of the open mode, from tab0..tabN."""
        st = state or self.state()
        out = []
        while f"tab{len(out)}" in st:
            out.append(st[f"tab{len(out)}"].replace("_", " "))
        return out

    def enc(self, delta, steps=True):
        """Turns the encoder by `delta` detents.

        One event per detent by default - a slow human turn - because some
        pages step once per event whatever magnitude it carries. steps=False
        posts a single event carrying the whole magnitude, the way the UI
        task's poll does for a fast spin.
        """
        if not steps:
            return self.cmd("ENC", delta)
        unit = 1 if delta > 0 else -1
        for _ in range(abs(delta)):
            out = self.cmd("ENC", unit)
        return out

    def enc_b(self, delta, steps=True):
        """Turns NAV_B (EncoderUp/Down) by `delta` detents; positive is
        clockwise. The console posts it through the POT verb, which carries
        the same event types the second navigation encoder produces. NAV_A
        is enc().
        """
        return self.pot(delta, steps)

    def pot(self, delta, steps=True):
        if not steps:
            return self.cmd("POT", delta)
        unit = 1 if delta > 0 else -1
        for _ in range(abs(delta)):
            out = self.cmd("POT", unit)
        return out

    def tap(self, x, y):
        return self.cmd("TAP", x, y)

    def home(self):
        """HOME: the main menu (the boot page; STATE mode=Home, depth 1)."""
        self.cmd("HOME")
        return self.wait_state(mode="Home", depth="1")

    def perform(self):
        """Back to the test baseline: Play -> Perform, no sub-pages.

        What HOME did before the main menu existed (stage 7e); most tests
        reset to it between steps.
        """
        return self.open_mode("Play", "Perform")

    def track(self, n):
        """TRACK n: select a Track and ask the Daisy for its binding.

        The Voice / Preset cursor follows a Track only when the selection
        changes (Stage 7a), so a Track whose binding was set from the Daisy
        console since it was selected is stepped away from first.
        """
        if self.state().get("track") == str(n):
            self.cmd("TRACK", (n + 1) % 16)
        return self.cmd("TRACK", n)

    def page(self, *args):
        return self.cmd("PAGE", *args)

    def page_retry(self, *args, timeout=5.0):
        """PAGE that waits for the page to accept it.

        A page answers `ERR unknown` to a command whose model is not ready
        (the Track page's MIDI / PROGRAM before its first readback lands);
        retry until `timeout` instead of failing on the race.
        """
        deadline = time.monotonic() + timeout
        while True:
            try:
                return self.page(*args)
            except TargetError as error:
                if (
                    not str(error).endswith("ERR unknown")
                    or time.monotonic() >= deadline
                ):
                    raise
            time.sleep(0.1)

    def select_file(self, name, timeout=10.0):
        """Select a listed entry by name; never resend Load.

        A long listing arrives 20 entries at a time, the page holding the
        highlight, so SEL finds only names on that page. After a short wait
        the list encoder (POT; the browser ignores ENC) sends the highlight
        to the top, then on a page at a time (one event carrying 20 detents),
        searching each page once it has
        arrived, until the name is found or the highlight stops at the last
        entry. /wavex/voices grows with every HIL run, so this must reach the
        end of a listing of any length the Daisy serves (500 entries).
        """
        deadline = time.monotonic() + timeout
        jump_after = time.monotonic() + 2.0
        jump = -500  # to the top first (BROWSE_DIRECTORY_ENTRY_LIMIT)
        while True:
            try:
                return self.page("SEL", name)
            except TargetError as error:
                if (
                    not str(error).endswith("ERR noentry")
                    or time.monotonic() >= deadline
                ):
                    raise
            if jump and time.monotonic() >= jump_after:
                before = self.state().get("sel", "-")
                try:
                    self.pot(jump, steps=False)
                except TargetError:
                    time.sleep(0.1)
                    continue  # input queue full: try again
                # Search a page only once it has arrived: jumping on first
                # would skip one unsearched.
                try:
                    self.wait_state(
                        timeout=3.0,
                        sel=lambda sel: sel not in ("-", before),
                    )
                    jump = 20
                except TargetError:
                    # Already at the top, or on the last entry.
                    jump = 20 if jump < 0 else 0
                deadline = max(deadline, time.monotonic() + 3.0)
            time.sleep(0.1)

    def softkeys(self, state=None):
        """{label: (index, enabled, (x, y))} for the row STATE reports."""
        st = state or self.state()
        keys = {}
        for i in range(6):
            label = st.get(f"sk{i}")
            if not label or label == "-":
                continue
            en = st.get(f"sk{i}en", "1") == "1"
            xy = st.get(f"sk{i}xy")
            pt = tuple(int(v) for v in xy.split(",")) if xy else None
            keys[label.replace("_", " ")] = (i, en, pt)
        return keys

    def softkey(self, label, state=None, timeout=2.0):
        """Taps the softkey with `label` through the real touch path.

        Pages rebuild their softkey row after a readback, not on the event
        that changed it, so a key can appear or enable a moment after the
        state a test waited for. Wait briefly for it before giving up.
        """
        deadline = time.monotonic() + timeout
        keys = self.softkeys(state)
        while True:
            entry = keys.get(label)
            if entry and entry[1]:
                break
            if time.monotonic() > deadline:
                if not entry:
                    raise TargetError(
                        f"esp32: no softkey {label!r}; have {sorted(keys)}",
                    )
                raise TargetError(f"esp32: softkey {label!r} is disabled")
            time.sleep(self.POLL_S)
            keys = self.softkeys()
        _, enabled, pt = entry
        if pt is None:
            raise TargetError(f"esp32: softkey {label!r} has no geometry")
        return self.tap(*pt)

    def refresh_softkeys(self):
        """Forces the softkey row to be rebuilt (Shift on, Shift off).

        The Record tab's row can read disabled after a visit although the
        page is ready (see the Record softkeys concern in
        docs/voice-preset-roadmap.md); pressing Shift twice rebuilds it.
        """
        self.key("SHIFT")
        self.wait_state(shift="1")
        self.key("SHIFT")
        return self.wait_state(shift="0")

    def discard_take(self, timeout=10.0):
        """Returns the recorder to idle: stop an armed or running capture,
        discard a held take.

        An armed recorder, or a held take that owns its Sample, makes the
        Daisy refuse Pool commands and sample unloads as busy; a test that
        died between Arm and Save would otherwise strand every later one.
        Returns True when something had to be undone.
        """
        did = False
        for _ in range(6):
            self.open_mode("Sample", "Record")
            st = self.wait_state(timeout=timeout, recready="1")
            state = st["recstate"]
            if state == "0" and st.get("recsample", "0") == "0":
                return did
            did = True
            st = self.refresh_softkeys()
            if state in ("1", "2"):
                self.softkey("Stop", st)
            elif state == "4":
                self.softkey("Discard", st)
            time.sleep(1.0)
        raise TargetError("esp32: the recorder did not return to idle")

    def pools_empty(self, timeout=4.0):
        """True once the Voice and Preset Pool views both read zero sounds."""
        try:
            self.open_mode("Voice", "Voices")
            self.wait_state(timeout=timeout, poolready=1, poolcount=0)
            self.open_mode("Preset", "Presets")
            self.wait_state(timeout=timeout, presetready=1, presetcount=0)
        except TargetError:
            return False
        return True

    # Cumulative inter-MCU receive health since the ESP32 booted (LINK verb):
    # `fifoovf` is UART hardware-FIFO overflows, bytes the driver never saw.
    def link_stats(self):
        return {k: int(v) for k, v in self.cmd("LINK").items()}

    def drop_next(self, msg_type, count=1):
        """Discards the next `count` received frames of `msg_type` (debug
        fault injection): a lost reply. count 0 cancels."""
        return int(self.cmd("LINK", "DROP", msg_type, count)["armed"])

    def open_voice_browser(self, slot=128):
        """Voice > Voices > Import... > From file...: the Voice file browser.

        Voice files are imported into a Voice Pool slot from the Voices tab
        (the sample browser has no Voice-file import). `slot` must be an
        empty Pool slot, 1..128; Import is only offered on an empty one. This
        browser's Load fills that slot - it does not ask for a Track - so
        callers that used to bind the loaded Voice straight to a Track also
        assign a Preset afterwards.
        """
        self.open_mode("Voice", "Voices")
        self.wait_state(poolready=1)
        self.page("FOCUS", slot)
        self.wait_state(poolfocus=slot)
        self.softkey("Import...")
        self.wait_state(sk3="From_file...")
        self.softkey("From file...")
        return self.wait_state(page="Voice_Browser")

    def import_voice(self, path, slot=128, timeout=60.0):
        """Imports the Voice file `path` into empty Voice Pool `slot`.

        Voice > Voices > Import... > From file..., then the browser's
        "Import to slot <slot>" key once the probe has read the file's
        samples. Returns the STATE once the import has committed. The
        Voice is unassigned: see assign_voice().
        """
        self.open_voice_browser(slot)
        folder, name = os.path.split(path)
        time.sleep(1.0)  # let the listing the browser opens with settle
        self.page("DIR", folder or "/")
        self.wait_state(
            timeout=8.0,
            dir=(folder or "/").replace(" ", "_"),
            entries=lambda n: int(n) > 0,
        )
        self.select_file(name)
        label = f"Import to slot {slot}"
        # The browser asks the probe again if its reply is lost, so the key
        # enables on its own; there is no stepping off the file to retry.
        self.wait_state(
            timeout=min(timeout, 15.0),
            sel=name.replace(" ", "_"),
            sk2=label.replace(" ", "_"),
            sk2en="1",
        )
        self.softkey(label)

        def finished(status):
            return status.startswith("Imported_into_slot") or "ailed" in status

        return self.wait_state(timeout=timeout, status=finished)

    def assign_voice(self, slot, track):
        """Voice > Voices: Assign... the Voice in `slot` to Track `track`.

        Makes (or rewrites) the Track's one-ref bridge Preset, so the Track
        then reads instrument:<Voice name>. `track` is 0-based.
        """
        self.open_mode("Voice", "Voices")
        self.wait_state(poolready=1)
        self.page("FOCUS", slot)
        self.wait_state(poolfocus=slot)
        deadline = time.monotonic() + 15.0
        while "Assign..." not in self.softkeys():  # the page reads its Pool
            if time.monotonic() > deadline:
                raise TargetError(f"esp32: Voice slot {slot} has no Assign")
            time.sleep(0.2)
        self.softkey("Assign...")
        self.wait_state(sk0="Cancel")
        self.page_retry("TRACK", track + 1)
        deadline = time.monotonic() + 10.0
        while True:  # "Assign to Tn" / "Replace on Tn" once the Track is read
            keys = self.softkeys()
            suffix = f" T{track + 1}"
            hit = [
                k
                for k, (_, en, _) in keys.items()
                if en and k.endswith(suffix) and k[:2] in ("As", "Re")
            ]
            if hit:
                return self.softkey(hit[0])
            if time.monotonic() > deadline:
                raise TargetError(f"esp32: no Assign key for Track {track}")
            time.sleep(0.1)


class Daisy(Target):
    # The Esp32 target, set by conftest when both boards are present. The
    # Daisy console does not print a Voice's Pool slot and boot-scoped id
    # (Voice editor messages address a Voice by both); the ESP32's VOICE
    # verb reads them from its Track-binding cache.
    peer = None
    # STATE's `underruns` and `dropped` count since boot, so one test that
    # drops a console line would fail every later `dropped=0`. A wait for 0
    # means "none since this test began": conftest records the baseline.
    baseline = None

    def __init__(self, run_log=None):
        super().__init__("daisy", run_log)
        self.baseline = {}

    def mark_baseline(self):
        state = self.state()
        self.baseline = {k: state[k] for k in ("dropped", "underruns")}

    def wait_state(self, timeout=5.0, **conds):
        for key, base in self.baseline.items():
            if key in conds and str(conds[key]) == "0":
                conds[key] = base
        return super().wait_state(timeout, **conds)

    def voice_address(self, track, timeout=5.0):
        """(Voice Pool slot, boot-scoped id) of the Voice Track `track` plays.

        Every Voice editor message (protocol 24) names its Voice this way
        instead of a Track. Asks the ESP32 for a fresh binding and waits
        for two consecutive identical answers, so a rebind that happened a
        moment ago is not read stale.
        """
        if self.peer is None:
            raise TargetError("daisy: voice_address needs the esp32 target")
        deadline = time.monotonic() + timeout
        last = None
        while time.monotonic() < deadline:
            try:
                self.peer.cmd("TRACK", track)
                time.sleep(0.15)
                got = self.peer.cmd("VOICE", track)
            except TargetError:
                continue
            addr = (int(got["vslot"]), int(got["vid"]))
            if addr[1] and addr == last:
                return addr
            last = addr
        raise TargetError(f"daisy: Track {track} has no Voice ({last})")

    def tracks(self):
        st = self.cmd("TRACKS")
        return {int(k[1:]): v for k, v in st.items() if k.startswith("t")}

    def routing(self):
        """Each Track's midi_in: {track: 0 Omni | 1..16 that MIDI channel |
        255 Off}. Its own verb because TRACKS plus routing overran the
        console's 256-byte reply line."""
        st = self.cmd("ROUTING")
        return {int(k[1:]): int(v) for k, v in st.items() if k.startswith("m")}

    def samples(self):
        st = self.cmd("SAMPLES")
        ids = st.get("ids", "-")
        return [] if ids == "-" else [int(v) for v in ids.split(",")]

    def note(self, track, note, vel=100, on=True):
        """A Track-addressed note: what the Play grid and sequencer send."""
        state = "ON" if on else "OFF"
        return self.cmd("NOTE", track, note, vel, state, "TRACK")

    def midi_note(self, channel, note, vel=100, on=True):
        """A note on MIDI `channel` (1..16, as displayed) sent the way the
        MIDI task forwards a cable event - the backend routes it to every
        Track whose midi_in matches."""
        state = "ON" if on else "OFF"
        return self.cmd("NOTE", channel, note, vel, state, "MIDI")

    MSG_SAMPLE_EDIT_SET = 0x3C
    SAMPLE_EDIT_BODY = 27  # SampleEditMessage before its backend_session

    def session(self):
        """The Daisy boot nonce (hex string read off the ESP32's heartbeat)."""
        if self.peer is None:
            raise TargetError("daisy: the boot nonce needs the esp32 target")
        return int(self.peer.cmd("SESSION")["boot"], 16)

    def msg(self, msg_type, payload=b"", *, timeout=3.0):
        # The Daisy drops a resident sample edit that does not carry its
        # boot nonce (backend_session, 8 bytes after the edit body); the
        # tests pack the body only, so the nonce is appended here.
        if (
            msg_type == self.MSG_SAMPLE_EDIT_SET
            and len(payload) == self.SAMPLE_EDIT_BODY
        ):
            payload += struct.pack("<Q", self.session())
        hex_payload = payload.hex() if payload else ""
        return self.cmd("MSG", f"{msg_type:02x}", hex_payload, timeout=timeout)

    # Wire messages the tests use for set-up and clean-up (protocol.h).
    MSG_SAMPLE_LOAD = 0x04
    MSG_SAMPLE_SELECT = 0x45
    MSG_SAMPLE_UNLOAD = 0x46
    MSG_TRACK_OP = 0x63

    # TrackOp / TrackMidiIn (protocol.h)
    TRACK_OP_SET_MIDI_IN = 0x01
    MIDI_IN_OMNI = 0
    MIDI_IN_OFF = 0xFF

    def set_midi_in(self, track, midi_in):
        """MSG_TRACK_OP SET_MIDI_IN. `midi_in` is MIDI_IN_OMNI, 1..16 as
        displayed, or MIDI_IN_OFF."""
        op = self.TRACK_OP_SET_MIDI_IN
        payload = struct.pack("<BBH", op, track, midi_in)
        return self.msg(self.MSG_TRACK_OP, payload)

    def reset_routing(self):
        """Back to the default of one channel per Track (Track 1 -> MIDI 1)."""
        for t in range(16):
            self.set_midi_in(t, t + 1)

    # MSG_PROJECT_OP (protocol.h): PROJECT_CLEAR_SOUNDS empties both Pools and
    # unbinds every Track (Stage 8a); the flag confirms losing unsaved sounds.
    MSG_PROJECT_OP = 0x4E
    PROJECT_CLEAR_SOUNDS = 5
    PROJECT_DISCARD_CHANGES = 1
    # Seeded from the clock like next_request(): the Daisy drops a Project op
    # whose id equals the last one it finished, and a fixed seed would repeat
    # it in every fresh pytest process.
    _clear_base = 0x5A000000 + int(time.time()) % 0xF0000 * 16
    _clear_ids = iter(range(_clear_base, 0x5AFFFFFF))

    def clear_all_sounds(self, discard=True):
        """Sends PROJECT_CLEAR_SOUNDS; returns its request id.

        The Daisy runs it synchronously and replies with MSG_PROJECT_STATUS
        on the link (the ESP32 reads it on System -> Projects:
        `projecterror`, `projectop`). With discard=False an unsaved sound
        set is refused with PROJECT_UNSAVED and nothing changes.
        """
        request_id = next(self._clear_ids)
        flags = self.PROJECT_DISCARD_CHANGES if discard else 0
        payload = struct.pack(
            "<IBB2s24s",
            request_id,
            self.PROJECT_CLEAR_SOUNDS,
            flags,
            b"",
            b"",
        )
        self.msg(self.MSG_PROJECT_OP, payload)
        return request_id

    def load_sample(self, sample_id, path, *, timeout=3.0):
        """MSG_SAMPLE_LOAD: request a resident load without the browser.

        sample_id is the request correlation value; discover the allocated
        Pool ID with samples(). Size/rate/channel/depth hints may be zero.
        Large synchronous loads need an explicit longer ACK timeout.
        """
        name = path.encode()
        if len(name) >= 256:
            raise ValueError("sample path exceeds protocol BROWSE_PATH_MAX")
        payload = struct.pack("<HIHBB256s", sample_id, 0, 0, 0, 0, name)
        return self.msg(self.MSG_SAMPLE_LOAD, payload, timeout=timeout)

    def bind_track(self, track, sample_id, root_note=60):
        """MSG_SAMPLE_SELECT: bind a resident sample to a Track.

        A Track plays a Preset (voice/Preset roadmap Stage 6a): the Daisy
        makes a Quick Voice and a one-ref Preset for the sample, and the
        TRACKS readback reports that Preset's name.
        """
        payload = struct.pack("<HBB", sample_id, track, 0)
        return self.msg(self.MSG_SAMPLE_SELECT, payload)

    def unbind_track(self, track):
        """MSG_SAMPLE_SELECT with sample_id 0 empties a sample-bound Track."""
        payload = struct.pack("<HBB", 0, track, 0)
        return self.msg(self.MSG_SAMPLE_SELECT, payload)

    # VoiceOpCode values (protocol.h) that name a Voice (Pool slot, id and
    # expected revision) rather than a Track.
    VOICE_OP_SET_MOD_SLOT = 3
    VOICE_OP_SAVE = 5
    VOICE_OP_SET_NAME = 6
    VOICE_OP_SET_PAD_SAMPLE = 7
    VOICE_OP_GET_PAD_MAP = 8
    VOICE_OP_SET_TAGS = 10
    VOICE_OP_SET_MAP_MODE = 11
    VOICE_ADDRESSED = {3, 5, 6, 7, 8, 10, 11}

    def voice_op(
        self,
        request,
        op,
        track=0,
        path="",
        flags=0,
        reserved=0,
        mod=(0, 0, 0, 0, 0, 0),
        pad_index=0,
        pad_choke=0,
        pad_sample=0,
        tags=0,
        revision=None,
    ):
        """MSG_VOICE_OP (protocol 24).

        Load / New / probe ops name a Track; Save, Name, Pad sample, Tags,
        Mod slot and Map mode name the Voice that Track plays (slot, id and
        its current revision, read here unless `revision` is given).
        `mod` is (index, source, dest, depth, curve, flags).
        """
        slot, voice_id, rev = track, 0, 0
        if op in self.VOICE_ADDRESSED:
            slot, voice_id = self.voice_address(track)
            rev = (
                int(self.cmd("OSC", track)["revision"])
                if revision is None
                else revision
            )
        return self.msg(
            0x60,
            struct.pack(
                "<IBBBB256sBBBhBBBBHBII",
                request,
                slot,
                op,
                flags,
                reserved,
                path.encode(),
                *mod,
                pad_index,
                pad_choke,
                pad_sample,
                tags,
                rev,
                voice_id,
            ),
        )

    PROJECT_LOAD = 2
    PROJECT_NEW = 3
    MSG_SEQ_FILE_OP = 0x5A
    SEQ_FILE_LOAD = 2

    def project_load(self, name, discard=True):
        """Sends PROJECT_LOAD for `name`; returns its request id.

        The Load list only offers files that exist, so a missing-file
        refusal is exercised by sending the op straight to the Daisy.
        The ESP32's Projects page reads the outcome (`projecterror`).
        """
        request_id = next(self._clear_ids)
        flags = self.PROJECT_DISCARD_CHANGES if discard else 0
        payload = struct.pack(
            "<IBB2s24s",
            request_id,
            self.PROJECT_LOAD,
            flags,
            b"",
            name.encode(),
        )
        self.msg(self.MSG_PROJECT_OP, payload)
        return request_id

    def seq_file_load(self, name):
        """Sends a pattern-file Load for `name`; returns its request id."""
        request_id = next(self._clear_ids)
        payload = struct.pack(
            "<IB3s24s",
            request_id,
            self.SEQ_FILE_LOAD,
            b"",
            name.encode(),
        )
        self.msg(self.MSG_SEQ_FILE_OP, payload)
        return request_id

    def project_new(self, discard=True):
        """Sends PROJECT_NEW (sounds kept); returns its request id."""
        request_id = next(self._clear_ids)
        flags = self.PROJECT_DISCARD_CHANGES if discard else 0
        payload = struct.pack(
            "<IBB2s24s",
            request_id,
            self.PROJECT_NEW,
            flags,
            b"",
            b"",
        )
        self.msg(self.MSG_PROJECT_OP, payload)
        return request_id

    # Seeded from the clock: the Daisy drops a Voice-op id it already
    # finished, and every pytest process would otherwise start at the same one.
    _next_request = 0x40000000 + int(time.time()) % 0x1000000 * 16

    def next_request(self):
        """A fresh request id for console-sent Voice ops."""
        Daisy._next_request += 1
        return Daisy._next_request

    def all_notes_off(self):
        """ALLOFF: releases every live key a dead test left pressed.

        The Daisy matches an off to the OLDEST unreleased press of the same
        (Track or channel, pitch), so one press nobody released makes every
        later off free the dead voice and leave the live one sounding.
        Returns how many presses it balanced.
        """
        return int(self.cmd("ALLOFF")["released"])

    MSG_MIX_OP = 0x78
    MIX_SET_GAIN, MIX_SET_PAN, MIX_SET_MUTE = 1, 2, 3
    MIX_SET_MUTE_MASK, MIX_SET_SOLO_MASK = 5, 8

    def reset_mixer(self):
        """Every Track back to 0 dB, centred, unmuted, no Solo.

        Project New and Clear all sounds leave the mixer alone, so a test that
        moved a Track's pan or gain would otherwise colour every later one
        (a left-panned Track reads silent on the right meter). One console
        verb applies the same MSG_MIX_OP values the harness used to send one
        at a time (50 round trips, about a second).
        """
        self.cmd("MIXRESET")

    def sounds(self):
        """Occupied Voice and Preset slots and whether the recorder is busy."""
        return {k: int(v) for k, v in self.cmd("SOUNDS").items()}

    def unload_sample(self, sample_id):
        return self.msg(self.MSG_SAMPLE_UNLOAD, struct.pack("<H", sample_id))

    def reset_samples(self):
        """Unassign sample-bound Tracks and request unload of unowned Samples.

        A Voice (a Track binding makes a Quick Voice) keeps its Samples
        resident. Use reset_sounds() to empty the Voice and Preset Pools
        first when a fixture needs every Sample gone.
        """
        for t, state in self.tracks().items():
            if state.startswith("sample:"):
                self.unbind_track(t)
        for sid in self.samples():
            self.unload_sample(sid)


def reset_sounds(esp32, daisy, timeout=10.0):
    """Starts a test from an empty sound set and an empty Sample Pool.

    Binding a sample to a Track makes a Quick Voice and a one-ref bridge
    Preset that own the sample, and Project New keeps the sounds, so
    Daisy.reset_samples() alone can no longer unload anything a previous
    test bound. One confirmed PROJECT_CLEAR_SOUNDS empties every Preset and
    Voice slot and unbinds every Track; the samples stay resident until they
    are unloaded here. State is read from the Daisy console (SOUNDS, TRACKS):
    the UI round trips this used to make cost about 1.5 s per call.
    """
    if daisy.sounds()["recbusy"]:
        # An armed recorder or a held take keeps the pools busy; only the
        # Record page's own softkeys put it back to idle.
        esp32.discard_take(timeout)
    daisy.all_notes_off()
    deadline = time.monotonic() + max(timeout, 30.0)
    while True:
        # The Daisy refuses while a load or card job owns the pools; a
        # dying test can leave one running, so ask again until it takes.
        try:
            daisy.clear_all_sounds(discard=True)
        except TargetError:
            pass
        sounds = daisy.sounds()
        if (
            sounds["voices"] == 0
            and sounds["presets"] == 0
            and all(state == "empty" for state in daisy.tracks().values())
        ):
            break
        if time.monotonic() > deadline:
            raise TargetError(f"daisy: the sound set did not clear: {sounds}")
        time.sleep(0.2)
    esp32.perform()
    daisy.reset_mixer()
    daisy.reset_samples()
    deadline = time.monotonic() + max(timeout, 30.0)
    while daisy.samples():
        if time.monotonic() > deadline:
            raise TargetError(
                f"daisy: samples still resident: {daisy.samples()}",
            )
        for sid in daisy.samples():
            daisy.unload_sample(sid)
        time.sleep(0.2)


def _parse_kv(body):
    out = {}
    for tok in body.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
        else:
            out[tok] = ""
    return out
