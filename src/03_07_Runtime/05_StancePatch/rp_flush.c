/* ============================================================================
 *  rp_flush.c  —  刷写内核（纯逻辑，零 Windows 依赖）
 *
 *  规则只有一条：目标三字节里 **是 0 的写成 1，非 0 的一个字节都不动**。
 *    · 幂等：第二遍扫到 0 个 0 ⇒ 写 0 字节
 *    · 面最小：不"统一刷成 1"，避免把非 0 的其它标记值改掉
 *    · 行基址口径：base + i*stride + {0x70,0x71,0x72}
 * ========================================================================== */
#include "rp_core.h"

void RpScan(const uint8_t* base, unsigned rows, size_t stride, RpPlan* out)
{
    unsigned i;
    RpPlan p;

    if (out == NULL) return;
    p.rows = rows;
    p.rows_changed = 0;
    p.bytes_changed = 0;
    p.rows_allzero_before = 0;
    p.up_nz = 0;
    p.mid_nz = 0;
    p.low_nz = 0;
    *out = p;
    if (base == NULL) return;

    for (i = 0; i < rows; ++i) {
        const uint8_t* r = base + (size_t)i * stride;
        unsigned z = 0;
        if (r[RP_OFF_UP]  == 0) ++z; else ++p.up_nz;
        if (r[RP_OFF_MID] == 0) ++z; else ++p.mid_nz;
        if (r[RP_OFF_LOW] == 0) ++z; else ++p.low_nz;
        p.bytes_changed += z;
        if (z != 0) ++p.rows_changed;
        if (z == 3) ++p.rows_allzero_before;
    }
    *out = p;          /* ← 扫完再落账（原来漏了这一句，账目恒 0） */
}

unsigned RpFlushApply(uint8_t* base, unsigned rows, size_t stride, RpPlan* out)
{
    unsigned i;
    unsigned wrote = 0;
    RpPlan p;

    RpScan(base, rows, stride, &p);
    if (base != NULL) {
        for (i = 0; i < rows; ++i) {
            uint8_t* r = base + (size_t)i * stride;
            if (r[RP_OFF_UP]  == 0) { r[RP_OFF_UP]  = 1; ++wrote; }
            if (r[RP_OFF_MID] == 0) { r[RP_OFF_MID] = 1; ++wrote; }
            if (r[RP_OFF_LOW] == 0) { r[RP_OFF_LOW] = 1; ++wrote; }
        }
    }
    /* 写后重扫：up/mid/low_nz 变成"改后"值，rows_changed/bytes_changed 保留"改前"账目 */
    {
        RpPlan after;
        RpScan(base, rows, stride, &after);
        p.up_nz = after.up_nz;
        p.mid_nz = after.mid_nz;
        p.low_nz = after.low_nz;
        p.rows = rows;
    }
    if (out != NULL) *out = p;
    return wrote;
}

int RpAllOpen(const uint8_t* base, unsigned rows, size_t stride)
{
    unsigned i;
    if (base == NULL) return 0;
    for (i = 0; i < rows; ++i) {
        const uint8_t* r = base + (size_t)i * stride;
        if (r[RP_OFF_UP] == 0 || r[RP_OFF_MID] == 0 || r[RP_OFF_LOW] == 0) return 0;
    }
    return 1;
}

uint64_t RpHashOutside(const uint8_t* base, unsigned rows, size_t stride)
{
    uint64_t h = 1469598103934665603ull;      /* FNV-1a 64 offset basis */
    unsigned i;
    unsigned k;

    if (base == NULL) return 0;
    for (i = 0; i < rows; ++i) {
        const uint8_t* r = base + (size_t)i * stride;
        for (k = 0; k < (unsigned)stride; ++k) {
            if (k == RP_OFF_UP || k == RP_OFF_MID || k == RP_OFF_LOW) continue;
            h ^= (uint64_t)r[k];
            h *= 1099511628211ull;            /* FNV prime */
        }
    }
    return h;
}
