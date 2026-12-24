"""Package a fresh local build made by build.ps1.

Executes the just-built program. Never pass third-party downloads as staging.
"""
import argparse
import codecs
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from player_inputs import CONFIGS, HOOK, PLUGINS, ROOT, TEMPLATE_HASH, files, load, require

NAME = "Nioh2SkillExt-v1.1.0"
BUILDER = "Nioh2SkillExt-Builder.exe"
NOTICES = (
    ("MinHook and HDE", "minhook/LICENSE.txt"),
    ("Ultimate ASI Loader", "Ultimate-ASI-Loader.LICENSE.txt"),
    ("FunctionHookMinHook", "FunctionHookMinHook.LICENSE.txt"),
    ("injector", "injector.LICENSE.txt"),
    ("miniz", "miniz.LICENSE.txt"),
    ("miniz ZIP", "miniz-zip.LICENSE.txt"),
)


def readme():
    def text(path):
        return (ROOT / path).read_text(encoding="utf-8-sig").rstrip("\n")
    pieces = [text("docs/player_zh.txt"), text("docs/player_en.txt"), text("LICENSE"),
              text("THIRD_PARTY_NOTICES.md")]
    pieces.extend(heading + "\n\n" + text("third_party/" + name) for heading, name in NOTICES)
    full = ("\n\n" + "=" * 72 + "\n\n").join(pieces) + "\n"
    return codecs.BOM_UTF8 + full.replace("\n", "\r\n").encode("utf-8")


def package_files(player):
    specs = files()
    payload = {}
    for name in (*PLUGINS, *CONFIGS):
        row = specs[name]
        if name == HOOK:
            name += ".in"
            row = dict(row, sha256=TEMPLATE_HASH)
        payload["Files/" + name] = load(row, player / "Files" / name)
    loader = "OptionalLoader/version.dll"
    payload[loader] = load(specs["version.dll"], player / loader)
    exe = player / BUILDER
    require(0 < exe.stat().st_size < 5_000_000, "unexpected builder size")
    payload[BUILDER] = exe.read_bytes()
    require(payload[BUILDER][:2] == b"MZ", "missing builder")
    payload["README.txt"] = readme()
    return payload


def archive(out, entries):
    with zipfile.ZipFile(out, "x") as bundle:
        for name, data in sorted(entries.items()):
            entry = zipfile.ZipInfo(f"{NAME}/{name}", (1980, 1, 1, 0, 0, 0))
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            bundle.writestr(entry, data, zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(out) as bundle:
        require(bundle.namelist() == [f"{NAME}/{n}" for n in sorted(entries)], "wrong ZIP layout")
        for name, expected in entries.items():
            require(bundle.read(f"{NAME}/{name}") == expected, "ZIP readback error")
    return hashlib.sha256(out.read_bytes()).hexdigest().upper()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--game", required=True, type=Path)
    args = parser.parse_args()
    player, game = args.player.resolve(), args.game.resolve()
    require(not any(player.is_relative_to(p) for p in (ROOT, game)), "use separate staging")
    target = player.parent / (NAME + ".zip")
    checksum = target.with_suffix(".zip.sha256")
    require(not any(os.path.lexists(p) for p in (target, checksum, player / "README.txt")),
            "use fresh staging for a release")
    entries = package_files(player)
    require(all(not p.is_symlink() and not (p.stat().st_file_attributes & 0x400)
                for p in player.rglob("*")), "no links or junctions allowed")
    require({f.relative_to(player).as_posix() for f in player.rglob("*") if f.is_file()}
            == entries.keys() - {"README.txt"}, "unexpected player files")
    subprocess.run([player / BUILDER, "--verify", game], check=True, timeout=60)
    with (player / "README.txt").open("xb") as dst:
        dst.write(entries["README.txt"])
    digest = archive(target, entries)
    line = f"{digest}  {target.name}"
    with checksum.open("x", encoding="ascii", newline="\n") as dst:
        dst.write(line + "\n")
    print(line)


if __name__ == "__main__":
    main()
