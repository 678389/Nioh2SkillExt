/* ============================================================================
 *  rp_core.h  —  Nioh2StancePatch_v2 · 唯一口径来源（地址 / 字段 / 常量）
 *
 *  设计目标（换实现，不是换目的）：
 *    「任意武技在任意段位可装」这件事，**不改段位形参**，直接改注册表里决定
 *    可装性的三个 u8 标志位（+0x70 上 / +0x71 中 / +0x72 下，非 0 = 可装）。
 *
 *  为什么不碰段位形参（v1 的做法，已定案为病灶）：
 *    v1 在 B 入口 0xEA8CF0 / A 入口 0x1020340 里把 stance∈{2,3,4} 清零，
 *    而 Nioh2PoolPatch 的三个内联站点 site0 0xEA8DC6 / site1 0x10203DE
 *    **就在这两个函数体里**，读到恒为 0 的段位 ⇒ 池收敛永不生效。
 *    ⇒ v2 **不做任何代码钩子**：一个 E9 / E8 都不写，全 .text 零改动。
 *
 *  注册表链（本 build 实测，见 v1_chain.log）：
 *      slot   = module_base + 0x1E19C68          (u64 全局指针槽)
 *      mgr    = *(u64*)slot
 *      cont   = *(u64*)(mgr + 0xC8)
 *      pool   = *(u64*)(cont + 0x428)            ← 行基址
 *      rows   = *(u32(*)())(module_base+0x8D2F40)() = 0x438 = 1080
 *      row i  = pool + i*0xDC
 *      三个枚举器（0x1020340 / 0xEA8CF0 / 0x1030B10）内部逐字走同一条链：
 *        mov rax,[slot] ; mov rcx,[rax+0xC8] ; mov rXX,[rcx+0x428] ; 循环 +0xDC
 * ========================================================================== */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 行结构（行基址口径；旧文档的 raw 口径 = 行基址 + 8） ---- */
#define RP_STRIDE        0xDCu
#define RP_ROWS_EXPECT   1080u          /* 0x438 */
#define RP_OFF_SID       0x08u          /* u16  技能号 */
#define RP_OFF_WEAPON    0x37u          /* u8   武器号 >= 0xF = 任意 */
#define RP_OFF_KEY       0x6Cu          /* u32  键列号 0..27  ★不许碰 */
#define RP_OFF_UP        0x70u          /* u8   上段可装  ★目标 */
#define RP_OFF_MID       0x71u          /* u8   中段可装  ★目标 */
#define RP_OFF_LOW       0x72u          /* u8   下段可装  ★目标 */
#define RP_OFF_SECRET    0x98u          /* u8   SECRET 通道 ★不许碰 */

/* ---- 运行期地址（RVA；VA = GetModuleHandleW(NULL) + RVA） ---- */
#define RP_SLOT_RVA      0x1E19C68u     /* u64 全局指针槽 */
#define RP_ROWCOUNT_RVA  0x8D2F40u      /* mov eax,0x438 ; ret */
#define RP_OFF_MGR_C8    0xC8u
#define RP_OFF_POOL      0x428u

/* 字段边界硬约束：三字节 + 后面 0x26 内的字段绝不重叠 */
_Static_assert(RP_OFF_UP  == 0x70, "offset");
_Static_assert(RP_OFF_MID == RP_OFF_UP + 1 && RP_OFF_LOW == RP_OFF_UP + 2,
               "上/中/下必须是连续三字节");
_Static_assert(RP_OFF_KEY + 4 <= RP_OFF_UP, "键列号在段位三字节之前");
_Static_assert(RP_OFF_LOW < RP_OFF_SECRET && RP_OFF_SECRET < RP_STRIDE, "SECRET 在行内");
_Static_assert(RP_OFF_WEAPON < RP_OFF_KEY, "武器号在键列号之前");

/* ---------------------------------------------------------------- 账目 --- */
typedef struct RpPlan {
    unsigned rows;
    unsigned rows_changed;        /* 至少一个目标字节由 0 -> 1 的行数 */
    unsigned bytes_changed;       /* 0 -> 1 的字节数（= 改动字节总数） */
    unsigned rows_allzero_before; /* 三字节全 0 的行（改前任何段都不可见） */
    unsigned up_nz, mid_nz, low_nz; /* 该段非零行数（Apply 后即"改后"值） */
} RpPlan;

/* ------------------------------------------------------------ 纯逻辑内核 ---
 * 三个函数**零 Windows 依赖**：只吃 (base, rows, stride)，离线自检直接压同一份代码。 */

/* 只统计不写 */
void RpScan(const uint8_t* base, unsigned rows, size_t stride, RpPlan* out);

/* 只把 0 写成 1；非零原样保留（不"统一成 1"，改动面最小）。返回写入字节数 */
unsigned RpFlushApply(uint8_t* base, unsigned rows, size_t stride, RpPlan* out);

/* 全开判定：每行三字节都非零 ⇒ 1（差量重刷的"是否需要动手"判据） */
int RpAllOpen(const uint8_t* base, unsigned rows, size_t stride);

/* 目标三字节之外的全部字节的 FNV-1a 64 指纹（写前/写后相等 ⇒ 零字节变化） */
uint64_t RpHashOutside(const uint8_t* base, unsigned rows, size_t stride);

#ifdef __cplusplus
}
#endif
