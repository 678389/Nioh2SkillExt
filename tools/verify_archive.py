"""Offline archive.recipe v1 verifier for the Steam 1.28.8.0 data set.

The CLI pins all input and output bytes. For custom recipes, import rebuild()
and pass in a mapping of local file names to bytes and the recipe as bytes.
No module-level I/O, game process, external package or compiler is required.
"""
from __future__ import annotations

import argparse
from collections.abc import Iterator, Mapping
from contextlib import ExitStack
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys

ARCHIVE, LOAD, ORDER = "archive_00.lnk", "load_inf_00.bin", "lfm_order_00.bin"
INPUT = {
    ARCHIVE: (48209920, "18520E3B31B32B1F2C508F8567FA66CB21F843FDA92776903C3AF9D43CF969E5"),
    LOAD: (6244, "1C98B18544E4B7EBE3F91FE3026F9BF758E88A625953CC9B6F6629D8E86675D1"),
    ORDER: (40718, "B2C5212018C034DCDFDA8A12E598ADD2DF65395DFB5441604E76332582343731"),
}
OUTPUT = {
    ARCHIVE: (53135360, "E9B01EAF603C98439056850A01608A95552F5E456AFF5C08B567A4ECE54809AF"),
    LOAD: (6244, "1790B3E3A5F9BE622C1E1C5FE027830D7E049D352A2404065DC0B93B9D09E68A"),
    ORDER: INPUT[ORDER],
}
RECIPE = (1874133, "FEB2B0592958126BA97CEF19BE39CAC1FDCB89368F0BAED603541B04D477812C")
ROOT = Path(__file__).resolve().parents[1]
COUNT = 520
ACTIONS = 518  # Last two directory entries are opaque payloads.
WEAPONS = (290, 291, 292, 293, 294, 296, 297, 298, 299, 300, 301)
WIDTHS = (176, 128, 64)
PAGE = 2048
DIRECTORY = struct.Struct("<4Q")
LOAD_ENTRY = struct.Struct("<3I")
SECTION = struct.Struct("<2I")
HEADER = struct.Struct("<4sIQQQ")
MAX16 = 65535
Command = tuple[str, list[int]]
Plan = dict[int, tuple[int, list[Command]]]
Row = tuple[tuple[int, ...], tuple[int, ...]]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def aligned(n: int, unit: int = 16) -> int:
    return (n + unit - 1) // unit * unit


def pad(data: bytearray, unit: int = 16) -> None:
    data.extend(bytes(-len(data) % unit))


def verified(data: bytes, expected: tuple[int, str], name: str) -> bytes:
    require(len(data) == expected[0], f"{name}: wrong size")
    require(sha256(data).hexdigest().upper() == expected[1], f"{name}: SHA-256 mismatch")
    return data


def read_verified(path: Path, expected: tuple[int, str]) -> bytes:
    require(path.is_file() and path.stat().st_size == expected[0], f"{path}: missing or wrong size")
    with path.open("rb") as stream:
        return verified(stream.read(expected[0] + 1), expected, path.name)


@dataclass
class Stats:
    blocks: int = 0
    rows: int = 0
    events: int = 0
    references: int = 0


def directory(archive: bytes, load: bytes) -> Iterator[tuple[int, bytes]]:
    """Validate both directories, including padding and the two non-action blocks."""
    start = aligned(HEADER.size + COUNT * DIRECTORY.size, PAGE)
    require(len(archive) >= start, "short directory")
    require(HEADER.unpack_from(archive) == (b"K300", 0, COUNT, len(archive), PAGE), "bad K300 header")
    require(len(load) == 4 + COUNT * LOAD_ENTRY.size and
            struct.unpack_from("<I", load)[0] == COUNT, "bad load header")
    require(not any(archive[32 * (COUNT + 1):start]), "nonzero directory padding")
    for index in range(COUNT):
        offset, size, duplicate, reserved = DIRECTORY.unpack_from(archive, 32 * (index + 1))
        require(offset == start and size > 0 and size == duplicate and reserved == 0,
                f"directory entry {index}")
        require(LOAD_ENTRY.unpack_from(load, 4 + 12 * index) == (index, size, 0x2E2E0000),
                f"load entry {index}")
        end = offset + size
        start = aligned(end, PAGE)
        require(start <= len(archive) and not any(archive[end:start]), f"block {index} bounds")
        yield index, archive[offset:end]
    require(start == len(archive), "trailing data")


def read_list(row: bytes, pos: int, limit: int) -> tuple[tuple[int, ...], int]:
    require(pos + 2 <= len(row), "missing row count")
    count = struct.unpack_from("<H", row, pos)[0]
    pos += 2
    require(pos + count * 2 <= len(row), "row overflow")
    values = struct.unpack_from(f"<{count}H", row, pos)
    require(all(v < limit for v in values), "row index out of range")
    return values, pos + count * 2


def parse_block(block: bytes, stats: Stats) -> tuple[list[bytes], list[Row]]:
    require(len(block) >= 60 and struct.unpack_from("<I", block)[0] == 7, "bad section header")
    sections = []
    cursor = 60
    for i in range(7):
        offset, size = SECTION.unpack_from(block, 4 + i * SECTION.size)
        require(offset == cursor and offset + size <= len(block), f"section {i} bounds")
        cursor += size
        sections.append(block[offset:cursor])
    require(cursor == len(block), "trailing block data")
    header = sections[0]
    require(len(header) >= 48, "short row header")
    size, actions, width1, events, width2, conditions, refs = struct.unpack_from("<I6H", header)
    require(size + 16 == len(header) and (width1, width2) == WIDTHS[:2], "row header")
    for part, count, width in zip(sections[1:4], (actions, events, conditions), WIDTHS):
        require(len(part) == count * width, "record table length")
    end = 48 + actions * 2
    pos = aligned(end)
    require(pos <= len(header) and not any(header[end:pos]), "row length array")
    rows = []
    seen = []
    total = 0
    for idx, length in enumerate(struct.unpack_from(f"<{actions}H", header, 48)):
        require(length % 16 == 0 and pos + length <= len(header), f"row {idx} length")
        row = header[pos:pos + length]
        event_ids, next_pos = read_list(row, 0, events)
        ids, used = read_list(row, next_pos, conditions)
        require(not any(row[used:]) and (idx + 1 == actions or aligned(used) == length),
                f"row {idx} padding")
        rows.append((event_ids, ids))
        total += len(ids)
        seen.extend(event_ids)
        pos += length
    require(pos == len(header) and refs == total, "condition reference totals")
    # Original event references form a permutation, not necessarily sorted.
    require(sorted(seen) == list(range(events)), "event references")
    stats.blocks += 1
    stats.rows += actions
    stats.events += events
    stats.references += total
    return sections, rows


def parse_recipe(data: bytes) -> Plan:
    """Parse decimal instructions only. Row and record bounds are checked on application."""
    require(0 < len(data) <= 16 * 1024 * 1024, "recipe size")
    lines = data.decode("ascii").replace("\r\n", "\n").removesuffix("\n").split("\n")
    require(lines and lines[0] == "N2SE 1", "wrong recipe version")
    blocks = {}
    active = None
    previous = -1
    for line_no, line in enumerate(lines[1:], 2):
        error = f"invalid recipe line {line_no}"
        require(0 < len(line) <= 65536, error)
        op, *args = line.split(" ")
        require(all(re.fullmatch(r"0|-?[1-9][0-9]{0,4}", v) for v in args), error)
        nums = [int(v) for v in args]
        require(all(-MAX16 <= v <= MAX16 for v in nums), error)
        if op == "B":
            require(active is None and len(nums) == 2, error)
            index, tail = nums
            require(previous < index < ACTIONS and tail >= 0 and tail % 16 == 0, error)
            active = []
            blocks[index] = (tail, active)
            previous = index
        elif op == "E":
            require(active is not None and not nums, error)
            active = None
        else:
            require(active is not None, error)
            if op == "D":
                require(len(nums) >= 3 and len(nums) % 2 == 1 and nums[0] in (1, 2, 3)
                        and min(nums) >= 0, error)
            else:
                require(op == "R" and len(nums) >= 2 and min(nums[:2]) >= 0, error)
            active.append((op, nums))
    require(active is None and bool(blocks), "incomplete or empty recipe")
    return blocks


def expand(tokens: list[int], original: tuple[int, ...], bound: int) -> tuple[int, ...]:
    result = []
    it = iter(tokens)
    for value in it:
        if value < 0:
            first = -value - 1
            size = next(it, 0)
            require(size > 0 and first + size <= len(original), "row copy out of bounds")
            require(len(result) + size <= MAX16, "row expansion overflow")
            result.extend(original[first:first + size])
        else:
            require(value < bound, "condition index out of bounds")
            require(len(result) < MAX16, "row expansion overflow")
            result.append(value)
    return tuple(result)


def rebuild_block(parts: list[bytes], rows: list[Row], tail: int, commands: list[Command]) -> bytes:
    tables = [bytearray(x) for x in parts[1:4]]
    written = set()
    replacements = {}
    for op, nums in commands:
        if op == "R":
            idx, extra, *tokens = nums
            require(idx not in replacements, "duplicate row")
            replacements[idx] = (extra, tokens)
            continue
        table_id, dest, base, *changes = nums
        key = (table_id, dest)
        require(key not in written, "duplicate record")
        written.add(key)
        width = WIDTHS[table_id - 1]
        table = tables[table_id - 1]
        origin = parts[table_id]
        require(dest < MAX16 and dest * width <= len(table) and base * width < len(table),
                "record source or destination out of bounds")
        # A reference into the original prefix must ignore earlier substitutions.
        source = origin if base * width < len(origin) else table
        record = bytearray(source[base * width:(base + 1) * width])
        edited = set()
        for off, value in zip(changes[::2], changes[1::2]):
            require(off < width and value <= 255 and off not in edited, "invalid byte edit")
            record[off] = value
            edited.add(off)
        table[dest * width:(dest + 1) * width] = record

    actions, events, conditions = [len(t) // w for t, w in zip(tables, WIDTHS)]
    next_event = len(parts[2]) // WIDTHS[1]
    result = list(rows)
    changed_refs = 0
    for idx, (extra, tokens) in replacements.items():
        require(idx <= len(result) and idx < actions, "row destination out of bounds")
        if idx < len(rows):
            prefix, original = rows[idx]
            require(extra == 0, "cannot extend an existing event prefix")
            result[idx] = (prefix, expand(tokens, original, conditions))
        else:
            require(next_event + extra <= events, "too many appended events")
            result.append((tuple(range(next_event, next_event + extra)), expand(tokens, (), conditions)))
            next_event += extra
        changed_refs += len(result[idx][1])
        require(changed_refs <= MAX16, "reference count overflow")
    require(len(result) == actions and next_event == events, "missing row or event references")

    head = bytearray(parts[0][:48])
    head.extend(bytes(2 * actions))
    pad(head)
    refs = 0
    for i, (prefix, indices) in enumerate(result):
        row_start = len(head)
        for values in (prefix, indices):
            head.extend(struct.pack(f"<{1 + len(values)}H", len(values), *values))
        pad(head)
        if i == actions - 1:
            head.extend(bytes(tail))
        size = len(head) - row_start
        refs += len(indices)
        require(size <= MAX16 and refs <= MAX16, "row length or reference count overflow")
        struct.pack_into("<H", head, 48 + i * 2, size)
    struct.pack_into("<I", head, 0, len(head) - 16)
    for offset, count in ((4, actions), (8, events), (12, conditions), (14, refs)):
        struct.pack_into("<H", head, offset, count)

    block = bytearray(60)
    struct.pack_into("<I", block, 0, 7)
    for i, part in enumerate((head, *tables, *parts[4:])):
        SECTION.pack_into(block, 4 + i * SECTION.size, len(block), len(part))
        block.extend(part)
    return bytes(block)


def rebuild(files: Mapping[str, bytes], recipe: bytes) -> dict[str, bytes]:
    """Pure transform with structural checks. Intentionally no release hash policy."""
    return _apply(files, parse_recipe(recipe))


def _apply(files: Mapping[str, bytes], plan: Plan) -> dict[str, bytes]:
    source = files[ARCHIVE]
    load = bytearray(files[LOAD])
    archive = bytearray(source[:aligned(32 * (COUNT + 1), PAGE)])
    before = Stats()
    for idx, block in directory(source, files[LOAD]):
        if idx < ACTIONS:
            try:
                parts, rows = parse_block(block, before)
                if idx in plan:
                    block = rebuild_block(parts, rows, *plan[idx])
            except ValueError as exc:
                raise ValueError(f"block {idx}: {exc}") from exc
        DIRECTORY.pack_into(archive, 32 * (idx + 1), len(archive), len(block), len(block), 0)
        struct.pack_into("<I", load, 8 + idx * 12, len(block))
        archive.extend(block)
        pad(archive, PAGE)
    struct.pack_into("<Q", archive, 16, len(archive))
    return {ARCHIVE: bytes(archive), LOAD: bytes(load), ORDER: files[ORDER]}


def audit(files: Mapping[str, bytes]) -> Stats:
    stats = Stats()
    for idx, block in directory(files[ARCHIVE], files[LOAD]):
        if idx < ACTIONS:
            try:
                parse_block(block, stats)
            except ValueError as exc:
                raise ValueError(f"block {idx}: {exc}") from exc
    return stats


def write_new(out: Path, result: Mapping[str, bytes], source: Path) -> None:
    """Exclusively create a new destination after all in-memory checks."""
    target = out.resolve()
    source = source.resolve()
    protected = [ROOT, source]
    if source.name.lower() == "archive" and source.parent.name.lower() == "nioh2":
        protected.append(source.parent)
    require(not any(target.is_relative_to(path) for path in protected),
            "output must be outside the repository and source game")
    require(not out.is_symlink() and not out.exists(), "output already exists")
    # Never remove pre-existing files. Undo only our exclusive creations on error.
    with ExitStack() as rollback:
        target.mkdir(exist_ok=False)
        rollback.callback(target.rmdir)
        for name in OUTPUT:
            path = target / name
            with path.open("xb") as stream:
                rollback.callback(path.unlink, missing_ok=True)
                stream.write(result[name])
            read_verified(path, OUTPUT[name])
        rollback.pop_all()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--source", type=Path, required=True, help="original Steam archive directory")
    parser.add_argument("--out", type=Path,
                        help="new directory under an existing parent outside the game and repository")
    parser.add_argument("--recipe", type=Path, default=ROOT / "data" / "archive.recipe")
    args = parser.parse_args(argv)
    try:
        recipe = read_verified(args.recipe, RECIPE)
        plan = parse_recipe(recipe)
        require(tuple(plan) == WEAPONS, "unexpected weapon set")
        inputs = {name: read_verified(args.source / name, pin) for name, pin in INPUT.items()}
        result = _apply(inputs, plan)
        stats = audit(result)
        for name, pin in OUTPUT.items():
            verified(result[name], pin, name)
        if args.out is not None:
            write_new(args.out, result, args.source)
        for name, pin in OUTPUT.items():
            print(pin[1], name)
        print(f"PASS {COUNT} entries, {stats.blocks} action blocks, {len(WEAPONS)} rebuilt, "
              f"{stats.rows} rows, {stats.events} event indices, {stats.references} condition indices")
        if args.out is not None:
            print("Verified all three files on disk.")
        else:
            print("Verified in memory. No files written.")
        return 0
    except (ValueError, OSError, struct.error) as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
