# 构建与验收 · Build and verification

## 只复编构建器 · Builder only

如只想核对下载的 EXE，请使用玩家包的 [BuilderSource 和 Verify.cmd](../src/Builder/verify/README.md)。无需游戏或 Python。复编校验不启动任一 EXE。下方完整工程的 `-Player` 会运行本机刚编好且摘要符合首发版的构建器，`-Test -Player` 还会运行解压后的测试副本。只对已审阅的源码和本机生成的输出执行完整测试。

To check only the EXE, use [BuilderSource and Verify.cmd](../src/Builder/verify/README.md) in the player ZIP. This needs no game or Python and runs neither EXE. The full `-Player` build below executes the freshly compiled, hash-checked builder. Adding `-Test` also runs a verified test extraction. Only use trusted local build outputs for these steps.

## 开始前

Windows x64，PowerShell 7.2 或以上，Python 3.11 或以上（标准库），Visual Studio x64 C++ 工具、MASM、Windows SDK。使用完整的 Steam 1.28.8.0 原件。构建不启动游戏，不需要游戏镜像、存档、外部包管理器或管理员权限。

在仓库根执行。先设置 `$game`，每次用新的输出路径，父目录须存在。示例中的路径请自行替换。脚本默认通过 vswhere 选择已装的 x64 开发环境，也可先进入指定的 x64 Developer PowerShell。复现用的 MSVC 为 14.51.36231，Windows SDK 为 10.0.26100.0。

```powershell
$game = 'D:\SteamLibrary\steamapps\common\Nioh2'
.\build.ps1 -GameDir $game -OutDir ..\check-v110 -Test
```

| 目的 | 参数及产物 |
|---|---|
| 核对实测版 | 默认核对七件 ASI 和三件配置。输出下的 `plugins` 与 `archive` 分别保存七件插件和三件本机归档。配置留在源码的 `config`。 |
| 修改插件 | 加 `-Development` 可接受因源码或编译器变化产生的 ASI 散列差异。游戏、规则、输入表和归档仍严格核对，不能与 `-Player` 合用。 |
| 测试 | `-Test` 运行合成与回归用例。和 `-Player` 同时用时，还会独立解压验证、模拟安装、升级和回退。 |
| 打包 | 用 `-Player -Loader <DLL路径>`。仅使用下面示例中指定版本的第三方 DLL。只分发输出根的同名 ZIP 和校验值。 |

### 重建玩家包

从 [Ultimate ASI Loader v9.7.0](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/tag/v9.7.0) 获取 `Ultimate-ASI-Loader_x64.zip`，解压到单独目录。官方 ZIP 的 SHA-256 为 `B8869C053E154B233033811A3A5796477671E311FCDB3FF37DA71B11C96BC093`。传入其中的 `dinput8.dll`，脚本按[清单](../data/files.csv)核对并改名放入 `OptionalLoader`。构建脚本不会联网下载文件。

```powershell
$loader = 'D:\Tools\UAL-9.7.0-x64\dinput8.dll'
.\build.ps1 -GameDir $game -OutDir ..\package-v110 -Player -Loader $loader -Test
Get-FileHash ..\package-v110\Nioh2SkillExt-v1.1.0-r2.zip
Get-Content ..\package-v110\SHA256SUMS.txt
```

r2 打包时核对构建器的首发 SHA-256 和长度。构建实际使用输出目录中新生成的 `builder/inputs.h`，打包时与[随源码提供的副本](../src/Builder/verify/inputs.h)逐字节比对。公开的头文件只记录文件清单、摘要和 768 对偏移量。打包脚本从固定路径收集八件编译输入、复编脚本、说明和许可。`SHA256SUMS.txt` 同时列出 ZIP 和解压后 EXE 的摘要。`-Player -Test` 测试校验文件、复编、损坏 EXE、资源改动以及缺少 EXE 或头文件的情况。

本地 `archive`、`plugins`、`generated` 和中间件可能包含游戏数据。请勿整体压缩构建目录。失败时保留输出用于定位并使用新目录重试。脚本按明确的清单构造玩家包，任何插件不符都会停止。玩家包的 README 由两份[中文](player_zh.txt)与[英文](player_en.txt)说明、[项目许可](../LICENSE)、[署名及第三方声明](../THIRD_PARTY_NOTICES.md)和依赖许可原文合成。

## Build notes in English

Use original Steam 1.28.8.0 inputs, Windows x64, PowerShell 7.2+, Python 3.11+ standard library, MSVC x64 with MASM, and the Windows SDK. The default tool discovery uses vswhere. An existing x64 Developer PowerShell environment takes precedence. Reference tools were MSVC 14.51.36231 and Windows SDK 10.0.26100.0. Supply `-Python` to choose another interpreter.

Run the commands above from the repository root, replacing both input paths. Use a new output folder with an existing parent outside the game and source trees. No game launch or manual installation is part of the build.

- The default build creates local archives and seven plugins, and checks those and the three configs against [the manifest](../data/files.csv). The original executable is checked by size and SHA-256 only.
- `-Development` permits a different plugin hash for local experiments. The archive, generated tables, and game inputs remain pinned. Release packaging is disabled in that mode.
- `-Player` needs `-Loader` pointing at the original x64 DLL in the v9.7.0 release linked above. It is checked and renamed to `OptionalLoader/version.dll`. No online downloads are made.
- `-Test` includes module tests. Combined with `-Player` it also tests a fresh extraction, simultaneous builds, damaged inputs, mock installation and rollback. Some module tests intentionally reproduce documented limits. Check process exit status and the final PASS lines.
- Share only the verified player ZIP and its checksum. Local archives, plugins, and intermediate files contain data read from the user's installation. Start a new output folder after a failed build.

### How reconstruction works

1. [verify_archive.py](../tools/verify_archive.py) applies [the recipe](recipe.md) to a local original. It audits all 520 directory entries, checks the 518 action tables and preserves the other two payloads. The order index is copied locally. The size index is recalculated.
2. [prepare.py](../src/01_Hook23/prepare.py) reads the 768 match fields needed by Hook23 from the resulting archive. Only offsets and behavior metadata are stored in the source tree. The plugin build uses generated includes under the output directory.
3. [player_inputs.py](../tools/player_inputs.py) identifies and blanks those 768 fields in a verified build of Hook23. It verifies a byte-for-byte round trip. The player package includes a template with 42,240 bytes of zero-filled fields, six complete plugins, three configs and a separate loader.
4. [The Windows builder](../src/Builder/archive.cpp) reconstructs the archives independently using the bundled recipe. It completes the match fields, verifies the thirteen output hashes and writes into a fresh staging directory beside the builder. It re-reads each output and renames the directory to `ReadyToInstall`. If an output already exists, it is preserved.
5. [package.py](../tools/package.py) builds the player ZIP from an explicit file list, fixes archive timestamps for repeatability and verifies the uncompressed bytes of each entry. Release packaging pins the v1.1.0 builder length and SHA-256. It compares freshly generated `builder/inputs.h` and `builder/archive.recipe` with their published copies. The [header](../src/Builder/verify/inputs.h) contains file metadata, hashes and 768 offset pairs. Eleven explicitly named files populate `BuilderSource`. `SHA256SUMS.txt` lists both the ZIP and the extracted EXE. Integration tests cover both hashes, a rebuild, changed EXE or resource, and missing EXE or header. ZIP bytes can vary with Python or compression library versions. Refer to the published checksum for the exact release artifact.

### Optional checks

The Python verifier works without the compiler or the game executable. The first command below performs in-memory validation. Add `--out <new folder>` for a private local copy. The second command uses synthetic inputs only.

```powershell
python -B tools/verify_archive.py --source "$game\archive"
python -B -m unittest discover -s tests -p test_archive.py -v
```

The GUI builder also accepts `--verify GAME_FOLDER` for a dry run, `--build GAME_FOLDER` for a new output folder, and `--check-install GAME_FOLDER` for the thirteen installed files. The optional loader is excluded from these checks. Custom configs will differ from the exact release. From the extracted player folder, use Python to capture both output and status if desired.

```powershell
python -c "import subprocess,sys; sys.exit(subprocess.call([sys.argv[1],'--verify',sys.argv[2]]))" .\Nioh2SkillExt-Builder.exe $game
```

To develop another revision, use [make_recipe.py](../tools/make_recipe.py) on local copies of the original and the modified archive. The utility supports edits to the eleven weapon blocks and writes a new text recipe. Its output is a starting point for review. Update the input offsets, generated table checks, output hashes and tests as a unit before selecting a new baseline. Never point tools at the game's original directory as an output.
