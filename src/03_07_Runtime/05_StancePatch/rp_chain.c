/* ============================================================================
 *  rp_chain.c  —  注册表链解析
 *
 *  链：*(u64*)(host+0x1E19C68) -> +0xC8 -> +0x428 = 行基址；
 *      行数由 (host+0x8D2F40)() 给出（本 build：B8 38 04 00 00 C3 = 1080）。
 *
 *  三个枚举器 0x1020340 / 0xEA8CF0 / 0x1030B10 内部逐字走同一条链（见 v1_chain.log，
 *  三处的 mov rax,[rip+d] 解出来都是 0x1E19C68，紧跟 [rax+0xC8] / [rcx+0x428]），
 *  ⇒ 我们读的就是它们读的那张表，不是另一份副本。
 *
 *  防崩：整段指针游走包在 __try 里，任何非法地址都只导致"解析失败"，不进异常。
 * ========================================================================== */
#include <windows.h>
#include <string.h>

#include "rp_chain.h"
#include "rp_mem.h"
#include "rp_log.h"

static void rp_why(char* why, unsigned cap, const char* msg, uint64_t v, int hasV)
{
    RpSb b;
    if (why == NULL || cap == 0) return;
    RpSbInit(&b, why, cap);
    RpTxt(&b, msg);
    if (hasV) { RpTxt(&b, " "); RpHex(&b, v, 16); }
}

static void rp_copy_why(char* why, unsigned cap, const char* src)
{
    RpSb b;
    if (why == NULL || cap == 0) return;
    RpSbInit(&b, why, cap);
    RpTxt(&b, src);
}

int RpChainResolve(RpChain* c, char* why, unsigned whyCap)
{
    RpChain t;
    uint64_t host;
    unsigned i;
    unsigned bad = 0;
    int seen[RP_SAMPLES];
    unsigned uniq = 0;

    if (why && whyCap) why[0] = 0;
    if (c == NULL) { rp_why(why, whyCap, "null out", 0, 0); return 0; }
    memset(&t, 0, sizeof(t));

    host = (uint64_t)(uintptr_t)GetModuleHandleW(NULL);
    if (host == 0) { rp_why(why, whyCap, "no host module base", 0, 0); return 0; }
    t.host = host;
    t.slotVa = host + RP_SLOT_RVA;

    /* ① 指针游走（包 SEH） */
    __try {
        t.slotVal = *(volatile uint64_t*)(uintptr_t)t.slotVa;
        if (t.slotVal != 0) {
            t.mgr = t.slotVal;
            t.cont = *(volatile uint64_t*)(uintptr_t)(t.mgr + RP_OFF_MGR_C8);
            if (t.cont != 0)
                t.pool = (uint8_t*)(uintptr_t)*(volatile uint64_t*)(uintptr_t)(t.cont + RP_OFF_POOL);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        rp_why(why, whyCap, "walk faulted at slot/mgr/cont/pool", t.slotVa, 1);
        return 0;
    }

    if (t.slotVal == 0) { rp_why(why, whyCap, "slot empty (mgr not constructed yet), slot:", t.slotVa, 1); return 0; }
    if (t.cont == 0)    { rp_why(why, whyCap, "mgr+0xC8 null, mgr:", t.mgr, 1); return 0; }
    if (t.pool == NULL) { rp_why(why, whyCap, "cont+0x428 null, cont:", t.cont, 1); return 0; }

    /* ② 行数 */
    {
        int (*rowCount)(void) = (int (*)(void))(uintptr_t)(host + RP_ROWCOUNT_RVA);
        int n = 0;
        __try { n = rowCount(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { n = -1; }
        t.rows = (n > 0) ? (unsigned)n : 0u;
        if (t.rows != RP_ROWS_EXPECT) {
            rp_why(why, whyCap, "row count != 1080, got 0x", (uint64_t)(uint32_t)n, 1);
            return 0;
        }
    }

    /* ③ 整表已提交 */
    if (!RpRangeCommitted(t.pool, (size_t)t.rows * RP_STRIDE)) {
        rp_why(why, whyCap, "table range not committed, pool:", (uint64_t)(uintptr_t)t.pool, 1);
        return 0;
    }

    /* ④ 抽样域判据（16 行，均匀取） */
    memset(seen, 0, sizeof(seen));
    __try {
        for (i = 0; i < RP_SAMPLES; ++i) {
            unsigned idx = (unsigned)(((uint64_t)i * (t.rows - 1u)) / (RP_SAMPLES - 1u));
            const uint8_t* r = t.pool + (size_t)idx * RP_STRIDE;
            t.sampleSid[i]     = *(const uint16_t*)(r + RP_OFF_SID);
            t.sampleWeapon[i]  = r[RP_OFF_WEAPON];
            t.sampleKey[i]     = *(const uint32_t*)(r + RP_OFF_KEY);
            t.sampleUp[i]      = r[RP_OFF_UP];
            t.sampleMid[i]     = r[RP_OFF_MID];
            t.sampleLow[i]     = r[RP_OFF_LOW];
            t.sampleSecret[i]  = r[RP_OFF_SECRET];
            if (t.sampleSid[i] >= 0x10000u || t.sampleKey[i] > 0x1Fu) ++bad;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        rp_why(why, whyCap, "sample read faulted, pool:", (uint64_t)(uintptr_t)t.pool, 1);
        return 0;
    }
    if (bad > 1u) {
        rp_why(why, whyCap, "field domain check failed (bad samples):", (uint64_t)bad, 0);
        return 0;
    }

    /* 弱判据：抽样里 sid 唯一性（只为日志留痕，不参与判定） */
    for (i = 0; i < RP_SAMPLES; ++i) {
        unsigned j;
        int dup = 0;
        for (j = 0; j < i; ++j) if (seen[j] && t.sampleSid[j] == t.sampleSid[i]) dup = 1;
        seen[i] = 1;
        if (!dup) ++uniq;
    }
    t.sidUnique = uniq;

    *c = t;
    rp_copy_why(why, whyCap, "ok");
    return 1;
}
