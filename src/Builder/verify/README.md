# 构建器复编校验 · Rebuild the builder

**Nioh2SkillExt v1.1.0 · 玩家包 r2**　[Release](https://github.com/678389/Nioh2SkillExt/releases/tag/v1.1.0-r2) · [SHA256SUMS.txt](https://github.com/678389/Nioh2SkillExt/releases/download/v1.1.0-r2/SHA256SUMS.txt) · [Source](https://github.com/678389/Nioh2SkillExt/tree/v1.1.0-r2/src/Builder)

普通安装无需编译。此处只核对 `Nioh2SkillExt-Builder.exe`。首发版和 r2 的构建器相同。已经装好 v1.1.0 的玩家无需重装。

## 先核对下载，再运行任何文件

1. 请从上方 GitHub 发布页单独获取校验清单。用下方命令核对下载的 ZIP 和解压后的 EXE。网盘、Nexus 或其他镜像的原包都应相同。包内的脚本和摘要也可能一起被替换。
2. 完整解压到游戏目录外的空目录。先用文本编辑器阅读 `BuilderSource\Verify.cmd` 和下面列出的编译输入。脚本在玩家包内可直接使用。若浏览 GitHub 源码树，请按下方布局收集输入，或使用发布附件。
3. 已有下表所列工具时，双击 `BuilderSource\Verify.cmd`。它在 `%TEMP%` 下新建独立目录，只复制八个指定输入，离线编译，显示两个摘要并逐字节比较。无需游戏、Python 或管理员权限。它不安装工具，也不启动任一构建器。命令行可传 `--batch` 跳过暂停。
4. 复核后可删除窗口显示的本次 `Nioh2SkillExt-check-…` 目录，里面保留了新 EXE、中间文件和校验结果。不要将 `BuilderSource` 或临时目录复制进游戏。

## Verify before running anything

1. Get the checksum list separately from the GitHub release above. Use the commands below to check the downloaded ZIP and the extracted EXE, even for mirrors. A modified package can also contain a modified script.
2. Extract the entire ZIP to an empty local folder outside the game. Read `BuilderSource\Verify.cmd` and the eight inputs first. The player ZIP gathers all inputs in one directory. A repository checkout keeps them in separate locations.
3. With the tools below already installed, double-click `BuilderSource\Verify.cmd`. It copies the eight inputs to a fresh directory in `%TEMP%`, compiles offline and compares both hashes and bytes. Neither EXE runs. No downloads, game files, Python or elevation are required. Use `--batch` to skip the pause.
4. The displayed `Nioh2SkillExt-check-…` folder contains the rebuilt EXE, intermediate files and reports. Remove that specific folder when finished. Keep both it and `BuilderSource` outside the game. Verification is optional. An existing v1.1.0 installation needs no update.

在 ZIP 所在目录运行，假设解压后的同名文件夹也在这里。路径不同时改成实际位置。

Run in PowerShell from the download folder. Adjust the second path if you extracted elsewhere.

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath '.\Nioh2SkillExt-v1.1.0-r2.zip'
Get-FileHash -Algorithm SHA256 -LiteralPath '.\Nioh2SkillExt-v1.1.0-r2\Nioh2SkillExt-Builder.exe'
```

EXE SHA-256 (v1.1.0 / r2)

```text
9F737FE84AA44FC2650493EEDAE7ACC2E16449A1CDF0C6126DF9295AD78C9865
```

| 结果 / Exit | 含义 / Meaning |
| --- | --- |
| `PASS` · 0 | 两件 EXE 均符合发布摘要且逐字节相同。Both match the reference SHA-256 and each other byte for byte. |
| `MISMATCH` · 1 | 暂停使用，核对来源、输入和工具版本。Stop and check the download, inputs and tool versions. |
| `ERROR` / `UNVERIFIED` · 2 | 缺少文件、工具不匹配或编译、读取失败，未完成验证。Incomplete check. Inspect the files, tools and build messages. |

**边界**　复编一致仅说明指定输入和工具能生成相同的 EXE。仍需判断源码和工具链本身是否可信。此项校验不覆盖插件、加载器或游戏行为。若遇安全警报，请暂停并核实，保留安全防护。

**Scope**　A match establishes build identity for this EXE only. It cannot certify code safety or cover the plugins, loader or in-game behavior. Review the source and the toolchain. If security software warns you, stop and investigate with protection enabled.

## 编译环境 · Reference environment

| Windows x64 | 版本 / Version |
| --- | --- |
| Visual Studio C++ x64 tools with `vswhere.exe` | MSVC `14.51.36231` (Hostx64 / x64) |
| `cl.exe` / `link.exe` | `19.51.36260.0` / `14.51.36260.0` |
| Windows SDK (default Windows Kits location) | `10.0.26100.0` |
| `rc.exe` | `10.0.26100.8249` |

工具补丁版本也可能影响字节。其他版本可自行审阅、手工编译，结果需单独判断。

Even tool patch levels can affect output. Other environments may produce different bytes.

## 八个输入 · Eight inputs

| 玩家包 `BuilderSource\` | 审阅重点 / Review |
| --- | --- |
| [main.cpp](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/main.cpp) | 目录选择、命令行、组装输出 / selection, CLI, assembly |
| [io.cpp](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/io.cpp), [io.h](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/io.h) | 路径、读写、摘要 / paths, I/O, hashing |
| [archive.cpp](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/archive.cpp), [archive.h](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/archive.h) | 本机归档生成 / local archive reconstruction |
| [builder.rc](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/builder.rc), [archive.recipe](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/data/archive.recipe) | 版本信息和嵌入的文本规则 / version resource and embedded text recipe |
| [inputs.h](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/src/Builder/verify/inputs.h) | [生成器](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/tools/player_inputs.py)输出文件清单、摘要和 768 对偏移量 / generated file metadata, hashes and 768 offset pairs |

## 手动复编 · Manual build

可自行跳过校验脚本。仅将上表八个文件放入全新空目录，在匹配的 x64 Native Tools Command Prompt 中切到该目录，执行下列命令。用上面的 PowerShell 命令核对新 EXE，并独立对照发布页。

To check without running the script, copy just the eight files above into a new empty directory. In a matching x64 Native Tools Command Prompt, switch to that directory and run the following. Hash the resulting EXE separately and compare with the release page.

```bat
rc.exe /nologo /fo builder.res builder.rc
cl.exe /nologo /std:c++20 /EHsc /utf-8 /W4 /WX /O2 /MT /permissive- ^
 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I. ^
 archive.cpp io.cpp main.cpp builder.res ^
 user32.lib ole32.lib shell32.lib comdlg32.lib bcrypt.lib ^
 /link /Brepro /SUBSYSTEM:WINDOWS /DEPENDENTLOADFLAG:0x800 /OUT:Nioh2SkillExt-Builder.exe
```

[项目许可 / License](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/LICENSE) · [完整工程 / Full build](https://github.com/678389/Nioh2SkillExt/blob/v1.1.0-r2/docs/build.md) · [Get-FileHash](https://learn.microsoft.com/powershell/module/microsoft.powershell.utility/get-filehash) · [Reproducible Builds](https://reproducible-builds.org/docs/definition/)
