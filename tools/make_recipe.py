"""Derive record edits from two local, uncompressed Steam archives.

This developer utility writes only the text recipe. It checks all blocks and
never opens either archive for writing. Review changes before sharing.
"""
import argparse
from collections import Counter
from difflib import SequenceMatcher
import hashlib
from pathlib import Path
import struct

BASE = "18520e3b31b32b1f2c508f8567fa66cb21f843fda92776903c3af9d43cf969e5"
WEAPONS = (*range(290, 295), *range(296, 302))
STRIDES = (0, 176, 128, 64)


def check(ok, message):
    if not ok:
        raise ValueError(message)


def word(b, i):
    return struct.unpack_from("<H", b, i)[0]


def blocks(b):
    check(b[:4] == b"K300" and struct.unpack_from("<Q", b, 8)[0] == 520, "wrong directory")
    check(struct.unpack_from("<Q", b, 16)[0] == len(b), "file length")
    last = 521 * 32
    for i in range(520):
        start, n, m, flags = struct.unpack_from("<4Q", b, (i + 1) * 32)
        check(start == (last + 2047) // 2048 * 2048 and n == m and not flags, f"block {i}")
        check(start + n <= len(b) and not any(b[last:start]), "alignment")
        last = start + n
        yield b[start:last]
    check(len(b) == (last + 2047) // 2048 * 2048 and not any(b[last:]), "trailing data")


def sections(block):
    check(struct.unpack_from("<I", block)[0] == 7, "expected a seven-section table")
    end = 60
    result = []
    for start, length in struct.iter_unpack("<II", block[4:60]):
        check(start == end, "section gap")
        end += length
        result.append(block[start:end])
    check(end == len(block), "section ends outside block")
    return result


def rows(t):
    n = word(t, 4)
    start = (48 + n * 2 + 15) & -16
    check(not any(t[48 + n * 2:start]), "row directory padding")
    result = []
    for i in range(n):
        length = word(t, 48 + 2 * i)
        r = t[start:start + length]
        start += length
        heads = word(r, 0)
        prefix = struct.unpack_from(f"<{heads}H", r, 2)
        k = 2 + heads * 2
        count = word(r, k)
        refs = struct.unpack_from(f"<{count}H", r, k + 2)
        used = k + 2 + 2 * count
        tail = length - ((used + 15) & -16)
        check(length % 16 == 0 and not any(r[used:]) and (not tail or i == n - 1),
              "unexpected row padding")
        result.append((prefix, refs))
    check(start == len(t), "row data length")
    return result, tail


def row_edits(old, new):
    for tag, a, b, c, d in SequenceMatcher(None, old, new, autojunk=False).get_opcodes():
        if tag == "equal":
            yield -(a + 1)
            yield b - a
        elif tag != "delete":
            yield from new[c:d]


def edit_records(table, old, new, stats):
    size = STRIDES[table]
    check(len(new) >= len(old) and not (len(new) % size or len(old) % size), "record count")
    source = [old[i:i + size] for i in range(0, len(old), size)]
    original = len(source)
    exact = {}
    index = {}
    # Use the same action ID, skill ID or an unchanged part of the condition
    # to find likely parents. A deterministic tie-break keeps recipes stable.
    cuts = ((15, 55), (0, 10), (10, 20), (20, 28), (28, 36), (44, 50),
            (20, 22), (44, 48), (16, 24), (6, 15), (24, 50), (32, 48))

    def remember(i, rec):
        exact.setdefault(rec, i)
        if size == 64:
            for start, end in cuts:
                k = (start, rec[start:end])
                if k not in index:
                    index[k] = [i, i]
                else:
                    index[k][1] = i

    for i, rec in enumerate(source):
        remember(i, rec)
    for j in range(0, len(new), size):
        rec = new[j:j + size]
        i = j // size
        if i < original and rec == source[i]:
            continue
        base = exact.get(rec)
        if base is None:
            if size != 64:
                candidates = range(len(source))
            else:
                ids = {len(source) - 1}
                if i < original:
                    ids.add(i)
                for start, end in cuts:
                    ids.update(index.get((start, rec[start:end]), ()))
                candidates = sorted(ids)
            base = min(candidates, key=lambda k: sum(x != y for x, y in zip(source[k], rec)))
        changes = [(k, val) for k, val in enumerate(rec) if val != source[base][k]]
        stats[(table, len(changes))] += 1
        yield " ".join(["D", str(table), str(i), str(base), *(f"{k} {v}" for k, v in changes)])
        if i >= original:
            remember(i, rec)
            source.append(rec)


def make_recipe(before, after, stats):
    check(hashlib.sha256(before).hexdigest() == BASE, "unsupported base archive")
    check(before[:16] == after[:16] and before[24:32] == after[24:32], "unsupported header")
    yield "N2SE 1"
    for block, (old, new) in enumerate(zip(blocks(before), blocks(after), strict=True)):
        if block not in WEAPONS:
            check(old == new, f"unexpected change outside the weapon blocks at {block}")
            continue
        x, y = sections(old), sections(new)
        check(x[4:] == y[4:] and x[0][16:48] == y[0][16:48], "unexpected section changes")
        native, _ = rows(x[0])
        target, extra = rows(y[0])
        yield f"B {block} {extra}"
        for section in (1, 2, 3):
            yield from edit_records(section, x[section], y[section], stats)
        next_event = len(x[2]) // 128
        for i, (prefix, ids) in enumerate(target):
            if i < len(native):
                old_prefix, old_ids = native[i]
                check(old_prefix == prefix, "unsupported change to event indices")
                if old_ids == ids:
                    continue
                n = 0
            else:
                old_ids = ()
                n = len(prefix)
                check(prefix == tuple(range(next_event, next_event + n)), "new event indices")
                next_event += n
            check(all(slot < len(y[3]) // 64 for slot in ids), "condition index")
            yield " ".join(["R", str(i), str(n), *map(str, row_edits(old_ids, ids))])
        check(next_event * 128 == len(y[2]) and len(target) * 176 == len(y[1]), "row count")
        yield "E"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path, help="original archive_00.lnk")
    parser.add_argument("modified", type=Path, help="locally edited archive_00.lnk")
    parser.add_argument("output", type=Path, help="new .recipe path")
    args = parser.parse_args()
    if args.output.suffix != ".recipe":
        parser.error("write a new .recipe file")
    stats = Counter()
    blob = ("\n".join(make_recipe(args.original.read_bytes(), args.modified.read_bytes(), stats)) + "\n").encode("ascii")
    with args.output.open("xb") as dst:
        dst.write(blob)
    print(f"{hashlib.sha256(blob).hexdigest()}  {args.output.name} ({len(blob)} bytes)")
    for t in (1, 2, 3):
        counts = {n: v for (table, n), v in sorted(stats.items()) if table == t}
        print(f"table {t}, number of changed fields per clone: {counts}")


if __name__ == "__main__":
    main()
