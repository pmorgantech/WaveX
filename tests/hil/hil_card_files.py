"""Exact-path SD inventory and cleanup for HIL-owned artifacts.

The device only lists/stat/unlinks individual paths. This host manifest owns
selection and traversal; no broad recursive delete is sent to the firmware.
"""

import argparse
import json
import re
import struct
from pathlib import Path

from wavex_target import Daisy, TargetError

_TEST_NAME = re.compile(r"^\.?HIL(?: |_|B |PB |16 )", re.IGNORECASE)


def is_test_owned(path):
    return any(_TEST_NAME.match(part) for part in path.split("/")[1:])


def new_artifacts(before, after):
    """Preserve pre-existing files, including evidence from failed tests."""
    existing = {path.casefold() for path in before}  # noqa: E501
    added = {}
    for path, entry in after.items():
        if path.casefold() not in existing:
            added[path] = entry
    return added


class CardFiles:
    def __init__(self, daisy):
        self.daisy = daisy
        self.entries = {}
        self.anomalies = {}
        self.protected_dirs = set()

    @staticmethod
    def encoded(path):
        parts = path[3:].split("/")
        bad_parts = any(part in ("", ".", "..") for part in parts)
        if (
            not path.startswith("0:/")
            or any(ord(c) < 32 or c in '\\:*?"<>|' for c in path[3:])
            or (path != "0:/" and bad_parts)
        ):
            raise ValueError(f"noncanonical SD path: {path!r}")
        if len(path.encode("latin1")) > 255:
            raise ValueError("SD path exceeds 255 bytes")
        return path.encode("latin1").hex()

    def command(self, op, path=None):
        args = (op,) if path is None else (op, self.encoded(path))
        return self.daisy.cmd("SDPATH", *args)

    def listing(self, path):
        opened = self.command("OPEN", path)
        result = int(opened["result"])
        if result in (4, 5):  # optional directory does not exist
            return []
        if result:
            raise TargetError(f"opendir {path}: FatFs {result}")
        entries = []
        try:
            while True:
                row = self.command("NEXT")
                if int(row["result"]):
                    raise TargetError(f"readdir {path}: {row}")
                if row["end"] == "1":
                    return entries
                name = bytearray.fromhex(row["hex"])
                length = int(row["len"])
                if not 0 < len(name) <= length <= 255:
                    raise TargetError("invalid directory name length")
                while len(name) < length:
                    chunk = self.daisy.cmd("SDPATH", "NAME", len(name))["hex"]
                    data = bytes.fromhex(chunk)
                    if not data or len(name) + len(data) > length:
                        raise TargetError("invalid directory name chunk")
                    name.extend(data)
                name = name.decode("latin1")
                if name in (".", ".."):
                    continue
                entries.append(
                    (
                        name,
                        {
                            "directory": row["dir"] == "1",
                            "size": int(row["size"]),
                        },
                    )
                )
        finally:
            self.command("CLOSE")

    def inventory(self, extra_dirs=(), exact_roots=()):
        """Scan application storage and configured sample folders.

        Root-library subtrees are not recursively walked. A HIL-named portable
        folder owns its descendants; exact_roots are explicit diagnostic paths.
        """
        self.entries, self.anomalies = {}, {}
        self.protected_dirs = set()
        roots = {"0:/", "0:/wavex", *extra_dirs}
        pending = [(root, root == "0:/wavex", False) for root in sorted(roots)]
        seen, found = set(), {}
        while pending:
            path, recurse, inherited = pending.pop()
            if path in seen:
                continue
            seen.add(path)
            try:
                entries = self.listing(path)
            except TargetError as exc:
                if path in roots:
                    raise
                self.anomalies[path] = str(exc)
                self.protected_dirs.add(path)
                found.pop(path, None)
                continue
            for name, entry in entries:
                child = path.rstrip("/") + "/" + name
                self.entries[child] = entry
                try:
                    if any(c in name for c in "/\\\0"):
                        raise ValueError("invalid directory entry")
                    self.encoded(child)
                    if entry["directory"] and entry["size"]:
                        raise ValueError("nonzero FAT directory size")
                    if inherited and not entry["directory"]:
                        suffix = Path(name).suffix.lower()
                        if suffix not in {
                            ".wav",
                            ".wxs",
                            ".wxv",
                            ".wxi",
                            ".wxb",
                            ".wxp",
                            ".wxpat",
                            ".tmp",
                            ".bak",
                            ".old",
                        }:
                            raise ValueError("unrecognized portable artifact")
                except (ValueError, UnicodeError) as exc:
                    self.anomalies[child] = str(exc)
                    if inherited:
                        self.protected_dirs.add(path)
                    continue
                named = is_test_owned(child) or child in exact_roots
                owned = inherited or named
                if owned:
                    found[child] = entry
                if entry["directory"] and (recurse or owned):
                    pending.append((child, recurse, owned))
        # A malformed portable directory may point into file data. Do not
        # unlink any of its children or free that directory's cluster chain.
        return {
            path: entry
            for path, entry in found.items()
            if not any(
                path == root or path.startswith(root + "/")
                for root in self.protected_dirs
            )
        }

    def remove(self, manifest, on_removed=None, on_error=None):
        """Delete exact paths, children first; report any unlink failure."""
        removed = []
        ordered = sorted(
            manifest,
            key=lambda p: (p.count("/"), p),
            reverse=True,
        )
        for path in ordered:
            if path == "0:/" or path == "0:/wavex":
                raise ValueError("refusing a storage root")
            try:
                result = int(self.command("UNLINK", path)["result"])
                if result:
                    raise TargetError(f"unlink {path}: FatFs {result}")
                check = int(self.command("STAT", path)["result"])
                if check not in (4, 5):
                    raise TargetError(f"unlink readback {path}: FatFs {check}")
            except TargetError as exc:
                if on_error is None:
                    raise
                on_error(path, str(exc))
                continue
            removed.append(path)
            if on_removed is not None:
                on_removed(removed)
        return removed

    def idle(self):
        self.daisy.all_notes_off()
        self.daisy.msg(0x50, struct.pack("<BBBBHH", 0, 0, 0, 0, 12000, 0))
        self.daisy.msg(0x33, b"")
        self.daisy.wait_state(streaming=0, voices=0, timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument(
        "--sample-dir",
        action="append",
        default=["0:/Drums/Kicks"],
    )
    parser.add_argument("--exact-root", action="append", default=[])
    args = parser.parse_args()
    daisy = Daisy()
    try:
        card = CardFiles(daisy)
        card.idle()
        found = card.inventory(args.sample_dir, args.exact_root)
        args.manifest.with_suffix(".entries.json").write_text(
            json.dumps(card.entries, indent=2) + "\n"
        )
        args.manifest.with_suffix(".anomalies.json").write_text(
            json.dumps(card.anomalies, indent=2) + "\n"
        )
        args.manifest.with_suffix(".protected.json").write_text(
            json.dumps(sorted(card.protected_dirs), indent=2) + "\n"
        )
        # Persist the exact pre-delete inventory even if cleanup later fails.
        args.manifest.write_text(json.dumps(found, indent=2) + "\n")
        print(
            f"Inventoried {len(found)} HIL/explicit diagnostic entries",
            flush=True,
        )
        if args.apply:

            def record_removed(paths):
                args.manifest.with_suffix(".removed.json").write_text(
                    json.dumps(paths, indent=2) + "\n"
                )

            errors = {}

            def record_error(path, error):
                errors[path] = error
                args.manifest.with_suffix(".errors.json").write_text(
                    json.dumps(errors, indent=2) + "\n"
                )

            removed = card.remove(found, record_removed, record_error)
            remaining = card.inventory(args.sample_dir, args.exact_root)
            args.manifest.with_suffix(".remaining.json").write_text(
                json.dumps(remaining, indent=2) + "\n"
            )
            print(f"Removed and verified {len(removed)} entries", flush=True)
            if remaining or errors:
                raise TargetError(
                    f"cleanup left {len(remaining)} entries, "
                    f"{len(errors)} deletion errors; see manifests"
                )
        if card.anomalies:
            print(
                f"Preserved {len(card.anomalies)} malformed/overlong entries; "
                "see the anomalies manifest",
                flush=True,
            )
    finally:
        daisy.close()


if __name__ == "__main__":
    main()
