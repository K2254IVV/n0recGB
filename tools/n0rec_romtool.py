#!/usr/bin/env python3
"""N0Rec ROM Workshop: safe, deterministic ROM inspection and patching.

Supports Game Boy / Game Boy Color headers, iNES/NES 2.0 metadata,
IPS patch creation/application, byte-preserving text replacement and
printable-string extraction. Uses only the Python standard library.
ROM images are input/output only and are never copied into the repository.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Iterable


class RomError(Exception):
    pass


def read_image(path: str | Path) -> bytearray:
    p = Path(path)
    try:
        data = bytearray(p.read_bytes())
    except OSError as exc:
        raise RomError(f"cannot read {p}: {exc}") from exc
    if not data:
        raise RomError("empty input file")
    return data


def gb_header(data: bytes | bytearray) -> dict:
    if len(data) < 0x150:
        raise RomError("Game Boy image is shorter than its 0x150-byte header")
    if data[0x104:0x134] != bytes.fromhex(
        "CEED6666CC0D000B03730083000C000D0008111F8889000EDCCC6EE6DDDDD999BBBB67636E0EECCCDD"
        "DC999FBBB9333E"
    ):
        # The logo check is advisory: homebrew and modified dumps may omit it.
        logo_ok = False
    else:
        logo_ok = True
    cgb_flag = data[0x143]
    # On CGB-capable cartridges the title is 11 bytes; following bytes are
    # manufacturer code and CGB flag, not part of the title.
    title_end = 0x13F if cgb_flag & 0x80 else 0x144
    title_bytes = data[0x134:title_end]
    title = title_bytes.split(b"\0", 1)[0].decode("ascii", "replace").strip()
    cart = data[0x147]
    rom_code = data[0x148]
    ram_code = data[0x149]
    rom_sizes = {
        **{i: 32 * 1024 * (2 ** i) for i in range(9)},
        0x52: 72 * 16 * 1024, 0x53: 80 * 16 * 1024, 0x54: 96 * 16 * 1024,
    }
    rom_size = rom_sizes.get(rom_code)
    ram_sizes = {0: 0, 1: 2 * 1024, 2: 8 * 1024, 3: 32 * 1024,
                 4: 128 * 1024, 5: 64 * 1024}
    ram_size = ram_sizes.get(ram_code)
    header_sum = 0
    for b in data[0x134:0x14D]:
        header_sum = (header_sum - b - 1) & 0xFF
    stored_header_sum = data[0x14D]
    global_sum = (sum(data) - data[0x14E] - data[0x14F]) & 0xFFFF
    stored_global_sum = (data[0x14E] << 8) | data[0x14F]
    mbc_names = {
        0x00: "ROM ONLY", 0x01: "MBC1", 0x02: "MBC1+RAM", 0x03: "MBC1+RAM+BATTERY",
        0x05: "MBC2", 0x06: "MBC2+BATTERY", 0x08: "ROM+RAM", 0x09: "ROM+RAM+BATTERY",
        0x0F: "MBC3+TIMER+BATTERY", 0x10: "MBC3+TIMER+RAM+BATTERY",
        0x11: "MBC3", 0x12: "MBC3+RAM", 0x13: "MBC3+RAM+BATTERY",
        0x19: "MBC5", 0x1A: "MBC5+RAM", 0x1B: "MBC5+RAM+BATTERY",
        0x1C: "MBC5+RUMBLE", 0x1D: "MBC5+RUMBLE+RAM", 0x1E: "MBC5+RUMBLE+RAM+BATTERY",
        0x22: "MBC7+SENSOR+RUMBLE+RAM+BATTERY",
    }
    return {
        "system": "Game Boy", "title": title, "cgb_flag": f"0x{cgb_flag:02X}",
        "cgb_mode": "CGB-only" if cgb_flag == 0xC0 else ("CGB-compatible" if cgb_flag & 0x80 else "DMG"),
        "cartridge_type": f"0x{cart:02X}", "mapper": mbc_names.get(cart, "unknown"),
        "rom_size_header_bytes": rom_size, "ram_size_header_bytes": ram_size,
        "actual_size_bytes": len(data), "actual_16k_banks": (len(data) + 0x3FFF) // 0x4000,
        "logo_matches_nintendo": logo_ok,
        "header_checksum": {"stored": f"0x{stored_header_sum:02X}", "calculated": f"0x{header_sum:02X}", "valid": stored_header_sum == header_sum},
        "global_checksum": {"stored": f"0x{stored_global_sum:04X}", "calculated": f"0x{global_sum:04X}", "valid": stored_global_sum == global_sum},
    }


def nes_header(data: bytes | bytearray) -> dict:
    if len(data) < 16 or data[:4] != b"NES\x1a":
        raise RomError("not an iNES/NES 2.0 image (missing NES<1A> signature)")
    h = data[:16]
    nes2 = (h[7] & 0x0C) == 0x08
    mapper = (h[6] >> 4) | (h[7] & 0xF0)
    submapper = 0
    if nes2:
        mapper |= (h[8] & 0x0F) << 8
        submapper = h[8] >> 4
        prg_msb, chr_msb = h[9] & 0x0F, h[9] >> 4
        if prg_msb == 0x0F:
            prg = (2 ** (h[4] >> 2)) * ((h[4] & 3) * 2 + 1)
        else:
            prg = ((prg_msb << 8) | h[4]) * 16 * 1024
        if chr_msb == 0x0F:
            chr = (2 ** (h[5] >> 2)) * ((h[5] & 3) * 2 + 1)
        else:
            chr = ((chr_msb << 8) | h[5]) * 8 * 1024
    else:
        prg, chr = h[4] * 16 * 1024, h[5] * 8 * 1024
    trainer = 512 if h[6] & 0x04 else 0
    offset = 16 + trainer
    expected = offset + prg + chr
    return {
        "system": "NES", "format": "NES 2.0" if nes2 else "iNES 1.0",
        "mapper": mapper, "submapper": submapper if nes2 else None,
        "mirroring": "four-screen" if h[6] & 8 else ("vertical" if h[6] & 1 else "horizontal"),
        "battery": bool(h[6] & 2), "trainer_bytes": trainer,
        "prg_rom_bytes": prg, "chr_rom_bytes": chr,
        "prg_banks_16k": prg // 16384, "chr_banks_8k": chr // 8192,
        "actual_size_bytes": len(data), "header_declared_size_bytes": expected,
        "size_matches_header": len(data) == expected or (nes2 and len(data) > expected),
    }


def inspect(data: bytes | bytearray) -> dict:
    if data[:4] == b"NES\x1a":
        return nes_header(data)
    if len(data) >= 0x150:
        return gb_header(data)
    raise RomError("unknown ROM format (expected Game Boy header or iNES signature)")


def fix_gb_checksums(data: bytearray) -> None:
    if len(data) < 0x150:
        raise RomError("Game Boy image is too short for checksums")
    x = 0
    for b in data[0x134:0x14D]:
        x = (x - b - 1) & 0xFF
    data[0x14D] = x
    total = sum(data) - data[0x14E] - data[0x14F]
    data[0x14E] = (total >> 8) & 0xFF
    data[0x14F] = total & 0xFF


def printable_strings(data: bytes, min_length: int = 4) -> Iterable[tuple[int, bytes]]:
    start = None
    run = bytearray()
    for i, b in enumerate(data):
        if 0x20 <= b <= 0x7E:
            if start is None:
                start = i
            run.append(b)
        else:
            if start is not None and len(run) >= min_length:
                yield start, bytes(run)
            start, run = None, bytearray()
    if start is not None and len(run) >= min_length:
        yield start, bytes(run)


def replace_at(data: bytearray, offset: int, old: bytes, new: bytes, pad: int = 0x00) -> None:
    if not old:
        raise RomError("search string must not be empty")
    if len(new) > len(old):
        raise RomError(f"replacement is {len(new)} bytes; slot is only {len(old)} bytes")
    if offset < 0 or offset + len(old) > len(data):
        raise RomError("replacement range is outside the ROM")
    if data[offset:offset + len(old)] != old:
        raise RomError(f"bytes at 0x{offset:X} do not match the expected original text")
    data[offset:offset + len(old)] = new + bytes([pad]) * (len(old) - len(new))


def make_ips(original: bytes, modified: bytes) -> bytes:
    """Create an IPS patch, including the optional final truncate-size field."""
    records = bytearray()
    i = 0
    limit = min(max(len(original), len(modified)), 0x454F46)
    while i < limit:
        old = original[i] if i < len(original) else None
        new = modified[i] if i < len(modified) else None
        if old == new:
            i += 1
            continue
        start = i
        chunk = bytearray()
        while i < limit and len(chunk) < 0xFFFF:
            old = original[i] if i < len(original) else None
            new = modified[i] if i < len(modified) else None
            if old == new and chunk:
                gap = 0
                while i + gap < limit and gap < 2:
                    aa = original[i + gap] if i + gap < len(original) else None
                    bb = modified[i + gap] if i + gap < len(modified) else None
                    if aa != bb:
                        break
                    gap += 1
                if gap and len(chunk) + gap <= 0xFFFF:
                    chunk.extend(original[i:i + gap])
                    i += gap
                    continue
            if old == new:
                break
            chunk.append(0 if new is None else new)
            i += 1
        if not chunk:
            raise RomError("internal error while creating IPS record")
        if start >= 0x454F46:
            raise RomError("IPS cannot encode offsets at or above 0x454F46")
        records += start.to_bytes(3, "big") + len(chunk).to_bytes(2, "big") + chunk
    # Large ROMs are valid IPS inputs when bytes beyond the format limit
    # are unchanged (or are removed by the final truncate-size field).
    if len(modified) > limit and original[limit:len(modified)] != modified[limit:]:
        raise RomError("IPS cannot encode changed data beyond offset 0x454F45")
    result = b"PATCH" + records + b"EOF"
    if len(modified) != len(original):
        if len(modified) > 0xFFFFFF:
            raise RomError("IPS truncate-size field is limited to 16 MiB")
        result += len(modified).to_bytes(3, "big")
    return result

def apply_ips(source: bytes, patch: bytes) -> bytes:
    if not patch.startswith(b"PATCH"):
        raise RomError("invalid IPS patch signature")
    out = bytearray(source)
    pos = 5
    while True:
        if pos + 3 > len(patch):
            raise RomError("truncated IPS record")
        if patch[pos:pos + 3] == b"EOF":
            pos += 3
            if pos == len(patch):
                return bytes(out)
            if pos + 3 != len(patch):
                raise RomError("invalid trailing data after IPS EOF")
            new_size = int.from_bytes(patch[pos:pos + 3], "big")
            if new_size < len(out):
                del out[new_size:]
            else:
                out.extend(b"\0" * (new_size - len(out)))
            return bytes(out)
        offset = int.from_bytes(patch[pos:pos + 3], "big")
        pos += 3
        if pos + 2 > len(patch):
            raise RomError("truncated IPS length")
        size = int.from_bytes(patch[pos:pos + 2], "big")
        pos += 2
        if size == 0:
            if pos + 3 > len(patch):
                raise RomError("truncated IPS RLE record")
            count = int.from_bytes(patch[pos:pos + 2], "big")
            value = patch[pos + 2]
            pos += 3
            if count == 0:
                raise RomError("zero-length IPS RLE record")
            payload = bytes([value]) * count
        else:
            if pos + size > len(patch):
                raise RomError("truncated IPS payload")
            payload = patch[pos:pos + size]
            pos += size
        end = offset + len(payload)
        if end > len(out):
            out.extend(b"\0" * (end - len(out)))
        out[offset:end] = payload


def cmd_inspect(args: argparse.Namespace) -> None:
    data = read_image(args.rom)
    result = inspect(data)
    result["file"] = str(args.rom)
    print(json.dumps(result, indent=2, ensure_ascii=False))


def cmd_strings(args: argparse.Namespace) -> None:
    data = read_image(args.rom)
    for off, value in printable_strings(data, args.min_length):
        print(f"{off:08X}  {value.decode('ascii')}")


def cmd_replace(args: argparse.Namespace) -> None:
    data = read_image(args.rom)
    old = args.old.encode(args.encoding)
    new = args.new.encode(args.encoding)
    replace_at(data, int(args.offset, 0), old, new, args.pad)
    if data[:4] != b"NES\x1a" and len(data) >= 0x150:
        fix_gb_checksums(data)
    Path(args.output).write_bytes(data)
    print(f"wrote {args.output}; changed fixed-width slot at {args.offset}")


def cmd_ips_create(args: argparse.Namespace) -> None:
    original = Path(args.original).read_bytes()
    modified = Path(args.modified).read_bytes()
    patch = make_ips(original, modified)
    Path(args.patch).write_bytes(patch)
    print(f"wrote {args.patch} ({len(patch)} bytes)")


def cmd_ips_apply(args: argparse.Namespace) -> None:
    source = Path(args.rom).read_bytes()
    patch = Path(args.patch).read_bytes()
    result = apply_ips(source, patch)
    Path(args.output).write_bytes(result)
    print(f"wrote {args.output} ({len(result)} bytes)")


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="n0rec-romtool", description="N0Rec ROM Workshop (GB/GBC + NES)")
    sub = p.add_subparsers(dest="command", required=True)
    q = sub.add_parser("inspect", help="inspect GB/GBC or iNES/NES 2.0 header")
    q.add_argument("rom"); q.set_defaults(func=cmd_inspect)
    q = sub.add_parser("strings", help="list printable ASCII strings with file offsets")
    q.add_argument("rom"); q.add_argument("--min-length", type=int, default=4); q.set_defaults(func=cmd_strings)
    q = sub.add_parser("replace", help="replace fixed-width text at an explicit file offset")
    q.add_argument("rom"); q.add_argument("offset", help="integer offset, e.g. 0x1234")
    q.add_argument("old"); q.add_argument("new"); q.add_argument("-o", "--output", required=True)
    q.add_argument("--encoding", choices=("ascii", "latin-1"), default="ascii")
    q.add_argument("--pad", type=lambda x: int(x, 0), default=0)
    q.set_defaults(func=cmd_replace)
    q = sub.add_parser("ips-create", help="create an IPS patch from original and modified images")
    q.add_argument("original"); q.add_argument("modified"); q.add_argument("-o", "--patch", required=True); q.set_defaults(func=cmd_ips_create)
    q = sub.add_parser("ips-apply", help="apply an IPS patch to an image")
    q.add_argument("rom"); q.add_argument("patch"); q.add_argument("-o", "--output", required=True); q.set_defaults(func=cmd_ips_apply)
    return p


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        args.func(args)
    except (RomError, OSError, UnicodeError, ValueError) as exc:
        print(f"n0rec-romtool: error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
