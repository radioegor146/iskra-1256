#!/usr/bin/env python3
"""Search and dump ROMs with the Iskra USB dumper."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import struct
import sys
import time


VID = 0xE146
PID = 0x00E1
EP_OUT = 0x01
EP_IN = 0x82
USB_TIMEOUT_MS = 2000
ADDRESS_SPACE = 32 * 1024
SCAN_STEP = 1024
BLOCK_SIZE = 64


class DumperError(Exception):
    pass


def number(value):
    return f"0x{value:04x} ({value})"


class Console:
    def __init__(self, color):
        self.color = color

    def paint(self, text, code, stream):
        if self.color == "always" or (
            self.color == "auto" and stream.isatty() and "NO_COLOR" not in os.environ
        ):
            return f"\033[{code}m{text}\033[0m"
        return text

    def ranges(self, ranges):
        if not ranges:
            print("No readable ranges found.", flush=True)
            return
        header = f"{'START':<16}{'END (inclusive)':<18}LENGTH (bytes)"
        print(self.paint(header, "1", sys.stdout))
        for start, end in ranges:
            first = self.paint(f"{number(start):<16}", "36", sys.stdout)
            last = self.paint(f"{number(end - 1):<18}", "36", sys.stdout)
            size = self.paint(number(end - start), "33", sys.stdout)
            print(f"{first}{last}{size}", flush=True)

    @contextmanager
    def progress(self, label, total):
        stream = sys.stderr
        if not stream.isatty():
            print(f"{label}...", file=stream)
            yield lambda completed: None
            return

        width = 20
        next_update = 0.0
        count_width = len(str(total))

        def update(completed):
            nonlocal next_update
            now = time.monotonic()
            if 0 < completed < total and now < next_update:
                return
            next_update = now + 0.08
            filled = completed * width // total
            fill = self.paint("#" * filled, "32", stream) if filled else ""
            bar = fill + "-" * (width - filled)
            print(
                f"\r{label} [{bar}] {completed:{count_width}}/{total}",
                end="", file=stream, flush=True,
            )

        update(0)
        try:
            yield update
        finally:
            print(file=stream, flush=True)


def read_block(device, address):
    request = struct.pack("<2sI", b"\xe1\x46", address)
    try:
        if device.write(EP_OUT, request, timeout=USB_TIMEOUT_MS) != len(request):
            raise DumperError(f"Short USB write at {number(address)}")
        reply = bytes(device.read(EP_IN, BLOCK_SIZE, timeout=USB_TIMEOUT_MS))
    except OSError as exc:
        raise DumperError(f"USB transfer at {number(address)}: {exc}") from exc
    if len(reply) == BLOCK_SIZE:
        return reply
    if reply == b"\xfe":
        return None
    if reply == b"\xff":
        raise DumperError(f"Firmware rejected the read at {number(address)}")
    raise DumperError(f"Unexpected USB reply at {number(address)}: {reply.hex(' ') or 'empty'}")


def scan(device, console):
    ranges = []
    probes = range(0, ADDRESS_SPACE, SCAN_STEP)
    with console.progress("Scanning 1 KiB pages", len(probes)) as update:
        for completed, address in enumerate(probes, 1):
            if read_block(device, address) is not None:
                if ranges and ranges[-1][1] == address:
                    ranges[-1] = (ranges[-1][0], address + SCAN_STEP)
                else:
                    ranges.append((address, address + SCAN_STEP))
            update(completed)
    return ranges


def dump_range(device, console, start, length):
    if start is not None and length is not None:
        return start, length

    ranges = scan(device, console)
    if start is not None:
        for first, end in ranges:
            if first <= start < end:
                return start, end - start
        console.ranges(ranges)
        raise DumperError(f"No detected range contains {number(start)}; specify --length")
    if not ranges:
        raise DumperError("No readable ranges found; specify --start and --length to read directly")
    if len(ranges) > 1:
        console.ranges(ranges)
        raise DumperError("Multiple ranges found; use --start to select one")
    first, end = ranges[0]
    return first, end - first if length is None else length


def read_pass(device, console, start, data, label, *, verify=False, backward=False):
    end = start + len(data)
    cursors = range(start, end, BLOCK_SIZE)
    # Shift a partial final read back; very short dumps may need bytes outside the span.
    read_limit = end if len(data) >= BLOCK_SIZE else max(end, (start // SCAN_STEP + 1) * SCAN_STEP)
    with console.progress(label, len(cursors)) as update:
        for completed, cursor in enumerate(reversed(cursors) if backward else cursors, 1):
            address = min(cursor, read_limit - BLOCK_SIZE)
            stop = min(cursor + BLOCK_SIZE, end)
            block = read_block(device, address)
            if block is None:
                raise DumperError(f"{label}: no ROM response for the block at {number(address)}")
            chunk = block[cursor - address : stop - address]
            offset = cursor - start
            if verify:
                expected = data[offset : offset + len(chunk)]
                if chunk != expected:
                    for index, (want, got) in enumerate(zip(expected, chunk)):
                        if got != want:
                            raise DumperError(
                                f"{label}: mismatch at {number(cursor + index)} "
                                f"(expected 0x{want:02x}, got 0x{got:02x})"
                            )
            else:
                data[offset : offset + len(chunk)] = chunk
            update(completed)


def dump(device, console, args):
    start, length = dump_range(device, console, args.start, args.length)
    if start + length > ADDRESS_SPACE:
        raise DumperError(f"Start {number(start)} + length {number(length)} exceeds the address space")
    console.ranges([(start, start + length)])

    data = bytearray(length)
    read_pass(device, console, start, data, "Read forward")
    for direction, count in (("forward", args.verify_forward), ("backward", args.verify_backward)):
        for index in range(1, count + 1):
            read_pass(
                device, console, start, data, f"Verify {direction} {index}/{count}",
                verify=True, backward=direction == "backward",
            )

    with args.file.open("xb") as out:
        out.write(data)
    saved = console.paint("Saved", "1;32", sys.stdout)
    print(f"{saved} {number(length)} bytes to {args.file}")


def hex_or_decimal(text):
    try:
        return int(text, 16 if text.lower().startswith("0x") else 10)
    except ValueError:
        raise argparse.ArgumentTypeError("expected a decimal integer or a 0x-prefixed address/size") from None


def pass_count(text):
    try:
        count = int(text, 10)
        if count >= 0:
            return count
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("expected a non-negative integer")


def parse_args(argv):
    color = argparse.ArgumentParser(add_help=False)
    color.add_argument(
        "--color", choices=("auto", "always", "never"), default=argparse.SUPPRESS,
        help="color mode (default: auto; respects NO_COLOR)",
    )
    parser = argparse.ArgumentParser(description=__doc__, parents=[color])
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser(
        "search", parents=[color], help="find all readable ranges",
        description="Probe the first 64 bytes of each 1 KiB page in the 32 KiB address space.",
    )
    dump_parser = commands.add_parser(
        "dump", parents=[color], help="read, verify, and save a binary image",
        description="Dump a detected range, or supply both --start and --length to skip the scan.",
    )
    dump_parser.add_argument("--start", type=hex_or_decimal, help="first address (hex or decimal)")
    dump_parser.add_argument("--length", type=hex_or_decimal, help="number of bytes (hex or decimal)")
    dump_parser.add_argument(
        "--verify-forward", type=pass_count, default=1, metavar="N",
        help="forward verification passes after the initial read (default: 1; 0 skips)",
    )
    dump_parser.add_argument(
        "--verify-backward", type=pass_count, default=1, metavar="N",
        help="verification passes in reverse 64-byte block order (default: 1; 0 skips)",
    )
    dump_parser.add_argument("file", nargs="?", type=Path, default=Path("dump.bin"), help="output path (default: dump.bin; must not exist)")
    args = parser.parse_args(argv)
    if args.command == "dump":
        if args.start is not None and not 0 <= args.start < ADDRESS_SPACE:
            dump_parser.error(f"--start must be between {number(0)} and {number(ADDRESS_SPACE - 1)}")
        if args.length is not None and not 1 <= args.length <= ADDRESS_SPACE:
            dump_parser.error(f"--length must be between {number(1)} and {number(ADDRESS_SPACE)}")
        if args.start is not None and args.length is not None and args.start + args.length > ADDRESS_SPACE:
            dump_parser.error("--start plus --length exceeds the 32 KiB address space")
    return args


def main(argv=None):
    args = parse_args(argv)
    console = Console(getattr(args, "color", "auto"))
    try:
        if args.command == "dump" and os.path.lexists(args.file):
            raise DumperError(f"Output already exists: {args.file}")
        try:
            import usb.core
            import usb.util
        except ModuleNotFoundError as exc:
            raise DumperError("PyUSB is required; install it with python3 -m pip install pyusb") from exc
        try:
            device = usb.core.find(idVendor=VID, idProduct=PID)
        except usb.core.NoBackendError as exc:
            raise DumperError("No PyUSB backend found; install libusb 1.0") from exc
        if device is None:
            raise DumperError(f"USB dumper {VID:04x}:{PID:04x} not found")
        try:
            device.set_configuration()
            if args.command == "search":
                console.ranges(scan(device, console))
            else:
                dump(device, console, args)
        finally:
            usb.util.dispose_resources(device)
    except (DumperError, OSError) as exc:
        print(f"{console.paint('error:', '1;31', sys.stderr)} {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("Interrupted.", file=sys.stderr)
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
