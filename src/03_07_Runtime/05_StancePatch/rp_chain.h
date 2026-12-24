/* ============================================================================
 *  rp_chain.h  —  注册表链解析 + 结构自检（只读，不写一个字节）
 * ========================================================================== */
#pragma once
#include <stdint.h>
#include "rp_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RP_SAMPLES 16u

typedef struct RpChain {
    uint64_t host;         /* GetModuleHandleW(NULL) */
    uint64_t slotVa;       /* host + 0x1E19C68 */
    uint64_t slotVal;      /* *(u64*)slotVa */
    uint64_t mgr;          /* slotVal */
    uint64_t cont;         /* *(u64*)(mgr + 0xC8) */
    uint8_t* pool;         /* *(u64*)(cont + 0x428)  行基址 */
    unsigned rows;         /* 0x8D2F40()，本 build 必须 = 1080 */
    unsigned sampleSid[RP_SAMPLES];
    unsigned sampleKey[RP_SAMPLES];
    unsigned sampleWeapon[RP_SAMPLES];
    unsigned sampleUp[RP_SAMPLES];
    unsigned sampleMid[RP_SAMPLES];
    unsigned sampleLow[RP_SAMPLES];
    unsigned sampleSecret[RP_SAMPLES];
    unsigned sidUnique;    /* 抽样里唯一 sid 数（弱判据，只做日志） */
} RpChain;

/* 解析 + 自检。返回 1 成功；0 失败（why 说明卡在哪一环）。
 * 判据（任一不过即失败，一个字节都不写）：
 *   ① 每一环指针非 0
 *   ② 行数 == 1080（其它 build 一律不动）
 *   ③ 整表 [pool, pool+1080*0xDC) 已提交
 *   ④ 抽样 16 行的 sid < 0x10000 且键列号 <= 0x1F（域判据） */
int RpChainResolve(RpChain* c, char* why, unsigned whyCap);

#ifdef __cplusplus
}
#endif
