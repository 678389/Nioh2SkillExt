/* ============================================================================
 *  rp_watch.c  —  重刷时机与"避免反复全表写"的全部逻辑（无任何代码钩子）
 *
 *  为什么用定时器 + 指针变化检测，而不是 hook 重建点：
 *    · 重建点未证（S-R1 仍未结案）。挂在一个"猜的"重建函数上，比不挂更危险：
 *      装错点会污染别人（v1 就是这么坏掉的），而定时器对 .text 零改动。
 *    · 判"要不要动手"用的是**表自身状态**（差量扫描），不是时间：
 *        全部行三字节非零 ⇒ 扫描 3240 字节、写 0 字节、不打日志。
 *      ⇒ 全表写只在"第一次"和"真的被重建/回写之后"发生。
 *
 *  三种触发，各有日志标签，上机一看就分得清：
 *    [RP] CHAIN   首次解析成功（含 4 个抽样，证明读到的是那张表）
 *    [RP] FLUSH   第一次刷写（带改前/改后账目 + 快照比对结论）
 *    [RP] RELOC   行基址变了   ⇒ **注册表被重建/重分配**（这条就是 S-R1 的判决证据）
 *    [RP] REFILL  同基址下又出现 0 ⇒ 内容被回写（另一种重建形态）
 *    [RP] HEART   心跳（默认 ~2.5 分钟一次）：pool / allOpen / 累计账目
 * ========================================================================== */
#include <windows.h>
#include <string.h>

#include "rp_watch.h"
#include "rp_chain.h"
#include "rp_mem.h"
#include "rp_log.h"

static HANDLE   g_thread = NULL;
static volatile long g_stop = 0;
static RpTotals g_tot;
static const RpCfg* g_cfg = NULL;

void RpTotalsGet(RpTotals* out) { if (out) *out = g_tot; }

static void rp_log_chain(const RpChain* c, const char* tag)
{
    RpSb b;
    char buf[640];
    unsigned i;

    RpSbInit(&b, buf, (unsigned)sizeof(buf));
    RpTxt(&b, "[RP] ");
    RpTxt(&b, tag);
    RpTxt(&b, " host=");  RpHex(&b, c->host, 16);
    RpTxt(&b, " slot=");  RpHex(&b, c->slotVa, 16);
    RpTxt(&b, " mgr=");   RpHex(&b, c->mgr, 16);
    RpTxt(&b, " cont=");  RpHex(&b, c->cont, 16);
    RpTxt(&b, " pool=");  RpHex(&b, (uint64_t)(uintptr_t)c->pool, 16);
    RpTxt(&b, " rows=");  RpDec(&b, (long long)c->rows);
    RpTxt(&b, " stride=0xDC");
    RpLog(buf);

    RpSbInit(&b, buf, (unsigned)sizeof(buf));
    RpTxt(&b, "[RP] ");
    RpTxt(&b, tag);
    RpTxt(&b, " 抽样(i:sid/武器/键/上中下/secret):");
    for (i = 0; i < 4u; ++i) {
        unsigned idx = (unsigned)(((uint64_t)i * (c->rows ? c->rows - 1u : 0)) / 3u);
        RpTxt(&b, " ");
        RpDec(&b, (long long)idx);
        RpTxt(&b, ":");
        RpHexRaw(&b, c->sampleSid[i], 4);
        RpTxt(&b, "/");
        RpDec(&b, (long long)c->sampleWeapon[i]);
        RpTxt(&b, "/");
        RpDec(&b, (long long)c->sampleKey[i]);
        RpTxt(&b, "/");
        RpDec(&b, (long long)c->sampleUp[i]);
        RpDec(&b, (long long)c->sampleMid[i]);
        RpDec(&b, (long long)c->sampleLow[i]);
        RpTxt(&b, "/");
        RpDec(&b, (long long)c->sampleSecret[i]);
    }
    RpLog(buf);
}

static void rp_log_result(const char* tag, const RpResult* r, unsigned wrote)
{
    RpSb b;
    char buf[640];

    RpSbInit(&b, buf, (unsigned)sizeof(buf));
    RpTxt(&b, "[RP] ");
    RpTxt(&b, tag);
    RpTxt(&b, " rows=");        RpDec(&b, (long long)r->plan.rows);
    RpTxt(&b, " 改前行数=");     RpDec(&b, (long long)r->plan.rows_changed);
    RpTxt(&b, " 写入字节=");     RpDec(&b, (long long)wrote);
    RpTxt(&b, " 三段全0行(改前)="); RpDec(&b, (long long)r->plan.rows_allzero_before);
    RpTxt(&b, " | 改后非零 上/中/下=");
    RpDec(&b, (long long)r->plan.up_nz);
    RpTxt(&b, "/");
    RpDec(&b, (long long)r->plan.mid_nz);
    RpTxt(&b, "/");
    RpDec(&b, (long long)r->plan.low_nz);
    RpLog(buf);

    RpSbInit(&b, buf, (unsigned)sizeof(buf));
    RpTxt(&b, "[RP] ");
    RpTxt(&b, tag);
    RpTxt(&b, " 保护 原="); RpHexRaw(&b, r->protQueryBefore, 8);
    RpTxt(&b, r->protectChanged ? " ->(改可见)" : " (本就可写)");
    if (r->protectChanged) { RpTxt(&b, " 写时="); RpHexRaw(&b, r->protSet, 8); }
    RpTxt(&b, " 恢复后="); RpHexRaw(&b, r->protAfterRestore, 8);
    RpTxt(&b, r->protectRestored ? " [已恢复原保护]" : " [恢复失败]");
    RpTxt(&b, " | 快照比对=");
    if (!r->hashChecked) RpTxt(&b, "未做");
    else { RpTxt(&b, r->hashPass ? "PASS" : "FAIL");
           RpTxt(&b, " before="); RpHex(&b, r->hashBefore, 16);
           RpTxt(&b, " after=");  RpHex(&b, r->hashAfter, 16); }
    RpLog(buf);
}

static DWORD WINAPI rp_thread(LPVOID param)
{
    unsigned waited = 0;
    unsigned heart = 0;
    unsigned failStreak = 0;
    int      hashDone = 0;
    RpChain  c;
    char     why[256];
    RpResult res;
    unsigned wrote;
    int      r;

    (void)param;
    RpLog("[RP] 看门狗启动：不做任何代码钩子（.text 零改动），只写注册表 +0x70/71/72");

    /* ---- 阶段 1：等链成立（最多 180 s） ---- */
    for (;;) {
        if (g_stop) return 0;
        if (RpChainResolve(&c, why, (unsigned)sizeof(why))) break;
        if (waited == 0) {
            RpSb b; char buf[420];
            RpSbInit(&b, buf, (unsigned)sizeof(buf));
            RpTxt(&b, "[RP] 等注册表链："); RpTxt(&b, why);
            RpLog(buf);
        }
        if (waited >= 1800u) {   /* 1800 * 100ms */
            RpSb b; char buf[420];
            RpSbInit(&b, buf, (unsigned)sizeof(buf));
            RpTxt(&b, "[RP] 等链超时（180s）最后原因："); RpTxt(&b, why);
            RpTxt(&b, " -> 本次不写任何字节");
            RpLog(buf);
            return 0;
        }
        Sleep(100);
        ++waited;
    }
    rp_log_chain(&c, "CHAIN");
    g_tot.lastPool = (uint64_t)(uintptr_t)c.pool;
    g_tot.lastRows = c.rows;

    /* ---- 首次刷写 ---- */
    wrote = RpFlushGuarded(c.pool, c.rows, RP_STRIDE, g_cfg ? g_cfg->verifyHash : 1,
                           &res, why, (unsigned)sizeof(why));
    if (wrote == 0 && res.plan.rows == 0) {
        RpSb b; char buf[420];
        RpSbInit(&b, buf, (unsigned)sizeof(buf));
        RpTxt(&b, "[RP] 首次刷写失败："); RpTxt(&b, why);
        RpLog(buf);
        return 0;
    }
    rp_log_result("FLUSH(首次)", &res, wrote);
    hashDone = res.hashChecked;
    if (wrote) { ++g_tot.flushes; g_tot.rowsTouched += res.plan.rows_changed; g_tot.bytesTouched += wrote; }
    g_tot.lastAllOpen = RpAllOpen(c.pool, c.rows, RP_STRIDE);
    if (g_tot.lastAllOpen) RpLog("[RP] 判定：1080 行三字节已全部非零（段位全开成立）");

    /* ---- 阶段 2：稳态巡查（差量：干净时写 0 字节、不打日志） ---- */
    for (;;) {
        unsigned interval = g_cfg ? g_cfg->intervalMs : 250u;
        Sleep(interval);
        if (g_stop) break;

        r = RpChainResolve(&c, why, (unsigned)sizeof(why));
        if (!r) {
            ++failStreak;
            if (failStreak == 1 || (failStreak % 240u) == 0u) {
                RpSb b; char buf[420];
                RpSbInit(&b, buf, (unsigned)sizeof(buf));
                RpTxt(&b, "[RP] 链暂不可读 x"); RpDec(&b, (long long)failStreak);
                RpTxt(&b, " 原因："); RpTxt(&b, why);
                RpLog(buf);
            }
            continue;
        }
        if (failStreak) {
            RpSb b; char buf[200];
            RpSbInit(&b, buf, (unsigned)sizeof(buf));
            RpTxt(&b, "[RP] 链恢复可读（此前失败 "); RpDec(&b, (long long)failStreak); RpTxt(&b, " 次）");
            RpLog(buf);
            failStreak = 0;
        }

        if ((uint64_t)(uintptr_t)c.pool != g_tot.lastPool || c.rows != g_tot.lastRows) {
            /* 行基址变了 ⇒ 注册表被重建/重分配 ⇒ 必须重刷（这就是 S-R1 的判定证据） */
            RpSb b; char buf[420];
            RpSbInit(&b, buf, (unsigned)sizeof(buf));
            RpTxt(&b, "[RP] RELOC 行基址变化 old=");
            RpHex(&b, g_tot.lastPool, 16);
            RpTxt(&b, " new=");
            RpHex(&b, (uint64_t)(uintptr_t)c.pool, 16);
            RpTxt(&b, " rows ");
            RpDec(&b, (long long)g_tot.lastRows); RpTxt(&b, "->"); RpDec(&b, (long long)c.rows);
            RpLog(buf);
            ++g_tot.relocs;
            rp_log_chain(&c, "CHAIN(重建后)");
            g_tot.lastPool = (uint64_t)(uintptr_t)c.pool;
            g_tot.lastRows = c.rows;
            wrote = RpFlushGuarded(c.pool, c.rows, RP_STRIDE, (g_cfg && g_cfg->verifyHash && !hashDone),
                                   &res, why, (unsigned)sizeof(why));
            if (res.hashChecked) hashDone = 1;
            rp_log_result("FLUSH(重建后)", &res, wrote);
            if (wrote) { ++g_tot.flushes; g_tot.rowsTouched += res.plan.rows_changed; g_tot.bytesTouched += wrote; }
            g_tot.lastAllOpen = RpAllOpen(c.pool, c.rows, RP_STRIDE);
            continue;
        }

        /* 同基址：只做事先扫描；有 0 才动手 */
        if (!RpAllOpen(c.pool, c.rows, RP_STRIDE)) {
            wrote = RpFlushGuarded(c.pool, c.rows, RP_STRIDE, 0, &res, why, (unsigned)sizeof(why));
            if (wrote) {
                ++g_tot.refills;
                rp_log_result("REFILL", &res, wrote);
                if (res.plan.rows_changed) {
                    g_tot.rowsTouched += res.plan.rows_changed;
                    g_tot.bytesTouched += wrote;
                    ++g_tot.flushes;
                }
                g_tot.lastAllOpen = RpAllOpen(c.pool, c.rows, RP_STRIDE);
            }
        } else {
            g_tot.lastAllOpen = 1;
        }

        if (++heart >= 600u) {   /* 600 * interval ≈ 2.5 min @250ms */
            heart = 0;
            {
                RpSb b; char buf[420];
                RpSbInit(&b, buf, (unsigned)sizeof(buf));
                RpTxt(&b, "[RP] HEART pool=");
                RpHex(&b, (uint64_t)(uintptr_t)c.pool, 16);
                RpTxt(&b, " allOpen=");
                RpTxt(&b, g_tot.lastAllOpen ? "1" : "0");
                RpTxt(&b, " flushes="); RpDec(&b, (long long)g_tot.flushes);
                RpTxt(&b, " relocs=");  RpDec(&b, (long long)g_tot.relocs);
                RpTxt(&b, " refills="); RpDec(&b, (long long)g_tot.refills);
                RpTxt(&b, " 累计行=");   RpDec(&b, (long long)g_tot.rowsTouched);
                RpTxt(&b, " 累计字节="); RpDec(&b, (long long)g_tot.bytesTouched);
                RpLog(buf);
            }
        }
    }
    return 0;
}

void RpWatchStart(const RpCfg* cfg, void* selfModule)
{
    (void)selfModule;
    g_cfg = cfg;
    memset(&g_tot, 0, sizeof(g_tot));
    g_stop = 0;
    g_thread = CreateThread(NULL, 0, rp_thread, NULL, 0, NULL);
    if (g_thread) CloseHandle(g_thread);
    else RpLog("[RP] 看门狗线程创建失败 -> 本次不生效");
}

void RpWatchStop(void)
{
    g_stop = 1;
}
