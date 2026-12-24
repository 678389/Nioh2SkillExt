# Nioh2SkillExt

[English](README_EN.md) · [玩家安装说明](docs/player_zh.txt) · [武技表](docs/skills.md) · [更新记录](CHANGELOG.md) · [许可](LICENSE)

**v1.1.0 · Windows x64 · 仁王 2 完全版 Steam 1.28.8.0**

按住防御再按互动，用一格独立的 **L1 + ○** 武技。上、中、下段可以分别装配，原键保留原版架式规则。普通武技点按，蓄力或延长类按住再松开。保留强制接入与手甲连绵，连续招式仍有各自的续键。

例如太刀踢击可装入上段的扩展槽，原版位置仍限中、下段。默认表覆盖 11 类武器、223 个技能编号，共 669 个本武器架式组合。数字来自静态核对，学习、装备、变体和动作条件仍会影响游戏内表现。[查阅全表及排除项](docs/skills.md)或[筛选 CSV](docs/skills.csv)。

## 想直接玩

下载 [**Nioh2SkillExt-v1.1.0-r2.zip**](https://github.com/678389/Nioh2SkillExt/releases/download/v1.1.0-r2/Nioh2SkillExt-v1.1.0-r2.zip)。r2 只更新分发内容，已装 v1.1.0 无需重装。GitHub 自动生成的 Source code 压缩包供开发使用。

**运行前可先核对**　从 GitHub 单独取得 [SHA256SUMS.txt](https://github.com/678389/Nioh2SkillExt/releases/download/v1.1.0-r2/SHA256SUMS.txt)，核对原 ZIP 和解压后的构建器。构建器未签名。遇到安全提示请暂停核实，保留防护。

普通安装无需编译。想审计时，打开玩家包的 `BuilderSource`，阅读[源码和复编说明](src/Builder/verify/README.md)。装有指定 MSVC 和 Windows SDK 时，可双击 `Verify.cmd` 复编并比对 SHA-256 和全部字节。校验不启动构建器。结果仅说明构建器能否复现，不涵盖插件、加载器或软件安全性。

1. 退出游戏，备份存档和已有版本。把整个包解压到游戏目录之外的本地空目录。
2. 双击 `Nioh2SkillExt-Builder.exe`，选择自己的 `nioh2.exe`。构建器只读本机原件，离线生成 13 件文件。
3. 按[安装说明](docs/player_zh.txt)将 `ReadyToInstall` **里面的内容**复制到游戏根目录。仅在缺少 ASI 加载器时，另装 `OptionalLoader` 中的加载器。保留其他模组的加载器。
4. 进入武技自定义，为需要的架式配招。Xbox 默认按 LB + B。键鼠或改键请按游戏内绑定操作。

**勿覆盖游戏原始 `archive` 目录。** 生成的三件数据必须成组位于 `mods/Nioh2SkillExt/archive`。请勿混装旧版或修改相同位置的模组。建议单人使用。[测试范围](CHANGELOG.md)有限，尚未全面验证联机、长期运行和全部招式组合。

## 想研究或修改

| 入口 | 适合从这里看什么 |
|---|---|
| [输入与派生](src/01_Hook23/README.md) | 输入记录、动作路由、按下和松开、线程状态恢复 |
| [候选池](src/02_PoolPatch/README.md) | 武器与架式筛选、扩展槽说明、重复安装保护 |
| [运行模块](src/03_07_Runtime/README.md) | 菜单、归档改道、架式选项、对象池和分配归还 |
| [归档规则](docs/recipe.md) · [生成](tools/make_recipe.py) · [核验](tools/verify_archive.py) | 从本机原版重建 11 个武器块，检查全部 520 项 |
| [玩家构建器](src/Builder/main.cpp) · [离线集成测试](tests/player.py) | 文件校验、生成、复核与错误处理 |
| [构建说明](docs/build.md) · [文件清单](data/files.csv) | 固定输入和输出、工具链、打包和复现 |

### 第一次构建

使用 Windows x64、PowerShell 7.2+、Python 3.11+、Visual Studio C++ x64 工具（含 MASM）及 Windows SDK。从仓库根运行。将游戏路径换成自己的，输出目录须尚不存在。

```powershell
$game = 'D:\SteamLibrary\steamapps\common\Nioh2'
.\build.ps1 -GameDir $game -OutDir ..\local-v110 -Test
```

默认复现七件插件、三件配置核验和三件本机归档。用其他工具链尝试改代码时可加 `-Development`。复现玩家包还需要指定版本加载器，详见[构建与验收](docs/build.md)。所有输出与中间件保留在仓库和游戏之外。**不要上传本地构建目录、生成表、成品归档、日志或存档。**

## 许可和反馈

本项目公开源码，采用[免费使用与再分发许可](LICENSE)。允许借鉴、免费二创和免费整合，禁止倒卖、收费整合和付费获取。第三方组件遵循[各自许可](THIRD_PARTY_NOTICES.md)。非官方项目，游戏及素材权利归原权利人。

开发过程使用生成式 AI 编写和修改代码、测试及文档。功能取舍与实机操作由玩家参与确认。报告问题时请说明游戏版本、武器、架式、配招、触发操作和其他相关模组，仅附隐去个人信息的必要日志片段。
