/* ============================================================================
 *  rp_mem.h  —  页保护闸 + 带保护/快照的刷写（这是**唯一**写内存的入口）
 * ========================================================================== */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "rp_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 一次刷写的完整证据（日志与离线自检共用这一份结构） */
typedef struct RpResult {
    RpPlan   plan;            /* 改前账目 + 改后每段非零行数 */
    unsigned wrote;           /* 实际写入字节数 */
    int      protectChanged;  /* 1 = 原保护不可写，做过 VirtualProtect */
    unsigned protQueryBefore; /* 改前保护位 */
    unsigned protSet;         /* 中间态（仅 protectChanged=1 时有效） */
    unsigned protAfterRestore;/* 恢复后保护位 */
    int      protectRestored; /* 1 = 已恢复原保护 */
    int      hashChecked;
    int      hashPass;        /* 1 = 目标三字节之外零字节变化 */
    uint64_t hashBefore;
    uint64_t hashAfter;
    int      rangeOk;
} RpResult;

/* [addr, addr+len) 是否整段 MEM_COMMIT（防越界写） */
int RpRangeCommitted(const void* addr, size_t len);

/* 带闸刷写：VirtualQuery -> VirtualProtect 可写 -> 刷 -> 恢复原保护 -> 快照比对
 * 返回写入字节数；0 表示无需写或失败（失败原因写进 why） */
unsigned RpFlushGuarded(uint8_t* pool, unsigned rows, size_t stride, int doHash,
                        RpResult* out, char* why, unsigned whyCap);

#ifdef __cplusplus
}
#endif
