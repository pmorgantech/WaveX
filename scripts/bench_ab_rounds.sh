#!/bin/bash
# Callback A/B rounds on the Daisy: flash each profiling image by DFU, then
# run the stereo-channel and envelope benches (and, with TRANSPORT=1, the
# transport play/stop bench). Give images in run order, alternating, e.g.
#   TAG=mytest scripts/bench_ab_rounds.sh base cand base cand
# Each name is a build directory firmware/daisy/build-profile-<name>
# containing wavex-daisy.bin. Needs the serial loggers running; run from the
# repo root on the host. Outputs go to logs/ab/<TAG>-R<n>_*.out.
#
# DFU: one retry only. Repeated DFU erase errors leave the QSPI chip stuck
# until the Daisy is power cycled, and more attempts do not help
# (2026-12-06), so a second failure stops the run. Each bench has a timeout:
# a target that stops answering (an ESP32 reboot the logger missed) otherwise
# hangs the run indefinitely.
set -u
cd "$(dirname "$0")/.."
TAG=${TAG:-ab}
OUT=logs/ab
mkdir -p "$OUT"
boots() { grep -c "Link CRC:" logs/daisy.log; }
n=0
for img in "$@"; do
    n=$((n + 1))
    bin=firmware/daisy/build-profile-$img/wavex-daisy.bin
    [ -f "$bin" ] || { echo "missing $bin"; exit 2; }
    before=$(boots)
    ok=0
    for attempt in 1 2; do
        {
            python3 scripts/daisy_dfu_trigger.py
            dfu-util -d 0483:df11 -s 0x90040000:leave -D "$bin"
        } >> "$OUT/$TAG-R${n}_flash.out" 2>&1 && { ok=1; break; }
        echo "R$n flash attempt $attempt failed"
        sleep 5
    done
    if [ "$ok" != 1 ]; then
        echo "R$n STOPPED: DFU failed twice; power cycle the Daisy and rerun"
        exit 3
    fi
    for _ in $(seq 60); do
        sleep 1
        [ "$(boots)" -gt "$before" ] && break
    done
    sleep 5
    booted=$(($(boots) - before))
    echo "R$n $img booted=$booted"
    [ "$booted" -gt 0 ] || { echo "R$n skipped: no boot banner"; continue; }
    timeout 900 /usr/bin/python3 scripts/bench_stereo_channels.py --stereo 0 \
        --topology ladder --extended-modulation --seconds 180 \
        --image "$bin" --commit "$TAG-$img" > "$OUT/$TAG-R${n}_stereo.out" 2>&1
    echo "R$n stereo: $(tail -1 "$OUT/$TAG-R${n}_stereo.out")"
    timeout 600 /usr/bin/python3 scripts/bench_envelope_ab.py --label "$TAG-R$n-$img" \
        > "$OUT/$TAG-R${n}_env.out" 2>&1
    echo "R$n env exit=$?"
    if [ -n "${TRANSPORT:-}" ]; then
        timeout 300 /usr/bin/python3 scripts/bench_transport_start.py \
            --label "$TAG-R$n-$img" > "$OUT/$TAG-R${n}_transport.out" 2>&1
        echo "R$n transport exit=$?"
    fi
done
echo ALLDONE
