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
from player_inputs import (
    CONFIGS, HOOK, PLUGINS, RECIPE_HASH, ROOT, TEMPLATE_HASH, digest, files, load, require,
)

NAME = "Nioh2SkillExt-v1.1.0-r2"
BUILDER = "Nioh2SkillExt-Builder.exe"
BUILDER_HASH = "9F737FE84AA44FC2650493EEDAE7ACC2E16449A1CDF0C6126DF9295AD78C9865"
HEADER_HASH = "D758350CB1855A5D07CA7DFA411DA14C3D2291E92B55C9463AEFBACCDE3DC54D"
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


def builder_sources(work):
    # Never copy the build tree, generated includes or game data wholesale.
    source = ROOT / "src" / "Builder"
    verify = source / "verify"
    paths = {n: source / n for n in (
        "archive.cpp", "archive.h", "io.cpp", "io.h", "main.cpp", "builder.rc",
    )}
    paths.update({
        "archive.recipe": ROOT / "data" / "archive.recipe",
        "inputs.h": verify / "inputs.h",
        "Verify.cmd": verify / "Verify.cmd",
        "README.md": verify / "README.md",
        "LICENSE": ROOT / "LICENSE",
    })
    result = {}
    for name, path in paths.items():
        require(path.is_file() and not path.is_symlink() and path.resolve() == path,
                f"unexpected source path: {path}")
        data = path.read_bytes()
        if name in ("archive.recipe", "inputs.h"):
            expected = RECIPE_HASH if name == "archive.recipe" else HEADER_HASH
            require(digest(data) == expected and data == (work / name).read_bytes(),
                    f"release and compiler inputs differ: {name}")
        result["BuilderSource/" + name] = data
    require(BUILDER_HASH.encode("ascii") in result["BuilderSource/Verify.cmd"],
            "verifier does not reference the release builder")
    return result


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
    require(exe.stat().st_size == 2_095_616, "unexpected builder size")
    payload[BUILDER] = exe.read_bytes()
    require(digest(payload[BUILDER]) == BUILDER_HASH, "builder differs from v1.1.0")
    payload.update(builder_sources(player.parent / "builder"))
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
    sums = target.parent / "SHA256SUMS.txt"
    additions = (player / "README.txt", player / "BuilderSource")
    require(not any(os.path.lexists(p) for p in (target, checksum, sums, *additions)),
            "use fresh staging for a release")
    require(all(not p.is_symlink() and not (p.stat().st_file_attributes & 0x400)
                for p in player.rglob("*")), "no links or junctions allowed")
    entries = package_files(player)
    new_files = {n for n in entries if n == "README.txt" or n.startswith("BuilderSource/")}
    require({f.relative_to(player).as_posix() for f in player.rglob("*") if f.is_file()}
            == entries.keys() - new_files, "unexpected player files")
    subprocess.run([player / BUILDER, "--verify", game], check=True, timeout=60)
    (player / "BuilderSource").mkdir()
    for name in sorted(new_files):
        with (player / name).open("xb") as dst:
            dst.write(entries[name])
    digest = archive(target, entries)
    line = f"{digest}  {target.name}"
    with checksum.open("x", encoding="ascii", newline="\n") as dst:
        dst.write(line + "\n")
    with sums.open("x", encoding="ascii", newline="\n") as dst:
        dst.write(f"{line}\n{BUILDER_HASH}  {NAME}/{BUILDER}\n")
    print(line)


if __name__ == "__main__":
    main()
