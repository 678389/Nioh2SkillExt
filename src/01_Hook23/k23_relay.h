/* 检查相对跳转距离，规划近距中继。所有长度和落点均在提交站点前验证。 */
#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define K23_RELAY_LEN            14u
#define K23_RELAY_PAGE           0x1000u     /* 每个钩子独占一页，卸载即整页释放 */
#define K23_RELAY_OP_FF25        0xFFu
#define K23_RELAY_E9             0xE9u
#define K23_RELAY_NOP            0x90u

#define K23_RELAY_LIMIT_LL       0x7FFF0000LL
#define K23_RELAY_LIMIT_HEX      "0x7FFF0000"

/* 失败原因的公共前缀：hook2.c / hook3.c 的日志与自检断言共用这一个字面量，
 * 避免"日志说一套、代码判一套"。 */
#define K23_RELAY_WHY_UNAVAILABLE "relay unavailable"

typedef struct K23RelayAllocator {
    void* (*alloc)(void* ctx, unsigned len);
    void  (*free)(void* ctx, void* p);
    void* ctx;              /* 系统分配器用它传 host_mod（宿主模块基址） */
} K23RelayAllocator;

#define K23_RELAY_MODE_DIRECT    0
#define K23_RELAY_MODE_RELAY     1

typedef struct K23RelayPlan {
    int      mode;              /* K23_RELAY_MODE_*                                  */
    uint64_t site_va;           /* 站点绝对地址（host + RVA）                        */
    uint64_t detour_va;         /* detour 绝对地址（asi 里的函数）                   */
    uint64_t target_va;         /* E9 真正指向谁：DIRECT ⇒ detour / RELAY ⇒ cave     */
    uint64_t relay_va;          /* cave 绝对地址；DIRECT 时为 0                       */
    int64_t  direct_dist;       /* detour - (site+5)：直跳位移（超界才是走 cave 的理由）*/
    int64_t  site_dist;         /* target - (site+5)：实际落笔的位移                  */
    unsigned cover_len;         /* 站点覆盖字节数：K2 = 5 / K3 = 7                    */
    uint8_t  site_patch[16];    /* 前 cover_len 字节 = E9 rel32 (+ NOP 填充)          */
} K23RelayPlan;

int64_t  k23_rel32_dist(uint64_t site_va, uint64_t target_va);
int      k23_rel32_fits(uint64_t site_va, uint64_t target_va);
int      k23_rel32_encode(uint8_t dst[5], uint64_t site_va, uint64_t target_va);
uint64_t k23_rel32_decode(const uint8_t patch[5], uint64_t site_va);

int k23_relay_plan(uint64_t site_va, uint64_t detour_va, unsigned cover_len,
                   const K23RelayAllocator* alloc,
                   K23RelayPlan* out, char* why, unsigned whyCap);

int k23_relay_commit(uint8_t site16[16], unsigned cover_len, const K23RelayPlan* plan);

void* k23_relay_alloc_near(void* ctx, unsigned len);
void  k23_relay_free_near(void* ctx, void* p);

extern const K23RelayAllocator k23_relay_sys_allocator;

#ifdef __cplusplus
}
#endif
