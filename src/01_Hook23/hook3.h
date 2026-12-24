/* K3 在 D008 指定的查询中核对单个栏位。普通扫描跳过第 10 格，以免扩展槽改变原按键的技能判断。 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "tls.h"

#define DSH_HOOK3_SITE_INDEX      2u
#define DSH_HOOK3_RVA             0x7D8D60u
#define DSH_HOOK3_PROLOGUE_LEN    7u
#define DSH_HOOK3_RESUME_RVA      (DSH_HOOK3_RVA + DSH_HOOK3_PROLOGUE_LEN)   /* = 0x7D8D67 */
#define DSH_HOOK3_BODY_LEN        0x49u                                      /* 73 B，不是 39 B */
#define DSH_HOOK3_SIG_LEN         32u

#define DSH_T2_TABLE_OFF          0x218u   /* tbl = *(void**)(T2 + 0x218) */
#define DSH_SLOT_HEADER_OFF       0x458u   /* row = tbl + (w*3+s)*0x3E + 0x458 */
#define DSH_SLOT_ROW_STRIDE       0x3Eu    /* 0x3E = 62 = 31 格 x u16 */
#define DSH_SLOT_COL_COUNT        0x1Fu    /* 上界 31（0x7D8D9D cmp r10,0x1F） */

#define DSH_SHADOW_COL            10u      /* 影子槽 = 第 10 格（col 10，字节偏移 0x14） */

#define DSH_TRAMP_LEN             21

#define DSH_GATE_TIMEOUT_MS       8000u
#define DSH_GATE_POLL_MS          20u

typedef struct DshPrologueGate7 {
    uint8_t  live[DSH_HOOK3_PROLOGUE_LEN];  /* 最后一次读到的 7 B（超时日志用它） */
    uint32_t waited_ms;
    uint32_t polls;
    int32_t  occupied_e9;                   /* 首字节 0xE9 ⇒ 别人已占位 */
    int32_t  matched;
    int32_t  timed_out;
} DshPrologueGate7;

typedef void (*DshGateReadFn)(void* ctx, uint8_t dst[DSH_HOOK3_PROLOGUE_LEN]);
typedef void (*DshGateSleepFn)(void* ctx, uint32_t ms);

/* 返回 true = 可以继续装钩；false = 拒绝（看 out->occupied_e9 / timed_out）。
 * 本函数没有任何写站点的路径 —— 拒绝时现场 7 B 一个都没动。 */
bool DshGatePrologue7(DshGateReadFn read, DshGateSleepFn sleeper, void* ctx,
                      uint32_t timeout_ms, DshPrologueGate7* out);

/* 现场 7 B 是否等于期望原版 prologue（4C 8B 99 18 02 00 00） */
bool DshPrologueMatches7(const uint8_t* live);

/* 原函数（trampoline）。类型必须与原函数一致：4 个寄存器参数、无栈参、返回 al */
typedef bool (__fastcall *DshFn7D8D60)(void* T2, uint32_t w, uint32_t s, uint32_t skill);

extern DshFn7D8D60 g_dsh_orig3;

bool __fastcall DshDetour3(void* T2, uint32_t w, uint32_t s, uint32_t skill);

extern const uint8_t kDshSig3[DSH_HOOK3_SIG_LEN];

extern const uint8_t kDshSiteBytes[DSH_HOOK3_BODY_LEN];

int DshX64InsnLen(const uint8_t* code, int avail);

/* 该指令是否含 RIP-relative 寻址（搬字节时必须重定位的东西） */
bool DshX64HasRipRelative(const uint8_t* code, int len);

bool DshSigMatches(const uint8_t* site);

/* 构建 trampoline。返回写入的字节数（应为 21），0 = 拒绝构建。
 *   resume_va = 模块基址 + DSH_HOOK3_RESUME_RVA（绝对地址，不是 RVA） */
int DshBuildTrampoline(const uint8_t* site, uint64_t resume_va, uint8_t out[DSH_TRAMP_LEN]);

#ifdef DSH_BUILD_INSTALL
bool DshInstallHook3(uint8_t* base);
void DshUninstallHook3(void);       /* 反序卸载：还原 7 B 原字节 + 释放 trampoline */
int  DshHook3IsInstalled(void);
#endif

extern volatile long g_dsh_hits;          /* detour 被调次数 */
extern volatile long g_dsh_passthru;
extern volatile long g_dsh_private;       /* 走了 A 路（定向只比一格）的次数 */
extern volatile long g_dsh_guard_reject;  /* 守卫拒绝的次数 */
extern volatile long g_dsh_orig_missing;  /* orig 未装配的次数（B 路自实现后恒为 0） */
