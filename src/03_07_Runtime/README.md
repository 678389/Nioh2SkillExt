# 运行模块 03–07

适用于 Steam 版《仁王 2》1.28.8.0（Windows x64）。更新游戏后需重新检查版本相关常量和调用位置。请勿同时安装其他新增 L1 + ○ 武技槽或修改同一菜单行的模组。03、04 编译时使用仓库内的 [MinHook](../../third_party/minhook/LICENSE.txt)。

## 独立构建

在已加载 x64 Visual Studio 开发环境的 PowerShell 7.2 或更高版本中，从仓库根目录运行以下命令。需要 MSVC、MASM（ml64）和 Windows SDK。建议使用较短的本地路径，部分测试宿主使用 MAX_PATH。

```powershell
$out = New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N')))
& .\src\03_07_Runtime\build.ps1 -OutDir $out.FullName -Test
```

`-OutDir` 接受已存在的绝对空目录。省略 `-Test` 只构建插件。成功时五件 ASI 位于输出根目录，中间件和测试生成的模拟文件位于 `obj`，无需安装。脚本不安装插件，也不生成发布配置或游戏数据。

| 模块 | 输出 | 作用与限制 |
| --- | --- | --- |
| 03_Menu | Nioh2Menu_v2.asi | 扩展菜单副本、行标签与按键归属。逐次诊断默认关闭。 |
| 04_Redirect | Nioh2Redirect.asi | 默认经宿主导入表重定向三个资源文件，启动时检查三件是否齐全。进程终止时保留导入槽，由系统回收。 |
| 05_StancePatch | Nioh2StancePatch_v2.asi | 可选的全架势开放。发布配置保留同名 INI 的 `enabled=0`，缺少配置时默认开启。 |
| 06_PoolFix | Nioh2PoolFix.asi | 构造时通过配置副本将末两池容量分别设为 8000。 |
| 07_LexRedirect | Nioh2LexRedirect.asi | 在 18 处调用点处理分配与释放配对。与 06 共用 `GuardCommon` 的安装和回退逻辑。 |

请退出游戏再更换插件，不支持运行中卸载。复现发布件使用 MSVC 14.51.36231、Windows SDK 10.0.26100.0 和链接参数 `/Brepro`。为复现既有二进制，05 保留历史日志横幅 `Oct 31 2026 16:32:27`。该字符串和 PE 时间戳都不能用于判断本次编译时间。

## 离线测试范围

- 03 使用自造菜单、汇编桩和假调用者。边界用例保留了地址复用时缓存未更新、重复架势通过检查和地址加法回绕三个已知现象。
- 04 使用临时目录中的模拟文件和独立宿主，覆盖路径、数据缺件、卸载、退出时锁竞争和多模块顺序。已知边界包括部分路径别名、特殊访问权限、打开失败仍计命中及显式卸载时若页保护切换失败，导入槽可能仍指向卸载模块。
- 05 生成 1080 行带填充的测试数据，逐字节校验写入范围、重复执行和配置优先级。
- 06、07 使用合成内存、模拟分配器和测试专用指纹，覆盖安装故障回退、外部变动和并发配对。

测试无需游戏文件。标注为 `counterexample` 或 `reproduced` 的输出表示成功复现已知边界。离线通过不能证明真实游戏中调用位置、时序或其他模组的兼容性。
