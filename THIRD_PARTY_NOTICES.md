# Third-party notices · 第三方声明

[项目许可](LICENSE)仅覆盖本项目有权授权的部分。下列第三方组件各自保留原有许可。玩家包的 README 收录下列许可全文。

The project license applies only to material the project may license. Each dependency retains its upstream terms. The player README reproduces the full notices listed here.

## Libraries and loader

- [MinHook and HDE](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu and Vyacheslav Patkov. Parts of our plugins and the optional loader use these libraries. See [copyright, conditions and disclaimers](third_party/minhook/LICENSE.txt). The copies may differ in revision.
- [Ultimate ASI Loader v9.7.0 x64](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/tag/v9.7.0) by ThirteenAG. The player package includes the official x64 `dinput8.dll` renamed to `OptionalLoader/version.dll`. Its contents are unchanged. [MIT notice](third_party/Ultimate-ASI-Loader.LICENSE.txt). SHA-256 `6203C5A0BA1F8C5C77C7C12C33BE178A5057063EF1DA265EB0A546495C6E6A4E`.
- The [loader build](https://github.com/ThirteenAG/Ultimate-ASI-Loader/blob/v9.7.0/premake5.lua#L235-L257) uses [FunctionHookMinHook](third_party/FunctionHookMinHook.LICENSE.txt) from [injector](third_party/injector.LICENSE.txt), [miniz](third_party/miniz.LICENSE.txt) and its [ZIP implementation](third_party/miniz-zip.LICENSE.txt). The loader is a separate project. The Nioh2SkillExt license does not restrict its independent distribution.

## Scope of permissions · 授权范围

项目许可覆盖经授权纳入本项目的输入、菜单、武技筛选、文件重定向和动作规则中的原创内容，包括用于版本比较的对照表。各组件的权利归各自权利人所有。

The project license covers original material included with permission in the input, menu, skill filtering, file redirection and action rules, including the historical comparison table. Each rights holder retains ownership.

《仁王 2》及游戏内容的权利归相应权利人所有。本项目与 Team NINJA 及 KOEI TECMO 无关联。请使用自己的游戏文件在本机生成归档和完整输入插件，勿再分发这些生成物。

Nioh 2 and its game content belong to their respective rights holders. This independent fan project is unaffiliated with Team NINJA and KOEI TECMO. The player must supply the supported game files locally. Do not redistribute generated archives or the locally completed input plugin.
