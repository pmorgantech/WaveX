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

    def jump(self, group):
        """Panel jump key to a root group; waits for the stack to follow."""
        self.key(group.upper())
        return self.wait_state(root=group.capitalize(), depth="2")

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
        return self.cmd("HOME")

    def track(self, n):
        return self.cmd("TRACK", n)

    def page(self, *args):
        return self.cmd("PAGE", *args)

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

    # The root screen and its hubs, mirroring ui_mode_hubs.cpp (Voice/Preset
    # roadmap Stage 7b): card labels in reading order, which the encoder walks.
    ROOT_CARDS = ["Browse", "Edit", "Play", "Settings", "Diagnostics"]
    HUBS = {
        "Browse": (
            "Browse_hub",
            ["Presets", "Voices", "Samples", "Patterns", "Songs"]
            + ["Projects", "Banks"],
        ),
        "Edit": (
            "Edit_hub",
            ["Preset", "Voice", "Sample", "Pattern", "Track"],
        ),
        "Play": ("Play_hub", ["Play", "Mixer", "Scenes"]),
    }

    def _choose_card(self, page, cards, card):
        """On a menu page, walks the highlight to `card` and activates it."""
        if card not in cards:
            raise TargetError(f"unknown card {card!r} on {page}")
        st = self.wait_state(page=page)
        delta = cards.index(card) - int(st.get("selidx", "0"))
        if delta:
            self.enc(delta)
            self.wait_state(sel=card)
        self.key("SELECT")

    def open_root_card(self, card):
        """Home, then one of the root's cards (a mode, Settings, ...)."""
        self.home()
        self._choose_card("Main_Menu", self.ROOT_CARDS, card)

    def open_hub(self, mode):
        """Home, then the Browse / Edit / Play hub; returns its STATE."""
        self.open_root_card(mode)
        page, _ = self.HUBS[mode]
        return self.wait_state(page=page, depth="2")

    def open_hub_card(self, mode, card):
        """Root > mode hub > card, as the encoder and Select would.

        An Edit card whose cursor object is empty is disabled with a reason
        and Select does nothing: STATE then keeps page=Edit_hub with
        selblocked=1, which is what a caller waiting for the page sees.
        """
        self.open_hub(mode)
        page, cards = self.HUBS[mode]
        self._choose_card(page, cards, card)
        return self.state()

    # Pages reached the way a user reaches them from a cold root. Voice and
    # Sample use their panel jump keys: Edit > Voice needs a current Voice, and
    # the SAMPLE key opens the whole Sample group (Manage / Browse / Edit /
    # Record), which the Browse hub's Samples card deliberately does not.
    _MENU_ROUTES = {
        "Project": ("hub", "Edit", "Track", "Track_setup"),
        "Mixer": ("hub", "Play", "Mixer", "Mixer"),
        "Play": ("hub", "Play", "Play", "Play"),
        "Sequencer": ("hub", "Edit", "Pattern", "Sequencer"),
        "Voice": ("jump", "VOICE", None, "Voice"),
        "Sample": ("jump", "SAMPLE", None, "Sample"),
        "Settings": ("root", "Settings", None, "Settings"),
        "Diagnostics": ("root", "Diagnostics", None, "Diagnostics"),
    }

    def open_menu(self, item):
        """Opens a page by its old main-menu name, via the new navigation.

        "Project" is now Track setup (Edit > Track); Level/Pan/Mute moved to
        "Mixer" (Play > Mixer). The other names keep their pages.
        """
        route = self._MENU_ROUTES.get(item)
        if route is None:
            raise TargetError(f"unknown menu item {item!r}")
        kind, first, card, page = route
        if kind == "hub":
            self.open_hub_card(first, card)
            st = self.wait_state(page=page, depth="3")
        elif kind == "root":
            self.open_root_card(first)
            st = self.wait_state(page=page, depth="2")
        else:
            self.home()
            self.wait_state(page="Main_Menu")
            self.key(first)
            st = self.wait_state(page=page, depth="2")
        if item in ("Sample", "Settings"):
            st = self.wait_state(
                page=item, tab=lambda tab: tab != "-", sk0="Back", sk0en="1"
            )
        return st

    def open_voice_browser(self, slot=128):
        """Browse > Voices > Import... > From file...: the Voice file browser.

        Voice files are imported into a Voice Pool slot from the Voices page
        (the Voice editor no longer has a Browse button). `slot` must be an
        empty Pool slot, 1..128; Import is only offered on an empty one. This
        browser's Load fills that slot - it no longer asks for a Track - so
        callers that used to bind the loaded Voice straight to a Track now
        also assign a Preset afterwards.
        """
        self.open_hub_card("Browse", "Voices")
        self.wait_state(page="Voices", depth="3", poolready=1)
        self.page("FOCUS", slot)
        self.wait_state(poolfocus=slot)
        self.softkey("Import...")
        self.wait_state(sk3="From_file...")
        self.softkey("From file...")
        return self.wait_state(page="Voice_Browser")


class Daisy(Target):
    def __init__(self, run_log=None):
        super().__init__("daisy", run_log)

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

    def msg(self, msg_type, payload=b"", *, timeout=3.0):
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

    def unload_sample(self, sample_id):
        return self.msg(self.MSG_SAMPLE_UNLOAD, struct.pack("<H", sample_id))

    def reset_samples(self):
        """Unassign sample-bound Tracks and request unload of unowned Samples.

        Working Instruments retain dependencies after unassign. Use Project New
        first when a bench fixture needs to clear all Instrument ownership.
        """
        for t, state in self.tracks().items():
            if state.startswith("sample:"):
                self.unbind_track(t)
        for sid in self.samples():
            self.unload_sample(sid)


def _parse_kv(body):
    out = {}
    for tok in body.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
        else:
            out[tok] = ""
    return out
