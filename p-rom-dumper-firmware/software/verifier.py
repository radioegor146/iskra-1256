#!/usr/bin/env python3
"""Check Iskra ROM dumps for stuck data bits and mirrored address bits."""

import argparse
import os
from pathlib import Path
import sys


ADDRESS_BITS = 15
ADDRESS_SPACE = 1 << ADDRESS_BITS
DATA_BITS = 8
DATA_MASK = (1 << DATA_BITS) - 1


def stuck_data_bits(data):
    all_ones, any_ones = DATA_MASK, 0
    for value in data:
        all_ones &= value
        any_ones |= value
        if all_ones == 0 and any_ones == DATA_MASK:
            break
    return [
        f"D{bit}={int(bool(all_ones & (1 << bit)))}"
        for bit in range(DATA_BITS)
        if (all_ones | (DATA_MASK ^ any_ones)) & (1 << bit)
    ]


def address_mirrors(data, start, stride):
    """Return True for mirrored pairs, False for a mismatch, None for no pairs."""
    end = start + len(data)
    period = 2 * stride
    first = start // period * period
    result = None
    # Compare each low half with the corresponding high half, clipped to the dump.
    for low in range(first, end - stride, period):
        left = max(low, start) - start
        stop = min(low + stride, end - stride) - start
        if left < stop:
            if data[left:stop] != data[left + stride:stop + stride]:
                return False
            result = True
    return result


def parse_start(text):
    try:
        start = int(text, 16 if text.lower().startswith("0x") else 10)
        if 0 <= start < ADDRESS_SPACE:
            return start
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("expected a decimal or hex address from 0 to 0x7fff")


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Exit codes: 0 no signatures, 1 possible faults, 2 invalid input. "
        "ROM contents can produce the same patterns as faulty wiring.",
    )
    parser.add_argument("files", nargs="*", type=Path, help="ROM dumps (default: all .bin files in the current directory)")
    parser.add_argument(
        "--start", type=parse_start, default=0, metavar="ADDRESS",
        help="first physical address of each dump, in hex or decimal (default: 0, file-relative offsets)",
    )
    parser.add_argument(
        "--color", choices=("auto", "always", "never"), default="auto",
        help="color mode (default: auto; respects NO_COLOR)",
    )
    args = parser.parse_args(argv)
    paths = args.files or sorted(path for path in Path(".").glob("*.bin") if path.is_file())
    if not paths:
        parser.error("no .bin files in the current directory")

    color = args.color == "always" or (
        args.color == "auto" and sys.stdout.isatty() and "NO_COLOR" not in os.environ
    )

    def paint(text, code):
        return f"\033[{code}m{text}\033[0m" if color else text

    def faults(bits):
        return paint(", ".join(bits), "1;33") if bits else paint("none", "32")

    exit_code = 0
    max_size = ADDRESS_SPACE - args.start
    for path in paths:
        try:
            with path.open("rb") as file:
                data = memoryview(file.read(max_size + 1))
            if not data:
                raise ValueError("empty dump")
            if len(data) > max_size:
                raise ValueError(f"dump starting at 0x{args.start:04x} extends past 0x7fff")
        except (OSError, ValueError) as exc:
            print(f"error: {path}: {exc}", file=sys.stderr)
            exit_code = 2
            continue

        stuck = stuck_data_bits(data)
        mirrored, untested = [], []
        for bit in range(ADDRESS_BITS):
            result = address_mirrors(data, args.start, 1 << bit)
            if result is None:
                untested.append(f"A{bit}")
            elif result:
                mirrored.append(f"A{bit}")
        if stuck or mirrored:
            exit_code = max(exit_code, 1)
        print(paint(str(path), "1;36") + f" ({len(data):,} bytes)")
        print(f"  Stuck data: {faults(stuck)} | Mirrored address: {faults(mirrored)}"
              f" | Untested address: {', '.join(untested) or 'none'}")
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
