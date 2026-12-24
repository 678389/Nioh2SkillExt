/* ============================================================================
 *  rp_asi.c  —  Nioh2StancePatch_v2.asi 宿主（横幅 / 装配 / 卸载 / 日志）
 *
 *  与 v1（Nioh2StancePatch.asi）的本质区别：
 *    v1：在 B/A 入口与 gate 的三个调用点把 stance∈{2,3,4} 清零
 *        ⇒ 污染 Nioh2PoolPatch 的内联站点（site0 0xEA8DC6 / site1 0x10203DE
 *          就在这两个函数体里，读到段位恒 0 ⇒ 池永不收窄）
 *    v2：**一个钩子都不装**。只按链找到 1080 行注册表，把每行 +0x70/+0x71/+0x72
 *        的 0 写成 1。段位形参全程原样 ⇒ PoolPatch 读到的段位是真的。
 *
 *  可撤：删掉本文件 + 重启即恢复原版；启动前关闭：NIOH2_STANCE_ALL=0 或 ini enabled=0。
 * ========================================================================== */
#include <windows.h>

#include "rp_cfg.h"
#include "rp_log.h"
#include "rp_watch.h"
#include "rp_core.h"

#define RP_ASI_NAME  "Nioh2StancePatch_v2.asi"
#define RP_LOG_NAME  "Nioh2StancePatch_v2.log"

static RpCfg g_cfg;

static DWORD WINAPI rp_boot(LPVOID param)
{
    (void)param;
    RpCfgLoad(&g_cfg, param);

    {
        RpSb b; char buf[420];
        RpSbInit(&b, buf, (unsigned)sizeof(buf));
        RpTxt(&b, "[RP] ini=");
        RpTxt(&b, g_cfg.iniFound ? "FOUND " : "NOT-FOUND ");
        RpTxt(&b, g_cfg.iniPath[0] ? g_cfg.iniPath : "(无)");
        RpTxt(&b, " enabled="); RpDec(&b, g_cfg.enabled);
        RpTxt(&b, " log="); RpDec(&b, g_cfg.logLevel);
        RpTxt(&b, " interval_ms="); RpDec(&b, (long long)g_cfg.intervalMs);
        RpTxt(&b, " verify_hash="); RpDec(&b, g_cfg.verifyHash);
        RpTxt(&b, " envForceOff="); RpDec(&b, g_cfg.envForceOff);
        RpLog(buf);
    }

    if (!g_cfg.enabled) {
        RpLog("[RP] 热关生效：NIOH2_STANCE_ALL=0 或 ini enabled=0 -> 不读链、不写任何字节，行为=原版");
        return 0;
    }
    RpLog("[RP] 开关：开（无环境变量/ini 关闭项）");
    RpLog("[RP] 本件不装任何代码钩子：0x1020340 / 0xEA8CF0 / 0x1030B10 与三个 gate 调用点全部未动");
    RpLog("[RP] 也不碰 PoolPatch 的 site0 0xEA8DC6 / site1 0x10203DE / site2 0x1030BD6");
    RpWatchStart(&g_cfg, param);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        RpLogOpen(inst, RP_LOG_NAME);
        RpLog("================================================================");
        /* Fixed legacy banner for byte reproducibility, not the new compilation time. */
        RpLog(RP_ASI_NAME " — 段位全开 v2（改注册表，不改段位形参）。stamp: " "Oct 31 2026 16:32:27");
        RpLog("做法：链 [[0x1E19C68]+0xC8]+0x428 -> 1080 行 x 0xDC；每行 +0x70/71/72 的 0 写成 1");
        RpLog("不动：+0x6C 键列号、+0x98 SECRET、以及任何别的字段；不装钩子（.text 零改动）");
        RpLog("热关：环境变量 NIOH2_STANCE_ALL=0（或同名 ini 的 enabled=0）");
        RpLog("================================================================");
        CloseHandle(CreateThread(NULL, 0, rp_boot, (LPVOID)inst, 0, NULL));
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved == NULL) {
            RpTotals t;
            RpWatchStop();
            Sleep(120);
            RpTotalsGet(&t);
            {
                RpSb b; char buf[420];
                RpSbInit(&b, buf, (unsigned)sizeof(buf));
                RpTxt(&b, "[RP] 卸载汇总 flushes="); RpDec(&b, (long long)t.flushes);
                RpTxt(&b, " relocs="); RpDec(&b, (long long)t.relocs);
                RpTxt(&b, " refills="); RpDec(&b, (long long)t.refills);
                RpTxt(&b, " 累计行="); RpDec(&b, (long long)t.rowsTouched);
                RpTxt(&b, " 累计字节="); RpDec(&b, (long long)t.bytesTouched);
                RpTxt(&b, " allOpen="); RpTxt(&b, t.lastAllOpen ? "1" : "0");
                RpLog(buf);
            }
            RpLog("[RP] 段位标志按设计**不回滚**（它就是效果本体）；回滚=删本 asi + 重启");
            RpLogClose();
        }
    }
    return TRUE;
}
