/* ============================================================================
 *  rp_watch.h  —  重刷时机（看门狗线程）
 * ========================================================================== */
#pragma once
#include <stdint.h>
#include "rp_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 累计账目（日志汇总用） */
typedef struct RpTotals {
    unsigned flushes;      /* 实际动过手的刷写次数 */
    unsigned relocs;       /* 行基址变化的次数（= 注册表被重建/重分配） */
    unsigned refills;      /* 基准址下又冒出 0 的次数（= 内容被回写） */
    unsigned rowsTouched;  /* 累计"由 0 变 1 的行"次数（跨次累加） */
    unsigned bytesTouched; /* 累计写入字节数 */
    int      lastAllOpen;
    unsigned lastRows;
    uint64_t lastPool;
} RpTotals;

void RpWatchStart(const RpCfg* cfg, void* selfModule);
void RpWatchStop(void);
void RpTotalsGet(RpTotals* out);

#ifdef __cplusplus
}
#endif
