#!/usr/bin/env python3
"""Measure a full eight-channel mix on a QSPI profiling image.

Replaces the bench session and writes uniquely named pattern save copies.
Source WAVs are untouched. Run with the existing serial loggers active.
This is digital-path/callback evidence, not analog or listening verification.
"""

import argparse
import hashlib
import itertools
import json
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/hil"))
from test_oscillators import _wait_new  # noqa: E402
from test_pattern_files import _back as pattern_back  # noqa: E402
from test_pattern_files import _files as pattern_files  # noqa: E402
from test_pattern_files import _load as pattern_load  # noqa: E402
from test_project_files import _confirmed as project_confirmed  # noqa: E402
from test_project_files import _files as project_files  # noqa: E402
from wavex_target import Daisy, Esp32  # noqa: E402

REQUESTS = itertools.count(int(time.time() * 1000) & 0x7FFFFFFF)
ROUTES = [(4, 1), (6, 6), (17, 6), (16, 4), (3, 1), (1, 2), (7, 3), (17, 5)]


def send(daisy, kind, fmt, *values):
    return daisy.msg(kind, struct.pack(fmt, *values))


def accepted(state, request):
    assert state["completed"] == str(request), state
    assert state["error"] == "0", state


def arp_performance(esp, enabled):
    esp.home()
    esp.track(0)
    esp.open_mode("Play", "Arp")
    esp.wait_state(arpready=1, arppending=0)
    expected = {}
    for field, value, key in (
        (1, 0, "arpmode"),
        (2, 0, "arpdivision"),
        (3, 2, "arpoctaves"),
        (4, 75, "arpgate"),
        (5, 1, "arplatch"),
        (6, 0, "arpvelocity"),
        (7, 100, "arpfixed"),
        (0, int(enabled), "arpenabled"),
    ):
        esp.page("ARP", field, value)
        expected[key] = value
        esp.wait_state(arpready=1, arppending=0, arperror=0, **expected)
    state = esp.wait_state(arpready=1, arppending=0, arperror=0, **expected)
    esp.home()
    return state


def render_capture(esp, sample_id, operation):
    from test_sample_process import open_process

    open_process(esp, sample_id)
    esp.page("PROCESS", operation)
    deadline = time.monotonic() + 180
    while True:
        state = esp.state()
        # The page retains the previous result until the new operation's
        # first snapshot. Only a completed operation owns its final error.
        published = int(state["processsample"]) != sample_id
        if state["processbusy"] == "0":
            assert state["processerror"] == "0", state
            if published:
                break
        assert time.monotonic() < deadline, state
        time.sleep(0.1)
    assert state["processerror"] == "0", state
    assert state["processundo"] == "1", state
    return state


def prepare_capture(esp, sample_id, operation):
    state = render_capture(esp, sample_id, operation)
    result = int(state["processsample"])
    esp.page("SAVE", "DWT Capture " + time.strftime("%m%d %H%M%S"))
    esp.wait_state(timeout=60, processbusy=0, processdirty=0, processerror=0)
    esp.home()
    return result


def track_mode(args, track):
    """--playback, or Held (1) past --clocked-tracks."""
    limit = args.clocked_tracks
    return args.playback if limit is None or track < limit else 1


def playback(daisy, track, mode):
    state = daisy.cmd("OSC", track)
    voice, voice_id = daisy.voice_address(track)
    request = next(REQUESTS)
    send(
        daisy,
        0x6A,
        "<IIIBBBfbbBB",
        request,
        int(state["revision"]),
        voice_id,
        voice,
        2,
        mode,
        1.0,
        0,
        0,
        1,
        0,
    )
    state = daisy.cmd("OSC", track)
    accepted(state, request)
    return state


def add_layers(daisy, track, sample_id, count):
    for zone in range(1, count):
        state = daisy.cmd("OSC", track)
        voice, voice_id = daisy.voice_address(track)
        request = next(REQUESTS)
        send(
            daisy,
            0x68,
            "<IIIBBBHHBBBBB",
            request,
            int(state["revision"]),
            voice_id,
            voice,
            zone,
            2,
            0,
            sample_id,
            0,
            127,
            1,
            127,
            60,
        )
        deadline = time.monotonic() + 10
        while True:
            state = daisy.cmd("OSC", track)
            if state["completed"] == str(request) and state["busy"] == "0":
                accepted(state, request)
                assert state["zones"] == str(zone + 1), state
                break
            assert time.monotonic() < deadline, state
            time.sleep(0.05)


# Oscillator coarse tune for every SET (--coarse): raises the played
# pitch so variable-clock playback modes reach their highest clock.
COARSE = 0


def osc(daisy, track, mono, op=1):
    state = daisy.cmd("OSC", track)
    voice, voice_id = daisy.voice_address(track)
    request = next(REQUESTS)
    send(
        daisy,
        0x6A,
        "<IIIBBBfbbBB",
        request,
        int(state["revision"]),
        voice_id,
        voice,
        op,
        0,
        1.0,
        COARSE,
        0,
        1,
        int(mono),
    )
    state = daisy.cmd("OSC", track)
    accepted(state, request)
    return state


def filter_edit(daisy, track, topology, high):
    state = daisy.cmd("EDIT", track)
    voice, voice_id = daisy.voice_address(track)
    request = next(REQUESTS)
    send(
        daisy,
        0x80,
        "<IIIBBBBffffBBBBf",
        request,
        int(state["revision"]),
        voice_id,
        voice,
        5,
        3 if high else 1,
        topology,
        10000.0 if high else 2000.0,
        0.68,
        1.0,
        0.5,
        1,
        0,
        0,
        0,
        1.0,
    )
    state = daisy.cmd("EDIT", track)
    accepted(state, request)
    return state


def configure(daisy, track, mono, topology, lfo_pitch_follow=False):
    states = {"osc": [], "env": [], "lfo": [], "routes": []}
    voice, voice_id = daisy.voice_address(track)
    states["osc"].append(osc(daisy, track, mono))
    states["filter"] = filter_edit(daisy, track, topology, False)
    send(daisy, 0x78, "<BBH", 1, track, 4200)  # -18 dB per Track.
    send(daisy, 0x78, "<BBH", 2, track, 32768)
    for index in (1, 2):
        state = daisy.cmd("ENV", track, index)
        request = next(REQUESTS)
        send(
            daisy,
            0x6C,
            "<IIIBBBffffBBhBB",
            request,
            int(state["revision"]),
            voice_id,
            voice,
            index,
            1,
            0.031,
            0.17,
            0.6,
            0.3,
            0,
            0,
            0,
            0,
            0,
        )
        state = daisy.cmd("ENV", track, index)
        accepted(state, request)
        states["env"].append(state)
    for index in (0, 1):
        state = daisy.cmd("LFO", track, index)
        request = next(REQUESTS)
        send(
            daisy,
            0x6E,
            "<IIIBBBBBBBfff",
            request,
            int(state["revision"]),
            voice_id,
            voice,
            index,
            1,
            0,
            0,
            1,
            int(lfo_pitch_follow),
            20.0,
            0.001,
            0.003,
        )
        state = daisy.cmd("LFO", track, index)
        accepted(state, request)
        assert int(state["follow"]) == int(lfo_pitch_follow), state
        states["lfo"].append(state)
    for slot, (source, destination) in enumerate(ROUTES):
        state = daisy.cmd("MOD", track, slot)
        request = next(REQUESTS)
        send(
            daisy,
            0x6C,
            "<IIIBBBffffBBhBB",
            request,
            int(state["revision"]),
            voice_id,
            voice,
            slot,
            2,
            0.0,
            0.0,
            0.0,
            0.0,
            source,
            destination,
            8000,
            1 + slot % 2,
            0,
        )
        state = daisy.cmd("MOD", track, slot)
        accepted(state, request)
        states["routes"].append(state)
    return states


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--stereo",
        type=int,
        choices=range(5),
        required=True,
    )
    parser.add_argument("--seconds", type=float, default=605)
    parser.add_argument(
        "--song-exit-seconds",
        type=float,
        default=0,
        help="Periodically enter a looping Song, then exit through Play",
    )
    parser.add_argument(
        "--pattern-launch-seconds",
        type=float,
        default=0,
        help="Alternate workload Patterns, then edit a stale row",
    )
    parser.add_argument("--prepare-eii", action="store_true")
    parser.add_argument("--prepare-capture", type=int, choices=(6, 10, 11, 12))
    parser.add_argument(
        "--render-under-load",
        type=int,
        choices=(6, 10, 11, 12),
        help="Publish a capture on Track 1 after 75s while playback continues",
    )
    parser.add_argument("--playback", type=int, choices=range(9))
    parser.add_argument(
        "--clocked-tracks",
        type=int,
        help="Apply --playback to the first N Tracks only; the rest use Held "
        "(1). Screens the worst load the EII/DSS-1 voice cap admits.",
    )
    parser.add_argument(
        "--coarse",
        type=int,
        choices=range(-24, 25),
        default=0,
        help="Oscillator coarse tune in semitones on every active Track",
    )
    parser.add_argument("--record-source", type=int, choices=(0, 3))
    parser.add_argument("--arpeggiator", action="store_true")
    parser.add_argument(
        "--lfo-pitch-follow",
        action="store_true",
        help="Reconfigure voice LFO rates as changing notes follow pitch",
    )
    parser.add_argument(
        "--mono-keys",
        action="store_true",
        help="Mono held-key fallback bursts; requires --midi-bursts",
    )
    parser.add_argument(
        "--live-lock-recording",
        action="store_true",
        help="Capture moving Play controls on the armed Track",
    )
    parser.add_argument(
        "--extended-modulation",
        action="store_true",
        help="Exercise oscillator pitch and both LFO rate destinations",
    )
    parser.add_argument("--layers", type=int, choices=(1, 2, 4), default=1)
    parser.add_argument(
        "--midi-expression",
        action="store_true",
        help="Exercise CC1 and channel pressure through ESP32 forwarding",
    )
    parser.add_argument(
        "--midi-bursts",
        action="store_true",
        help="Also inject a simultaneous MIDI-channel hit every control pass",
    )
    parser.add_argument(
        "--burst-tracks",
        type=int,
        choices=range(1, 17),
        help="Simultaneous Tracks, including over-capacity steals",
    )
    parser.add_argument(
        "--cycle-mixes",
        action="store_true",
        help="Cycle all five mixes every 610s, starting with eight Mono",
    )
    parser.add_argument(
        "--mix-seconds",
        type=float,
        default=610,
        help="Mix interval; short diagnostic runs cannot pass the timing gate",
    )
    parser.add_argument(
        "--topology",
        choices=("svf", "ladder"),
        default="ladder",
    )
    parser.add_argument(
        "--melodic",
        action="store_true",
        help="Four-lane chords with overlapping 96-tick gates on every active Track",  # noqa: E501
    )
    parser.add_argument(
        "--crossfade-ms",
        type=int,
        choices=range(21),
        default=0,
    )
    parser.add_argument("--loop-frames", type=int, default=0)
    parser.add_argument("--fade-in-ms", type=int, default=0)
    parser.add_argument("--fade-out-ms", type=int, default=0)
    parser.add_argument("--sample", default="/Drums/Loops/loop15_3.wav.wav")
    parser.add_argument(
        "--sample-per-track",
        action="append",
        default=[],
        metavar="PATH",
        help="Distinct PCM path per active Track; audition uses Track 1",
    )
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument(
        "--commit", required=True, help="Source commit used to build --image"
    )
    args = parser.parse_args()
    global COARSE
    COARSE = args.coarse
    mode_note = "" if args.playback is None else f"; playback {args.playback}"
    if args.clocked_tracks is not None:
        mode_note += f" on {args.clocked_tracks} Tracks, Held on the rest"
    mode_note += f"; coarse {args.coarse:+d}" if args.coarse else ""
    fades = (args.fade_in_ms, args.fade_out_ms)
    if any(value < 0 or value > 65535 for value in fades):
        parser.error("region fades must fit unsigned 16-bit milliseconds")
    if args.loop_frames and args.loop_frames < 256:
        parser.error("--loop-frames must be zero or at least 256")
    if args.melodic and (
        args.mono_keys or args.cycle_mixes or args.stereo not in (0, 4)
    ):
        parser.error("--melodic requires homogeneous channels and Poly policy")
    if args.mono_keys and not args.midi_bursts:
        parser.error("--mono-keys requires --midi-bursts")
    if args.prepare_eii and args.prepare_capture is not None:
        parser.error("choose one preparation recipe")
    if args.seconds <= 0:
        parser.error("--seconds must be positive")
    if args.pattern_launch_seconds < 0:
        parser.error("--pattern-launch-seconds must be nonnegative")
    if args.song_exit_seconds < 0:
        parser.error("--song-exit-seconds must be nonnegative")
    if args.song_exit_seconds and args.cycle_mixes:
        parser.error("Song exits require a fixed channel mix")
    if args.song_exit_seconds and args.pattern_launch_seconds:
        parser.error("Measure Song exits separately from Pattern launches")
    if args.pattern_launch_seconds and args.cycle_mixes:
        parser.error("Pattern launches require a fixed channel mix")
    if args.arpeggiator and args.cycle_mixes:
        parser.error("Arp releases vary voice counts; use a fixed-mix arp run")
    if args.render_under_load is not None and args.seconds <= 90:
        parser.error("--render-under-load needs more than 90 seconds")
    if args.mix_seconds <= 0:
        parser.error("--mix-seconds must be positive")
    if args.cycle_mixes and args.stereo != 0:
        parser.error("--cycle-mixes requires --stereo 0")
    if args.midi_expression:
        ROUTES[0:2] = [(12, 1), (13, 6)]
    if args.extended_modulation:
        ROUTES[0:4] = [(12, 6), (6, 9), (17, 10), (13, 6)]
    has_bursts = args.layers > 1 or args.burst_tracks or args.midi_bursts
    if has_bursts and args.cycle_mixes:
        parser.error("layer/trigger bursts run separately from --cycle-mixes")
    if (args.layers > 1 or args.burst_tracks) and args.stereo not in (0, 4):
        parser.error("layered bursts require homogeneous --stereo 0 or 4")
    stamp = time.strftime("%Y%m%d-%H%M%S")
    stem = ROOT / "logs" / f"stereo-{args.stereo}-{args.topology}-{stamp}"
    mono = 8 - 2 * args.stereo
    voices = mono + args.stereo
    notes_per_track = 4 if args.melodic else 1
    active_tracks = args.burst_tracks or voices // (
        args.layers * notes_per_track
    )  # noqa: E501
    if active_tracks * args.layers * notes_per_track < voices:
        parser.error("burst must fill the channel budget")
    if args.sample_per_track:
        if (
            args.layers != 1
            or args.melodic
            or args.prepare_eii
            or args.prepare_capture is not None
        ):
            parser.error("distinct PCM needs one layer/lane, no preparation")
        if len(args.sample_per_track) != active_tracks:
            parser.error("supply --sample-per-track once per active Track")
        if any(
            not path.startswith("/")
            or any(part in ("", ".", "..") for part in path[1:].split("/"))
            for path in args.sample_per_track
        ):
            parser.error("distinct samples need canonical absolute card paths")
        distinct_paths = {path.casefold() for path in args.sample_per_track}
        if len(distinct_paths) != active_tracks:
            parser.error("--sample-per-track paths must be distinct")
    sample_paths = args.sample_per_track or [args.sample]
    d, e = Daisy(), Esp32()
    d.peer = e  # Resident edits require the current backend boot nonce.
    offset = None
    benchmark_hash = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    data = {
        "source_commit": args.commit,
        "prepare_eii": args.prepare_eii,
        "prepare_capture": args.prepare_capture,
        "render_under_load": args.render_under_load,
        "playback": args.playback,
        "clocked_tracks": args.clocked_tracks,
        "coarse": args.coarse,
        "record_source": args.record_source,
        "arpeggiator": args.arpeggiator,
        "image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest(),
        "benchmark_sha256": benchmark_hash,
        "stereo": args.stereo,
        "mono": mono,
        "voices": voices,
        "channels": 8,
        "layers": args.layers,
        "crossfade_ms": args.crossfade_ms,
        "fade_in_ms": args.fade_in_ms,
        "fade_out_ms": args.fade_out_ms,
        "loop_frames": args.loop_frames,
        "active_tracks": active_tracks,
        "midi_bursts": 0,
        "midi_expression": args.midi_expression,
        "extended_modulation": args.extended_modulation,
        "lfo_pitch_follow": args.lfo_pitch_follow,
        "live_lock_recording": args.live_lock_recording,
        "mono_keys": args.mono_keys,
        "melodic": args.melodic,
        "sequence_lanes": 4 if args.melodic else 1,
        "sequence_gate_ticks": 96,
        "mix_interval_seconds": args.mix_seconds if args.cycle_mixes else None,
        "topology": args.topology,
        "seconds_requested": args.seconds,
        "sample": sample_paths[0],
        "sample_per_track": args.sample_per_track,
        "resident_samples": [],
        "states": [],
        "file_cycles": [],
        "pattern_launch_seconds": args.pattern_launch_seconds,
        "pattern_launches": [],
        "song_exit_seconds": args.song_exit_seconds,
        "song_exits": [],
        "mixes": [],
        "scenario": (
            f"{active_tracks} active Tracks, {args.layers} layers per note; "
            "one oscillator per voice from "
            f"{'distinct' if args.sample_per_track else 'shared'} stereo PCM; "
            "full-drive 24 dB filter; three envelopes; "
            "two sine LFOs (20 Hz base); "
            f"pitch-follow {'on' if args.lfo_pitch_follow else 'off'}; "
            "eight routes per Instrument; "
            "four locks per enabled step; keyboard note-lane sequencer; "
            "looped SD audition; "
            "live filter edits; pattern save/load every 60 seconds" + mode_note
        ),
    }

    def transport(play):
        send(
            d,
            0x50,
            "<BBBBHH",
            int(play),
            0,
            2 if args.live_lock_recording else 0,
            0,
            12000,
            0,
        )

    def pattern_op(op, track=0, step=0, value8=0, value16=0, value_s16=0):
        send(d, 0x51, "<BBBBHh", op, track, step, value8, value16, value_s16)

    def persist():
        if offset is not None:
            with open(d.logfile, "rb") as fh:
                fh.seek(offset)
                stem.with_suffix(".log").write_bytes(fh.read())
        stem.with_suffix(".json").write_text(json.dumps(data, indent=2) + "\n")

    try:
        assert d.probe() and e.probe()
        # Sound replacement preserves Track performance. Begin every run with
        # a new session so a previous latched Arp cannot affect this workload.
        project_files(e)
        project_confirmed(e, "New", 3)
        e.home()
        transport(False)
        send(d, 0x33, "<I", 0)
        for track in range(16):
            d.note(track, 60, on=False)
            d.unbind_track(track)
        d.reset_samples()
        for track in range(16):
            request = next(REQUESTS)
            d.voice_op(request, 9, track=track, path="Channel bench")
            _wait_new(d, track, "Channel bench")
            d.unbind_track(track)
        send(d, 0x78, "<BBH", 5, 0, 0)
        send(d, 0x78, "<BBH", 8, 0, 0)
        e.track(0)
        from test_load_to_track import _load_and_wait, _open_browser

        for path in sample_paths:
            _open_browser(e, path)
            loaded = _load_and_wait(e, timeout=40)
            sample_id = int(loaded["lastid"])
            original = d.cmd("SAMPLE", sample_id)
            if args.prepare_eii or args.prepare_capture is not None:
                # Load adds to the Pool only; Process edits Track 1's sample.
                d.bind_track(0, sample_id)
                sample_id = prepare_capture(
                    e,
                    sample_id,
                    6 if args.prepare_eii else args.prepare_capture,
                )
            meta = d.cmd("SAMPLE", sample_id)
            rate = int(meta["rate"])
            frames = int(meta["frames"])
            region_start = min(rate * 10, max(0, frames - rate))
            region_end = min(region_start + (args.loop_frames or rate), frames)
            assert region_end - region_start >= 256, meta
            if args.loop_frames:
                assert region_end - region_start == args.loop_frames, meta
            send(
                d,
                0x3C,
                "<HBBhIIIIHHx",
                sample_id,
                1,
                args.crossfade_ms,
                0,
                region_start,
                region_end,
                region_start,
                region_end,
                args.fade_in_ms,
                args.fade_out_ms,
            )
            region = d.cmd("SAMPLE", sample_id)
            expected_region = {
                "start": region_start,
                "end": region_end,
                "ls": region_start,
                "le": region_end,
                "loop": 1,
                "xf": args.crossfade_ms,
                "fi": args.fade_in_ms,
                "fo": args.fade_out_ms,
                "channelmode": 0,
            }
            for key, value in expected_region.items():
                assert int(region[key]) == value, region
            row = {
                "path": path,
                "sample_id": sample_id,
                "original": original,
                "region": region,
            }
            if args.sample_per_track:
                # Verify each WAV's physical format through the existing stream
                # header readback before timing. Pool metadata omits format.
                send(d, 0x33, "<I", 0)
                d.wait_state(streaming=0)
                send(d, 0x4B, "<H", sample_id)
                d.wait_state(streaming=1)
                row["format"] = d.cmd("STREAM")
                assert int(row["format"]["id"]) == sample_id, row
                assert row["format"]["channels"] == "2", row
                assert row["format"]["bits"] == "16", row
                send(d, 0x33, "<I", 0)
                d.wait_state(streaming=0)
            data["resident_samples"].append(row)
        sample_ids = [row["sample_id"] for row in data["resident_samples"]]
        if args.sample_per_track:
            assert len(set(sample_ids)) == active_tracks, sample_ids
        else:
            sample_ids *= active_tracks
        sid = sample_ids[0]  # Audition uses the first resident asset.
        data["original_sample"] = data["resident_samples"][0]["original"]
        data["region"] = data["resident_samples"][0]["region"]
        data["memory_before_playback"] = {
            name: d.cmd(name) for name in ("MEMSTATS", "SAMPLEMEM")
        }
        data["instruments"] = []
        if args.midi_bursts or args.midi_expression:
            for track in range(16):
                d.set_midi_in(track, 1 if track < active_tracks else 255)
        for track in range(active_tracks):
            d.bind_track(track, sample_ids[track])
            add_layers(d, track, sample_ids[track], args.layers)
            force_mono = (
                args.stereo == 0
                if args.layers > 1 or args.burst_tracks
                else track >= args.stereo
            )
            data["instruments"].append(
                configure(
                    d,
                    track,
                    force_mono,
                    int(args.topology == "ladder"),
                    args.lfo_pitch_follow,
                )
            )
            if args.playback is not None:
                mode = track_mode(args, track)
                state = playback(d, track, mode)
                data["instruments"][-1]["playback"] = [state]
        if args.playback is not None:
            data["playback_readback"] = []
            e.home()
            for track in range(active_tracks):
                e.track(track)
                e.open_mode("Voice", "Osc")
                e.wait_state(oscready=1)
                oscillator_state = e.wait_state(
                    oscready=1, oscplayback=track_mode(args, track)
                )
                data["playback_readback"].append(oscillator_state)
                e.home()
            e.track(0)
        if args.arpeggiator:
            data["arp_readback"] = arp_performance(e, True)
            for note in (60, 64, 67):
                d.note(0, note, 100, True)
        # Instrument replacement preserves Track overrides; reset them here.
        for track in range(16):
            for scope in (1, 0) if track < active_tracks else (1,):
                state = d.cmd("ALLOC", track, scope)
                voice, voice_id = (0, 0)
                if scope == 0:
                    voice, voice_id = d.voice_address(track)
                request = next(REQUESTS)
                send(
                    d,
                    0x86,
                    "<IIIBBBBBBBB",
                    request,
                    int(state["revision"]),
                    voice_id,
                    track if scope else 0,
                    1,
                    scope,
                    int(scope == 1),
                    int(args.mono_keys),
                    0,
                    2,
                    voice,
                )
                accepted(d.cmd("ALLOC", track, scope), request)
        if args.mono_keys:
            d.midi_note(1, 60, 100)
            data["midi_bursts"] += 1
        if args.live_lock_recording:
            pattern_op(16, 0, 0)
        pattern_op(5, value16=16)
        pattern_op(7, value8=60)
        for track in range(16):
            # The bound Voice decides whether a row plays kit pads or note
            # lanes (protocol 20 has no per-row melodic flag).
            pattern_op(4, track, value8=int(track < active_tracks))
            for step in range(16):
                enabled = int(track < active_tracks and step % 2 == 0)
                pattern_op(0, track, step, enabled, 100)
                # Sample-bound Tracks own keyboard Voices. Pad triggers do not
                # play them: use note lane 0, or all four lanes for the chord
                # workload. Overlapping gates keep the channel budget full
                # between retriggers without injected live notes.
                lane_note = 60 | (100 << 8) if enabled else 60
                pattern_op(14, track, step, 0, lane_note, 96)
                if args.melodic and enabled:
                    for lane, note in enumerate((60, 64, 67, 72)):
                        send(
                            d,
                            0x51,
                            "<BBBBHh",
                            14,
                            track,
                            step,
                            lane,
                            note | (100 << 8),
                            96,
                        )
                if track < active_tracks and step % 2 == 0:
                    for parameter, value in (
                        (2, 50000),
                        (3, 45000),
                        (8, 32768),
                        (9, 40000),
                    ):
                        pattern_op(8, track, step, parameter, value)
        if args.pattern_launch_seconds:
            e.open_mode("Sequence", "Patterns")
            e.page("SLOT", 2)
            e.wait_state(slot=2, slotready=1, slotused=0)
            e.page("NAME", "Loaded swap")
            e.softkey("Copy active")
            e.wait_state(slot=2, slotready=1, slotused=1, sloterror=0)
        if args.song_exit_seconds:
            e.open_mode("Sequence", "Songs")
            e.wait_state(songready=1, songplaying=0)
            e.page("NAME", "Loaded Song exit")
            e.softkey("Create")
            e.wait_state(songready=1, songlength=1, sk4="Play_here")
            if e.state().get("sk5") == "Loop_On":
                e.softkey("Loop On")
            e.wait_state(sk5="Loop_Off")
        send(d, 0x4B, "<H", sid)
        transport(True)
        e.open_mode("Sequence", "Steps")
        e.wait_state(seqready=1, seqplaying=1)
        time.sleep(8)
        baseline = d.wait_state(voices=voices, streaming=1)
        assert baseline["underruns"] == "0", baseline
        assert baseline["dropped"] == "0", baseline
        data["baseline"] = baseline
        data["stream"] = d.cmd("STREAM")
        # Explicit readback works when all playback text is compiled out.
        data["source_format"] = {
            "rate": int(data["stream"]["rate"]),
            "channels": int(data["stream"]["channels"]),
            "bits": int(data["stream"]["bits"]),
        }
        assert data["source_format"]["channels"] == 2, data["stream"]
        assert data["source_format"]["bits"] == 16, data["stream"]
        if args.record_source is not None:
            e.home()
            e.open_mode("Sample", "Record")
            e.wait_state(recready=1, recstate=0)
            take = next(REQUESTS)
            send(
                d,
                0x70,
                "<IIIHHBBBB48s",
                take,
                0,
                48000 * 20,
                100,
                0,
                1,
                args.record_source,
                0,
                0,
                b"",
            )
            e.wait_state(recready=1, recstate=1)
            e.softkey("Start")
            e.wait_state(recready=1, recstate=2)
            e.home()
            e.open_mode("Sequence", "Steps")
            e.wait_state(seqready=1)
        offset = Path(d.logfile).stat().st_size
        start = time.monotonic()
        data["started_utc"] = time.strftime(
            "%Y-%m-%dT%H:%M:%SZ",
            time.gmtime(),
        )
        tick, next_file, next_report = 0, 60.0, 0.0
        next_launch = args.pattern_launch_seconds
        next_song_exit = args.song_exit_seconds
        launch_slot = 2
        next_mix = args.mix_seconds
        stereo = args.stereo
        data["mixes"].append(
            {
                "elapsed": 0.0,
                "stereo": stereo,
                "voices": voices,
                "log_offset": 0,
            },
        )
        print(
            json.dumps(
                {"started": str(stem), "voices": voices, "channels": 8},
            ),
            flush=True,
        )
        while time.monotonic() - start < args.seconds:
            elapsed = time.monotonic() - start
            if args.song_exit_seconds and elapsed >= next_song_exit:
                # Song structural setup is already complete. Enter the frozen
                # Project view, then return to the working Pattern through the
                # normal Play command and its owned working-Pattern handoff.
                transport(False)
                e.open_mode("Sequence", "Songs")
                e.wait_state(songready=1, songplaying=0)
                e.softkey("Play here")
                playing = e.wait_state(songplaying=1)
                d.wait_state(voices=voices, streaming=1)
                # Inject a real MIDI fan-out immediately before exit when the
                # workload requests it; this is not physical MIDI latency.
                if args.midi_bursts:
                    d.midi_note(1, 60, 100)
                    data["midi_bursts"] += 1
                transport(True)
                stopped = e.wait_state(songplaying=0, songready=1)
                pattern_op(8, 0, 63, 2, 50000)
                pattern_op(4, 0, value8=1)
                data["song_exits"].append(
                    {
                        "elapsed": time.monotonic() - start,
                        "playing": playing,
                        "stopped": stopped,
                    }
                )
                next_song_exit += args.song_exit_seconds
                e.open_mode("Sequence", "Steps")
                e.wait_state(seqready=1, seqplaying=1)
            if args.pattern_launch_seconds and elapsed >= next_launch:
                e.open_mode("Sequence", "Patterns")
                e.page("SLOT", launch_slot)
                e.wait_state(slot=launch_slot, slotready=1)
                e.softkey("Launch")
                launched = e.wait_state(
                    slotactive=launch_slot, slotready=1, sloterror=0, timeout=8
                )
                # First touch of the incoming mirror, then a row operation
                # that must retain that step while refreshing stale neighbors.
                pattern_op(8, 0, 63, 2, 50000)
                pattern_op(4, 0, value8=1)
                data["pattern_launches"].append(
                    {"elapsed": time.monotonic() - start, "status": launched}
                )
                launch_slot = 3 - launch_slot
                next_launch += args.pattern_launch_seconds
                e.open_mode("Sequence", "Steps")
                e.wait_state(seqready=1, seqplaying=1)
            if args.cycle_mixes and elapsed >= next_mix:
                stereo = (stereo + 1) % 5
                voices = 8 - stereo
                active_tracks = voices
                # Keep transport and streaming running. All eight Instruments
                # were prepared at startup; edits use the normal live path.
                for track in range(8):
                    pattern_op(4, track, value8=int(track < voices))
                    if track >= voices:
                        d.note(track, 60, on=False)
                    osc(d, track, track >= stereo)
                d.wait_state(voices=voices, streaming=1, timeout=8)
                data["mixes"].append(
                    {
                        "elapsed": time.monotonic() - start,
                        "stereo": stereo,
                        "voices": voices,
                        "log_offset": Path(d.logfile).stat().st_size - offset,
                    }
                )
                print(json.dumps({"mix": data["mixes"][-1]}), flush=True)
                next_mix += args.mix_seconds
            if args.midi_bursts:
                # This is the real foreground MIDI fan-out/queue path, injected
                # through the console; it does not validate physical MIDI I/O.
                if args.mono_keys:
                    d.midi_note(1, 64, 100)
                    d.midi_note(1, 67, 100)
                    d.midi_note(1, 67, on=False)
                    d.midi_note(1, 64, on=False)
                    data["midi_bursts"] += 2
                else:
                    d.midi_note(1, 60, 100)
                    data["midi_bursts"] += 1
            if args.midi_expression:
                e.cmd("MIDICC", 1, 1, (tick * 17) % 128)
                e.cmd("MIDIPRESSURE", 1, (tick * 29) % 128)
            if args.live_lock_recording:
                send(d, 0x01, "<BBH", 2, 0, 50000 if tick % 2 else 10000)
            filter_edit(
                d,
                tick % active_tracks,
                int(args.topology == "ladder"),
                bool(tick % 2),
            )
            elapsed = time.monotonic() - start
            if (
                args.render_under_load is not None
                and elapsed >= 75
                and "render" not in data
            ):
                before = d.state()
                rendered = render_capture(e, sid, args.render_under_load)
                result_id = int(rendered["processsample"])
                data["render"] = {
                    "began_elapsed": elapsed,
                    "completed_elapsed": time.monotonic() - start,
                    "before": before,
                    "status": rendered,
                    "metadata": d.cmd("SAMPLE", result_id),
                    "after": d.state(),
                }
                # Process intentionally closes the singleton file audition.
                # Resident voice continuity is the concurrent-render check.
                send(d, 0x4B, "<H", sid)
                d.wait_state(voices=voices, streaming=1)
                e.home()
                e.open_mode("Sequence", "Steps")
                e.wait_state(seqready=1, seqplaying=1)
                elapsed = time.monotonic() - start
            if elapsed >= next_file:
                if args.record_source is not None and "capture" not in data:
                    e.home()
                    e.open_mode("Sample", "Record")
                    captured = e.wait_state(recready=1)
                    if captured["recstate"] in ("1", "2"):
                        e.softkey("Stop")
                        captured = e.wait_state(recready=1, recstate=4)
                    data["capture"] = captured
                    assert captured["recerror"] == "0", captured
                    assert captured["reccaptureerror"] == "0", captured
                    assert int(captured["recframes"]) > 48000, captured
                    if args.record_source == 3:
                        assert int(captured["recpeak"]) > 0, captured
                    e.softkey("Discard")
                    e.wait_state(recready=1, recstate=0)
                    e.home()
                # Idle navigation may return to the root between file cycles.
                if e.state().get("page") != "Sequence":
                    e.open_mode("Sequence", "Steps")
                    e.wait_state(seqready=1)
                pattern_files(e)
                # Pattern names have 23 usable characters. Keep date and time.
                compact_stamp = stamp[2:].replace("-", "")
                name = f"SC {compact_stamp} {int(next_file)}"
                e.page("NAME", name)
                e.softkey("Save copy")
                saved = e.wait_state(
                    fileready=1,
                    fileerror=0,
                    filename=name.replace(" ", "_"),
                    timeout=15,
                )
                # Load chooses the saved copy from the saved-Pattern list.
                pattern_load(e, name)
                e.wait_state(fileconfirm=2)
                e.softkey("Confirm")
                e.wait_state(
                    fileready=1,
                    fileerror=0,
                    fileconfirm=0,
                    timeout=15,
                )
                send(d, 0x4B, "<H", sid)
                transport(True)
                pattern_back(e)
                e.wait_state(seqready=1, seqplaying=1)
                d.wait_state(voices=voices, streaming=1)
                data["file_cycles"].append(
                    {"elapsed": elapsed, "name": name, "saved": saved}
                )
                next_file += 60
            state = d.state()
            assert state["voices"] == str(voices), state
            assert state["streaming"] == "1", state
            assert state["underruns"] == baseline["underruns"], state
            assert state["dropped"] == "0", state
            if elapsed >= next_report:
                data["states"].append(
                    {"elapsed": elapsed, "stereo": stereo, **state},
                )
                persist()
                print(json.dumps(data["states"][-1]), flush=True)
                next_report += 15
            tick += 1
            time.sleep(1)
        data["duration_actual"] = time.monotonic() - start
        data["memory_after_playback"] = {
            name: d.cmd(name) for name in ("MEMSTATS", "SAMPLEMEM")
        }
        data["result"] = "passed"
    except BaseException as error:
        data["result"] = "failed"
        data["error"] = str(error)
        raise
    finally:
        persist()
        try:
            transport(False)
            send(d, 0x33, "<I", 0)
            for track in range(16):
                d.note(track, 60, on=False)
            if args.mono_keys:
                for pitch in (67, 64, 60):
                    d.midi_note(1, pitch, on=False)
            if args.midi_bursts:
                d.reset_routing()
            if args.record_source is not None and "capture" not in data:
                e.home()
                e.open_mode("Sample", "Record")
                state = e.wait_state(recready=1)
                if state["recstate"] in ("1", "2"):
                    e.softkey("Stop")
                    state = e.wait_state(recready=1, recstate=4)
                if state["recstate"] == "4":
                    e.softkey("Discard")
                    e.wait_state(recready=1, recstate=0)
            if "arp_readback" in data:
                arp_performance(e, False)
            e.home()
        finally:
            d.close()
            e.close()
        print(
            json.dumps({"result": data["result"], "capture": str(stem)}),
            flush=True,
        )


if __name__ == "__main__":
    main()
