# 更新记录 · Changelog

## v1.1.0-r2 · 玩家包修订 / Packaging update

- 新增 `BuilderSource`，可阅读构建器源码，使用本机工具链[复编并校验](src/Builder/verify/README.md)。同时提供手工编译命令。更新双语说明与打包测试。
- 首发构建器、插件、配置、可选加载器及 13 件安装文件均保持不变。已安装 v1.1.0 无需重装。r2 验收覆盖离线构建与分发流程，沿用 v1.1.0 的游戏内抽测。
- The player ZIP adds `BuilderSource` with [one-click and manual rebuild instructions](src/Builder/verify/README.md) and updated bilingual guidance. The repository includes packaging tests.
- The original builder, plugins, configs, optional loader and 13 installation files are unchanged. No reinstall is needed. This revision was checked offline and relies on the v1.1.0 gameplay sample below.

## v1.1.0

相对 v1.0.2 的主要变化

- L1 + ○ 根据武技处理点按、长按、蓄力和松开。保留强制接入、手甲连绵和逐招续键。部分原本会变为普通重击的极短按现在进入最低档武技。
- 11 类武器共 223 个编号可装入扩展槽，上中下段独立配置。原槽及技能树保留原版限定，扩展槽已装和候选说明按上下文处理。
- 菜单默认关闭高频详细记录。保留识别失败、异常与退出诊断。
- 修订两个对象池的初始化和一组内存分配与归还逻辑。修复异常展开后的输入线程状态、重复安装时的恢复记录丢失和进程退出时的日志锁等待问题。
- 删除武技候选池未使用的旧补丁模板与安装接口。保留原有的三处筛选和武技表。
- 采用本机离线生成。已有 v1.0.x 的玩家请整套升级并备份，不要只替换归档。详见[玩家说明](docs/player_zh.txt)。

Changes since v1.0.2

- The extra slot supports taps, holds, charged moves and release behavior. Forced skill transitions, Fists chains and move-specific follow-ups remain. Selected short taps now start the minimum-charge skill directly.
- Configure high, mid and low stances independently for 223 skill IDs across 11 weapon types. Original slots and the skill tree keep native restrictions. The extra slot adapts stance text for equipped and previewed skills.
- Frequent diagnostic logging in the skill menu is disabled by default.
- Updated pool setup and allocation tracking. Fixed input state restoration during exception unwinding, duplicate-install recovery and shutdown behavior when the log lock is busy.
- Removed the unused legacy patch templates and installer from the skill pool plugin. The active filters and skill tables are unchanged.
- Build the local files offline. Upgrading from v1.0.x requires a backup and a complete set of files. See the [player guide](docs/player_en.txt).

### 验证范围 · Verification

删除旧模板前后均在 Steam 1.28.8.0 做过单人抽测。清理后的版本运行约 6 分 28 秒，玩家反馈未见异常，正常退出。早期加固版本还做过奈落狱往返。候选池的离线测试覆盖候选筛选、安装保护及菜单提示。未穷举所有武技、组合、语言、长期及联机路径。

Single-player checks on Steam 1.28.8.0 covered builds before and after removal of the legacy templates. The cleaned build ran for about six and a half minutes and exited normally with no issues reported. Earlier pool changes were also tested in the Underworld. Offline tests exercise skill filtering, installation guards and menu hints. Coverage is limited across skills, configurations, languages, long sessions and multiplayer.
