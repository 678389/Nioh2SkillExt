/* ============================================================================
 *  rp_mem.c  —  页保护闸 + 带保护/快照的刷写
 *
 *  闸序（任何一步不过 => 一个字节都不写）：
 *    ① 段内全部 MEM_COMMIT（VirtualQuery 逐页游走，防越界）
 *    ② VirtualQuery 取原保护；若不可写（只读 / guard / noaccess）则
 *       VirtualProtect(PAGE_READWRITE) 并记下原值 ⇒ protectChanged=1
 *       已经是可写页就**不做** VirtualProtect（不制造无谓的保护变更）
 *    ③ 快照：目标三字节之外的全部字节 FNV-1a 64（写前）
 *    ④ 刷写（只把 0 写成 1）
 *    ⑤ 恢复原保护（protectChanged=1 时才恢复），并 VirtualQuery 复核
 *    ⑥ 快照（写后）+ 全开复核
 * ========================================================================== */
#include <windows.h>
#include <string.h>

#include "rp_mem.h"
#include "rp_log.h"

static void rp_why(char* why, unsigned cap, const char* msg)
{
    RpSb b;
    if (why == NULL || cap == 0) return;
    RpSbInit(&b, why, cap);
    RpTxt(&b, msg);
}

static int rp_writable(unsigned prot)
{
    if (prot & (PAGE_GUARD | PAGE_NOACCESS)) return 0;
    switch (prot & 0xFFu) {
    case PAGE_READWRITE:
    case PAGE_WRITECOPY:
    case PAGE_EXECUTE_READWRITE:
    case PAGE_EXECUTE_WRITECOPY:
        return 1;
    default:
        return 0;
    }
}

int RpRangeCommitted(const void* addr, size_t len)
{
    uintptr_t p = (uintptr_t)addr;
    uintptr_t end = p + len;
    if (addr == NULL || len == 0) return 0;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mbi;
        SIZE_T got = VirtualQuery((LPCVOID)p, &mbi, sizeof(mbi));
        if (got == 0) return 0;
        if (mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return 0;
        p = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    }
    return 1;
}

unsigned RpFlushGuarded(uint8_t* pool, unsigned rows, size_t stride, int doHash,
                        RpResult* out, char* why, unsigned whyCap)
{
    RpResult r;
    MEMORY_BASIC_INFORMATION mbi;
    size_t   len;
    DWORD    oldProt = 0;
    DWORD    tmp = 0;
    unsigned wrote;

    memset(&r, 0, sizeof(r));
    if (why && whyCap) why[0] = 0;
    if (out) *out = r;
    if (pool == NULL || rows == 0 || stride < RP_STRIDE) {
        rp_why(why, whyCap, "bad args (pool/rows/stride)");
        return 0;
    }
    len = (size_t)rows * stride;

    /* ① 段内全部已提交 */
    if (!RpRangeCommitted(pool, len)) {
        rp_why(why, whyCap, "range not fully MEM_COMMIT");
        if (out) *out = r;
        return 0;
    }
    r.rangeOk = 1;

    /* ② 原保护 */
    if (VirtualQuery(pool, &mbi, sizeof(mbi)) == 0) {
        rp_why(why, whyCap, "VirtualQuery failed");
        return 0;
    }
    r.protQueryBefore = (unsigned)mbi.Protect;

    if (!rp_writable((unsigned)mbi.Protect)) {
        if (!VirtualProtect(pool, len, PAGE_READWRITE, &oldProt)) {
            rp_why(why, whyCap, "VirtualProtect(RW) failed");
            return 0;
        }
        r.protectChanged = 1;
        r.protSet = PAGE_READWRITE;
        if (VirtualQuery(pool, &mbi, sizeof(mbi)) != 0) r.protSet = (unsigned)mbi.Protect;
    }

    /* ③ 写前快照 */
    if (doHash) { r.hashChecked = 1; r.hashBefore = RpHashOutside(pool, rows, stride); }

    /* ④ 刷写 */
    wrote = RpFlushApply(pool, rows, stride, &r.plan);
    r.wrote = wrote;

    /* ⑤ 恢复原保护 */
    if (r.protectChanged) {
        if (VirtualProtect(pool, len, (DWORD)r.protQueryBefore, &tmp)) {
            MEMORY_BASIC_INFORMATION m2;
            r.protectRestored = 1;
            if (VirtualQuery(pool, &m2, sizeof(m2)) != 0) r.protAfterRestore = (unsigned)m2.Protect;
        } else {
            rp_why(why, whyCap, "VirtualProtect(restore) failed");
        }
    } else {
        r.protectRestored = 1;                 /* 本来就可写，无需恢复 */
        r.protAfterRestore = r.protQueryBefore;
    }

    /* ⑥ 写后快照 + 全开复核 */
    if (r.hashChecked) {
        r.hashAfter = RpHashOutside(pool, rows, stride);
        r.hashPass = (r.hashAfter == r.hashBefore) ? 1 : 0;
    }
    if (!RpAllOpen(pool, rows, stride)) {
        rp_why(why, whyCap, "table not fully open after flush");
    }

    if (out) *out = r;
    return wrote;
}
