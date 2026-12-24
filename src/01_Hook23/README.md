# Nioh2Hook23

适配 Steam 1.28.8.0 的输入与技能判定模块。K1 在当前栈帧内处理输入记录副本。K2 核对习得状态和装备栏位，通过线程槽 D008 向 K3 传递本次查询的栏位及技能号。K3 的普通扫描跳过索引 10，避免扩展栏位干扰原按键判断。

## 单独构建

使用 Windows x64、PowerShell 7、Visual Studio x64 开发环境（C11、MASM、Windows SDK）及 Python 3.11+ 标准库。使用仓库内的 [MinHook](../../third_party/minhook/LICENSE.txt)。先在本机生成本版本 Mod 的 `archive_00.lnk`。脚本只接受完成动作修改的成品归档。

在仓库根目录运行以下命令，将示例路径换成本机生成的归档位置。三个路径参数都应为绝对路径，输出目录须为已有的空目录。

```powershell
$archive = (Resolve-Path -LiteralPath '..\check-v110\archive\archive_00.lnk').Path
$python = (Get-Command python.exe -CommandType Application).Source
$out = (New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid()))).FullName
& .\src\01_Hook23\build.ps1 -Archive $archive -Python $python -OutDir $out -Test
```

成功后输出 `$out\Nioh2Hook23.asi`，不会安装插件。省略 `-Test` 可跳过自检。脚本核对归档、生成表和 ASI 的 SHA-256。发布构建使用 MSVC 14.51.36231 与 SDK 10.0.26100.0，其他工具链可能产生不同字节。预期 ASI 为 254464 字节，SHA-256 为 `2C8810318AA0D85E3D01DC3C01BC066B77F6D28B8F60A0532838028573F7C24D`。为保持一致，日志仍沿用 `NI29 input-restore offline` 标识。

加上 `-Development` 可用本地改动或其他工具链重编 ASI。该模式仍会核对归档和生成表，不能用于发布打包。

## 源码和本机数据

- `input.c` 通过 `ni2_base.inc` 引入 `hook1.c`。编译时请勿重复加入该编译单元。`ni27_wl.inc` 保存 248 项技能 ID 与可用栏位掩码。
- `prepare.py` 按三个 CSV 中从文件起点算起的字节偏移，读取 514 个原始、223 个分支、23 个前置及 8 个选择器签名，每项 55 字节。行顺序决定重复匹配的优先级。生成的 `next.inc`、`rules.inc`、`quake.inc` 只写入输出目录的 `generated` 子目录。生成表、`objects` 中间文件及 ASI 均可能含本机归档字节，请勿提交或转发。
- K1、K2 和 K3 保留原项目针对上述版本的短入口签名，用于在安装前核对代码位置。K3 的 73 字节站点常量供指令边界自检使用，删除它会改变发布文件。模块不需要游戏可执行文件或运行时采样记录来编译。

## 离线验证

`-Test` 运行五组合成测试，共 819 项判定，并单独以生产编译参数测试 K2 异常展开。后者使用合成回调，在两个先后运行的线程、两种外层槽状态及 1 至 8 层调用深度下检查 32 次异常传播、槽恢复和再次调用。测试程序只操作自身内存，不加载插件到游戏中。

K2 通过 `__finally` 在正常返回及异常展开时恢复上一层指针。只有展开经过该帧时才会执行清理。测试未覆盖跨游戏代码或 K1 手写汇编帧的异常展开，也未验证多线程并发或游戏内招式表现。
