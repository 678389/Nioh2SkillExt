"""End-to-end test of a *locally built* player ZIP on Windows.

Run via build.ps1 -Test -Player. All copies and test writes are confined to
a temporary folder beside the new package. Never run against an untrusted ZIP.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from package import NAME, BUILDER, package_files
from player_inputs import CONFIGS, HOOK, PLUGINS, files, load, require, digest


BUILDER_SOURCE = (
    "archive.cpp", "archive.h", "archive.recipe", "builder.rc", "inputs.h",
    "io.cpp", "io.h", "LICENSE", "main.cpp", "README.md", "Verify.cmd",
)


def tree(root):
    return {p.relative_to(root).as_posix(): digest(p.read_bytes())
            for p in root.rglob("*") if p.is_file()}


def verify_builder_source(player, root):
    # Only call this after comparing every ZIP member with the local build.
    scratch = root / "Compiler temp \u6d4b\u8bd5 (x64) & !"
    scratch.mkdir()
    (scratch / "keep.txt").write_bytes(b"existing temp file")
    env = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
    cmd = Path(os.environ["SystemRoot"]) / "System32" / "cmd.exe"

    def verify(copy, label, code, statuses):
        before = tree(copy)
        paths = set(copy.rglob("*"))
        # Keep paths out of the command line interpreted by cmd.exe.
        result = subprocess.run([cmd, "/d", "/v:off", "/c", r".\Verify.cmd", "--batch"],
                                cwd=copy / "BuilderSource", env=env, stdin=subprocess.DEVNULL,
                                capture_output=True, timeout=120)
        reported = re.findall(rb"(?m)^(PASS|MISMATCH|ERROR|UNVERIFIED)\b", result.stdout)
        require(result.returncode == code and len(reported) == 1 and reported[0] in statuses,
                f"{label}: unexpected verifier result {result.returncode}: "
                f"{result.stdout!r} {result.stderr!r}")
        require(set(copy.rglob("*")) == paths and tree(copy) == before,
                f"{label}: verifier changed the package")

    verify(player, "original builder", 0, (b"PASS",))
    first_run = tree(scratch)
    require(first_run.get("keep.txt") == digest(b"existing temp file"), "verifier changed a temp file")

    damaged = shutil.copytree(player, root / "Damaged EXE")
    exe = damaged / BUILDER
    data = exe.read_bytes()
    exe.write_bytes(bytes([data[0] ^ 1]) + data[1:])
    verify(damaged, "damaged builder EXE", 1, (b"MISMATCH",))

    changed = shutil.copytree(player, root / "Changed resource")
    resource = changed / "BuilderSource" / "builder.rc"
    data = resource.read_bytes()
    description = b"Nioh2SkillExt Offline Builder"
    require(data.count(description) == 1, "expected one builder resource description")
    resource.write_bytes(data.replace(description, b"Nioh2SkillExt Offline BuildeX"))
    verify(changed, "changed resource description", 1, (b"MISMATCH",))

    missing = shutil.copytree(player, root / "Missing EXE")
    (missing / BUILDER).unlink()
    verify(missing, "missing builder EXE", 2, (b"ERROR", b"UNVERIFIED"))
    incomplete = shutil.copytree(player, root / "Missing source")
    (incomplete / "BuilderSource" / "inputs.h").unlink()
    verify(incomplete, "missing inputs.h", 2, (b"UNVERIFIED",))
    require(first_run.items() <= tree(scratch).items(), "verifier changed first-run temp files")
    print("PASS offline BuilderSource rebuild, special paths and TEMP, changed EXE and resource, missing EXE and header")


def test(bundle, game):
    specs = files()
    sources = {p: r for p, r in specs.items() if r["kind"] == "input"}
    outputs = {p: r["sha256"] for p, r in specs.items() if r["kind"] == "output"}
    for name, row in sources.items():
        load(row, game / name)
    require(not bundle.is_relative_to(game), "tests must run outside the game folder")
    expected = package_files(bundle.parent / "player")
    members = {f"Files/{name}" for name in (*PLUGINS, *CONFIGS)}
    members.remove("Files/" + HOOK)
    members.update({"Files/" + HOOK + ".in", "OptionalLoader/version.dll", "README.txt", BUILDER})
    members.update(f"BuilderSource/{name}" for name in BUILDER_SOURCE)
    require(len(expected) == 24 and expected.keys() == members and bundle.name == NAME + ".zip",
            "wrong distribution")
    first = f"{digest(bundle.read_bytes())}  {bundle.name}\n"
    second = f"{digest(expected[BUILDER])}  {NAME}/{BUILDER}\n"
    require(bundle.with_suffix(".zip.sha256").read_bytes() == first.encode("ascii"),
            "wrong ZIP checksum file")
    require((bundle.parent / "SHA256SUMS.txt").read_bytes() == (first + second).encode("ascii"),
            "wrong ZIP or EXE checksum")
    with TemporaryDirectory(prefix="offline 中文 ", dir=bundle.parent) as stage:
        root = Path(stage)
        player = root / "Extracted (x64) & !"
        with zipfile.ZipFile(bundle) as z:
            # Derive destinations from checked names, never from arbitrary ZIP paths.
            require(z.namelist() == [f"{NAME}/{n}" for n in sorted(expected)], "unexpected members")
            for name, data in expected.items():
                info = z.getinfo(f"{NAME}/{name}")
                require(info.file_size == len(data) and z.read(info) == data, "zip differs from local build")
                path = player / name
                path.parent.mkdir(exist_ok=True, parents=True)
                with path.open("xb") as f:
                    f.write(data)

        verify_builder_source(player, root)
        exe = player / BUILDER
        ready = player / "ReadyToInstall"
        package = tree(player)

        def run(mode="--build", path=game, want=0):
            result = subprocess.run([exe, mode, path], capture_output=True, timeout=60,
                                    text=True, encoding="utf-8", cwd=root)
            if want is not None:
                require(result.returncode == want,
                        f"unexpected result {result.returncode}: {result.stdout} {result.stderr}")
            return result.returncode

        run("--help-invalid", want=2)
        run("--verify")
        require(tree(player) == package, "verification changed the package")
        fake = root / "empty"
        fake.mkdir()
        run(path=fake, want=1)
        with (fake / "nioh2.exe").open("xb") as f:
            f.truncate(int(sources["nioh2.exe"]["size"]))
        run(path=fake, want=1)
        require(not ready.exists(), "invalid game accepted")
        run("--check-install", path=fake, want=1)

        damage_cases = [HOOK + ".in", *CONFIGS, "Nioh2Redirect.asi", "Nioh2PoolPatch_v6.asi"]
        for name in damage_cases:
            p = player / "Files" / name
            good = p.read_bytes()
            p.write_bytes(bytes([good[0] ^ 1]) + good[1:])
            run(want=1)
            require(not ready.exists(), "corrupt file accepted")
            p.write_bytes(good)
        missing = player / "Files" / CONFIGS[0]
        missing.unlink()
        run(want=1)
        missing.write_bytes(expected["Files/" + CONFIGS[0]])
        require(tree(player) == package, "files changed after refusal")
        ready.mkdir()
        (ready / "keep.txt").write_text("existing file")
        run(want=1)
        require((ready / "keep.txt").read_text() == "existing file", "existing output lost")
        ready.rename(root / "preserved")

        run()
        require(tree(ready) == outputs, "13-file output mismatch")
        run(want=1)
        require(tree(ready) == outputs, "repeat build changed existing files")
        run("--verify")
        ready.rename(root / "verified")
        require(tree(player) == package, "unexpected package changes")

        # Neither run may replace the other. A losing rename can leave its own
        # uniquely named staging folder, which lives entirely under this test.
        with ThreadPoolExecutor(max_workers=2) as workers:
            codes = list(workers.map(lambda _: run(want=None), range(2)))
        require(sorted(codes) == [0, 1] and tree(ready) == outputs, "concurrent build failed")
        print(f"PASS player ZIP, Unicode path, read-only verify, missing/wrong game, {len(damage_cases)} corrupt and "
              "1 missing component, existing folder, rerun, concurrent builds")

        # Simulate the documented manual steps without launching the game.
        for upgrade in (False, True):
            mock = root / ("upgrade" if upgrade else "fresh")
            (mock / "mods" / "Other").mkdir(parents=True)
            (mock / "mods" / "Other" / "keep").write_bytes(b"unrelated")
            (mock / "archive").mkdir()
            (mock / "archive" / "keep").write_bytes(b"original")
            if upgrade:
                (mock / "version.dll").write_bytes(b"shared loader")
                for name in outputs:
                    path = mock / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(b"old data")
            initial = tree(mock)
            backup = root / ("backup-old" if upgrade else "backup-new")
            for name in outputs:
                dest = mock / name
                if dest.exists():
                    (backup / name).parent.mkdir(parents=True, exist_ok=True)
                    dest.rename(backup / name)
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ready / name, dest)
            if not upgrade:
                shutil.copyfile(player / "OptionalLoader" / "version.dll", mock / "version.dll")
            installed = tree(mock)
            require(all(installed[n] == h for n, h in outputs.items()), "failed install")
            loader = initial.get("version.dll", specs["version.dll"]["sha256"])
            require(installed["version.dll"] == loader, "loader mismatch")
            for name in outputs:
                (mock / name).unlink()
                if upgrade:
                    (backup / name).rename(mock / name)
            if not upgrade:
                (mock / "version.dll").unlink()
            require(tree(mock) == initial, "other files changed or rollback incomplete")
        print("PASS simulated new install, upgrade, uninstall and restore, shared loader preserved")
    for name, row in sources.items():
        load(row, game / name)
    print("PASS four original files unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zip", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True)
    args = parser.parse_args()
    test(args.zip.resolve(), args.game.resolve())
