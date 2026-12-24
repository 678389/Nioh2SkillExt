# 02 · 武技候选池

适用 Steam 1.28.8.0。插件名为 Nioh2PoolPatch_v6.asi，配套配置沿用 Nioh2PoolPatch_v3b.ini。插件日志保留原构建标识 DEV-NI29-slot-hint。

## 构建与测试

在 x64 Visual Studio 开发环境中用 PowerShell 7 进入本目录。需要 MSVC、MASM、Windows SDK，以及仓库中的 third_party/minhook。

    $dest = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid().ToString('N')))
    .\build.ps1 -OutDir $dest.FullName -Test

输出目录须已存在、为空，使用源码目录之外的绝对路径。ASI 位于输出根目录，obj 子目录保留中间件。省略 -Test 只编译。脚本不安装插件。

离线测试使用合成技能行和界面对象，逐项枚举 65536 个技能号、11 种武器、3 个段位和 2 列，核对命中数及整组结果校验值。另核对共享代码的九个地址槽、三个入口和跳转范围，以及原键比较、无效上下文、三站签名拒绝、重复安装拒绝时保留模拟状态、已装与候选说明。测试不需要游戏文件，不实际安装或恢复钩子。

## 行为和数据

- pool_module.c 负责启动与退出。enabled=0 才会跳过池插件安装。mode=off 仍使用 WL_INIT 宽表。scope 模式对列表、计数和存在性三处同时限制武器和段位，三站安装成功后才尝试处理第 10 列的附加架式提示。
- WL_INIT 与 WL_SCOPE 各 270 项，按相同的技能号顺序排列。WL_ALL 有 229 项。键 10 的补充表见 ni5_data.c。技能号及 bits 参与判定，aux 保留历史来源标记，不作为判定条件。
- whitelist_data.c 保留 105 项对照表 WL_REF105，供版本比较。运行时使用上列宽表或严格表。
- 三处站点由 Inp_PoolInstall9 安装。pool_stub.asm 提供共享代码，Inp_PoolBuildCave9 填入三个判定函数和六个返回地址。v1.1.0 移除了未使用的旧安装接口及独立模板。
