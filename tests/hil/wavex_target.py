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
                time.sleep(0.02)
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
            time.sleep(0.1)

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
        if tab is None or spaced:
            self.cmd("MODE", mode)
        else:
            self.cmd("MODE", mode, tab)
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
        """Select an entry as directory pages arrive; never resend Load."""
        deadline = time.monotonic() + timeout
        while True:
            try:
                return self.page("SEL", name)
            except TargetError as error:
                if (
                    not str(error).endswith("ERR noentry")
                    or time.monotonic() >= deadline
                ):
                    raise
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

    def softkey(self, label, state=None):
        """Taps the softkey with `label` through the real touch path."""
        keys = self.softkeys(state)
        if label not in keys:
            raise TargetError(
                f"esp32: no softkey {label!r}; have {sorted(keys)}",
            )
        _, enabled, pt = keys[label]
        if not enabled:
            raise TargetError(f"esp32: softkey {label!r} is disabled")
        if pt is None:
            raise TargetError(f"esp32: softkey {label!r} has no geometry")
        return self.tap(*pt)

    def clear_pool(self, mode, tab, prefix, timeout=10.0):
        """Removes every sound from one Pool page through the real UI.

        `prefix` is the page's STATE key prefix: "preset" (Preset > Presets)
        or "pool" (Voice > Voices). No wire op can do this from the Daisy
        console: Remove is identity-checked against a Pool page that only
        the frontend reads. Returns how many entries were removed.
        """
        self.open_mode(mode, tab)
        st = self.wait_state(timeout=timeout, **{f"{prefix}ready": 1})
        # The page keeps its mode across tab visits; a test that died in
        # Assign / Remove must not strand the next one.
        if st["shift"] == "1":
            self.key("SHIFT")
            st = self.wait_state(timeout=timeout, shift="0")
        if st[f"{prefix}mode"] != "0" and "Cancel" in self.softkeys(st):
            self.softkey("Cancel", st)
            st = self.wait_state(timeout=timeout, **{f"{prefix}mode": 0})
        left = int(st[f"{prefix}count"])
        removed = 0
        for slot in range(1, 129):
            if not left:
                break
            self.page("FOCUS", slot)
            st = self.wait_state(
                timeout=timeout,
                **{f"{prefix}ready": 1, f"{prefix}focus": slot},
            )
            # An occupied slot offers Assign...; an empty one Import... or
            # New... (a Quick Voice's name can read back empty).
            if st.get("sk1") != "Assign...":
                continue
            # The Daisy refuses a Remove while a load / card job owns the
            # pools ("busy"); a dying test can leave one running, so retry.
            for attempt in range(8):
                self.key("SHIFT")
                self.softkey("Remove...", self.wait_state(shift="1"))
                self.wait_state(timeout=timeout, sk5="Remove")
                self.softkey("Remove")
                try:
                    self.wait_state(
                        timeout=4.0,
                        **{f"{prefix}ready": 1, f"{prefix}count": left - 1},
                    )
                    break
                except TargetError:
                    if attempt == 7:
                        raise
                    time.sleep(3.0)
                    self.page("FOCUS", slot)
                    self.wait_state(
                        timeout=timeout,
                        **{f"{prefix}ready": 1, f"{prefix}focus": slot},
                    )
            left -= 1
            removed += 1
        return removed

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

    def clear_sounds(self, timeout=10.0):
        """Empties the sound set: every Preset, then every Voice.

        Presets first - a Voice a Preset references cannot go while it is
        referenced. Tracks that played a removed Preset become empty.
        """
        self.discard_take(timeout)
        self.clear_pool("Preset", "Presets", "preset", timeout)
        self.clear_pool("Voice", "Voices", "pool", timeout)
        self.perform()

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


class Daisy(Target):
    # The Esp32 target, set by conftest when both boards are present. The
    # Daisy console does not print a Voice's Pool slot and boot-scoped id
    # (Voice editor messages address a Voice by both); the ESP32's VOICE
    # verb reads them from its Track-binding cache.
    peer = None

    def __init__(self, run_log=None):
        super().__init__("daisy", run_log)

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
    test bound. Empty every Preset and Voice slot first, then unload.
    """
    esp32.clear_sounds(timeout)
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
