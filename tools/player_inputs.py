"""Validate a local release build and separate game-dependent match fields.

The original seven binaries and the three generated archives stay local.
Only a zero-filled template of Hook23 is copied into the player package.
"""
import argparse
from collections import Counter
import csv
import hashlib
import os
from pathlib import Path
import re
import stat

ROOT = Path(__file__).resolve().parents[1]
INPUT = ROOT / "src" / "01_Hook23"
WIDTH = 55
HOOK = "Nioh2Hook23.asi"
ARCHIVE = "mods/Nioh2SkillExt/archive/archive_00.lnk"
RECIPE_HASH = "FEB2B0592958126BA97CEF19BE39CAC1FDCB89368F0BAED603541B04D477812C"
TEMPLATE_HASH = "9F918036321CF016124D01C8FE20D425997469D4F1A5F1889AD6E364DD3BC963"
ARCHIVES = ("archive_00.lnk", "lfm_order_00.bin", "load_inf_00.bin")
PLUGINS = (HOOK, "Nioh2LexRedirect.asi", "Nioh2Menu_v2.asi", "Nioh2PoolFix.asi",
           "Nioh2PoolPatch_v6.asi", "Nioh2Redirect.asi", "Nioh2StancePatch_v2.asi")
CONFIGS = ("Nioh2Menu_v2.txt", "Nioh2PoolPatch_v3b.ini", "Nioh2StancePatch_v2.ini")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest().upper()


def read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def files():
    rows = read_rows(ROOT / "data" / "files.csv")
    require(Counter(r["kind"] for r in rows) == {"input": 4, "output": 13, "loader": 1},
            "bad release list")
    table = {}
    for r in rows:
        name = r["path"]
        require(re.fullmatch(r"[a-zA-Z0-9_./]+", name) and all(
            p not in ("", ".", "..") for p in name.split("/")), "unsafe file name")
        require(name not in table and re.fullmatch("[0-9A-F]{64}", r["sha256"]),
                "invalid manifest row")
        table[name] = r
    allowed = {
        "input": {"nioh2.exe", *("archive/" + n for n in ARCHIVES)},
        "output": {*PLUGINS, *CONFIGS, *("mods/Nioh2SkillExt/archive/" + n for n in ARCHIVES)},
        "loader": {"version.dll"},
    }
    for kind, expected in allowed.items():
        require({k for k in table if table[k]["kind"] == kind} == expected, f"wrong {kind} names")
    return table


def check(row, data):
    require(len(data) == int(row["size"]) and digest(data) == row["sha256"],
            f"release hash mismatch for {row['path']}")
    return data


def load(row, path):
    with path.open("rb") as stream:
        info = os.fstat(stream.fileno())
        size = int(row["size"])
        require(stat.S_ISREG(info.st_mode) and info.st_size == size, f"bad length: {path}")
        return check(row, stream.read(size + 1))


def split_hook(plugin, archive):
    offsets = []
    for file, fields in (("routes.csv", ("original_offset", "fork_offset")),
                         ("early.csv", ("signature_offset",)), ("selector.csv", ("start_offset",))):
        for row in read_rows(INPUT / file):
            offsets.extend(int(row[k]) for k in fields if row[k])
    require(len(offsets) == 768 and all(0 <= i <= len(archive) - WIDTH for i in offsets),
            "invalid local match fields")
    records = [archive[i:i + WIDTH] for i in offsets]
    sources = dict(zip(records, offsets, strict=True))
    changes = []
    for data, src in sources.items():
        for match in re.finditer(re.escape(data), plugin):
            changes.append((match.start(), src))
    require(Counter(plugin[i:i + WIDTH] for i, _ in changes) == Counter(records),
            "unmatched input field or unexpected binary")
    changes.sort()
    last = 0
    result = bytearray(plugin)
    for i, _ in changes:
        require(i >= last and i + WIDTH <= len(result), "overlapping match fields")
        result[i:i + WIDTH] = bytes(WIDTH)
        last = i + WIDTH
    template = bytes(result)
    require(not any(data in template for data in sources), "retained input field")
    for i, src in changes:
        result[i:i + WIDTH] = archive[src:src + WIDTH]
    require(result == plugin, "Hook23 reconstruction failed")
    return template, changes


def write_new(path, data):
    with path.open("xb") as f:
        f.write(data)


def prepare(plugins, archive, work, player, loader):
    table = files()
    require(work.resolve() != player.resolve() and all(
        p.parent.is_dir() and not os.path.lexists(p) for p in (work, player)),
        "choose two distinct new build folders under an existing directory")
    data = load(table[ARCHIVE], archive)
    binaries = {}
    for name, row in table.items():
        if row["kind"] == "output" and "/" not in name:
            source = plugins if name.endswith(".asi") else ROOT / "config"
            binaries[name] = load(row, source / name)
    require(len(binaries) == 10, "missing runtime files")
    template, fields = split_hook(binaries.pop(HOOK), data)
    require(digest(template) == TEMPLATE_HASH, "wrong template")
    binaries[HOOK + ".in"] = template
    recipe = (ROOT / "data" / "archive.recipe").read_bytes()
    require(digest(recipe) == RECIPE_HASH, "recipe hash mismatch")
    header = ["// Generated by tools/player_inputs.py. No game records.",
              "constexpr File manifest[] = {"]
    for name, r in table.items():
        header.append(f'    {{L"{name}", {int(r["size"])}, "{r["sha256"]}"}},')
    header += [f'    {{L"{HOOK}.in", {len(template)}, "{digest(template)}"}},',
               "};", "constexpr Field fields[] = {"]
    header += [f"    {{{dst}, {src}}}," for dst, src in fields]
    header += ["};", "static_assert(std::size(fields) == 768);",
               f'constexpr char recipeHash[] = "{RECIPE_HASH}";', ""]
    if loader:
        loader_bytes = load(table["version.dll"], loader)
    work.mkdir()
    player.mkdir()
    write_new(work / "inputs.h", "\n".join(header).encode("ascii"))
    write_new(work / "archive.recipe", recipe)
    (player / "Files").mkdir()
    for name, content in binaries.items():
        write_new(player / "Files" / name, content)
    if loader:
        (player / "OptionalLoader").mkdir()
        write_new(player / "OptionalLoader" / "version.dll", loader_bytes)
    print(f"Validated 7 plugins and 3 configs. Removed {len(fields)} match fields "
          f"({len(fields) * WIDTH} bytes). Template SHA256 {digest(template)}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("plugins", "archive", "work", "player", "loader"):
        parser.add_argument("--" + name, type=Path, required=name != "loader")
    prepare(**vars(parser.parse_args()))


if __name__ == "__main__":
    main()
