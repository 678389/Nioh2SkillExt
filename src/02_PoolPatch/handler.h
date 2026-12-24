/* 技能行判定接口。row8 指向行首 + 8，键列位于 row8 + 0x64。 */
#ifndef NIOH2_INP_HANDLER_H
#define NIOH2_INP_HANDLER_H

#include <stddef.h>

#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 编译期开关 ---------------------------------------------------------- */
/* 键 10/11 默认按 32 位读取，超过 0xFFFF 则拒绝该行。
 * 实测 1080 行的 +0x0A 和 +0x0B 均为 0。设为 1 时仅读取 u16。
 * ⚠ 非 10/11 路径**两种情况都不读技能号**，所以本开关不影响硬约束 #1。 */
#ifndef NIOH2_INP_HANDLER_MOVZX_SKILLID
#define NIOH2_INP_HANDLER_MOVZX_SKILLID 0
#endif

/* ---- 行内字段偏移（口径：row8 = 行+0x08）-------------------------------- */
#define NIOH2_INP_OFF_SKILL_ID     0x00u   /* 行 + 0x08 */
#define NIOH2_INP_OFF_KEY_COLUMN   0x64u   /* 行 + 0x6C */
#define NIOH2_INP_OFF_ROW_ID       (-8)    /* row8 - 8 = 行 + 0x00（探针用） */

/* 虚拟键 10 与 11 使用白名单。 */
#define NIOH2_INP_VCOL_FIRST       10u
#define NIOH2_INP_VCOL_LAST        11u
#define NIOH2_INP_VCOL_MASK        0xFFFFFFFEu

/* 仅供实验使用，产品不填充额外规则。 */
#define NIOH2_INP_MAX_RULES        256

typedef struct Nioh2InpRule {
    unsigned short skillId;
    unsigned short key;          /* 键列号 0..27（u16 留余量） */
} Nioh2InpRule;                  /* 4 B */

/* ---- 判据来源（日志/自检用）------------------------------------------- */
#define NIOH2_INP_SRC_CMP          0   /* 原逻辑：cmp [行+0x6C],键号                */
#define NIOH2_INP_SRC_WL           1   /* 白名单位图命中（wl 模块 Wl_CanOccupy）    */
#define NIOH2_INP_SRC_WL_MISS      2   /* 白名单可用但未命中 ⇒ 拒绝                  */
#define NIOH2_INP_SRC_FALLBACK     3   /* 白名单未就绪 ⇒ 退回原逻辑                  */
#define NIOH2_INP_SRC_RULE         4   /* 规则表命中                                 */
#define NIOH2_INP_SRC_LEGACYBITS   5   /* I1 兼容位图命中（WlSet 叠加层）            */

/* ---- 统计（只增计数，不含日志回调开销）-------------------------------------- */
typedef struct Nioh2InpStats {
    volatile long long qOther;    /* 非 10/11 键号被问了几次      */
    volatile long long qKey10;    /* 键 10 被问了几次             */
    volatile long long qKey11;
    volatile long long aKey10;    /* 键 10 accept 几次            */
    volatile long long aKey11;
    volatile long long fbKey10;   /* 键 10 因白名单未就绪而退回几次 */
    volatile long long fbKey11;
    volatile long long wlQueries; /* 真正问了 wl 模块几次          */
} Nioh2InpStats;

/* 日志接收器：handler 自己不碰文件，由 pool_module.c 装一个上限封顶的 sink。
 * key 只可能 ∈ {10,11}（非 10/11 路径不回调，避免每行刷爆日志）。
 * v2：多传武器号与段位（收敛判据的上下文），便于日志直接读出"这一行属于哪把武器哪一段"。 */
typedef void (*Nioh2InpLogFn)(unsigned key, unsigned skillId, int verdict, int source,
                              unsigned weapon, unsigned stance);

/* 技能行判定 */
/* 返回 al ∈ {0,1}（高位无意义；cave 侧靠入口 thunk 的 movzx 钉成 0/1） */
bool Nioh2Inp_HandlerC(const void* row8, int keyIndex);

/* ---- v2 新增：带上下文的判定（路线 C）-----------------------------------
 * weapon/stance 由桩从站点现场寄存器取出：weapon ∈ 0..10（11..255 未解）、
 * stance ∈ {2=上, 3=中, 4=下}（0=COMMON / 1=SECRET 未解）。
 * 非法上下文 ⇒ **fail-open**（退回 Nioh2Inp_HandlerC 的逐值结果），绝不收空菜单。 */
bool Nioh2Inp_HandlerCScoped(const void* row8, int keyIndex, unsigned weapon, unsigned stance);

/* 当前是否启用作用域判据（pool_module 按 ini 置位；0 ⇒ Scoped 等价于 HandlerC） */
void Nioh2Inp_SetScopeMode(int on);
int  Nioh2Inp_GetScopeMode(void);

/* 按武器和段位累积两列去重结果，位下标为当前白名单下标。 */
#define NIOH2_INP_ACC_WORDS   64                     /* 4096 bit */
int  Nioh2Inp_AcceptMask(unsigned weapon, unsigned stance, unsigned long long* out, int nWords);
int  Nioh2Inp_AcceptCount(unsigned weapon, unsigned stance);   /* 不同技能号个数 */
void Nioh2Inp_AcceptReset(void);

/* ---- 探针版：额外吃一个架势类型（由 asm thunk 从 r15d/esi 抓）---------- */
bool Nioh2Inp_ProbeC(const void* row8, int keyIndex, unsigned stanceType);

/* ---- 取 handler 绝对地址 ----------------------------------------------- */
void*         Nioh2Inp_HandlerAddress(void);
extern void*  g_Nioh2InpHandlerAddr;

/* ---- 白名单接入（K4 新增）---------------------------------------------
 * 不改 wl.h：本模块只**调用** Wl_Init / Wl_CanOccupy / Wl_Count，就绪状态记在
 * 自己这里（g_wlReady）。为什么需要就绪标志：Wl_CanOccupy 返回 bool，无法区分
 * 「不在白名单」和「没初始化」；而需求要求后者必须**退回原逻辑**而不是拒绝。 */
void Nioh2Inp_PoolInitWhitelist(void);        /* = Wl_Init() + ready=1 */
void Nioh2Inp_PoolSetWhitelistReady(int on);  /* 自检用：模拟未初始化/失联 */
int  Nioh2Inp_PoolWhitelistReady(void);
int  Nioh2Inp_PoolWhitelistAvailable(void);   /* ready && Wl_Count() > 0 */
int  Nioh2Inp_PoolKeyIsVirtual(unsigned key); /* 10/11 ⇒ 1 */

/* 键 10 和 11 使用 wl 模块的表。 */

/* ---- 扩展规则表 API（默认空；产品路径不调用）--------------------------- */
int  Nioh2Inp_RuleAdd(unsigned short skillId, unsigned key);
int  Nioh2Inp_RuleAddMulti(unsigned short skillId, const unsigned* keys, int count);
int  Nioh2Inp_RuleRemove(unsigned short skillId, unsigned key);
void Nioh2Inp_RuleClear(void);
int  Nioh2Inp_RuleCount(void);

/* ---- 探针 API ---------------------------------------------------------- */
typedef struct InpProbeRec {
    unsigned            seq;     /* +0x00 递增序号                        */
    unsigned            stance;  /* +0x04 架势类型（r15d / esi）          */
    unsigned            key;     /* +0x08 键号（edx）                     */
    unsigned            hit;     /* +0x0C handler 返回值 0/1              */
    unsigned long long  row8;    /* +0x10 rcx（行+8）                     */
    unsigned long long  rid;     /* +0x18 行 id（*(u32*)(row8-8)）        */
} InpProbeRec;                   /* 0x20 B */

#define NIOH2_INP_PROBE_SLOTS      1024

void Nioh2Inp_ProbeEnable(int on);
int  Nioh2Inp_ProbeIsOn(void);
void Nioh2Inp_ProbeReset(void);
unsigned Nioh2Inp_ProbeCount(void);
int  Nioh2Inp_ProbeGet(unsigned index, InpProbeRec* out);

/* 运行期间记录切段和阶段性计数。 */
#define NIOH2_INP_TRACK_EVERY      500

typedef void (*Nioh2InpTextFn)(const char* line);

void Nioh2Inp_SetTextSink(Nioh2InpTextFn fn);   /* pool_module 装 LogRaw */
void Nioh2Inp_TrackReset(void);                 /* 自检/重载：清零跟踪状态（不动 g_acc） */
void Nioh2Inp_TrackFlush(void);                 /* 收尾：把最后一段结算成一行 slot */

/* ---- 统计 / 日志 ------------------------------------------------------- */
const Nioh2InpStats* Nioh2Inp_Stats(void);
void Nioh2Inp_StatsReset(void);
void Nioh2Inp_SetLogSink(Nioh2InpLogFn fn);

#ifdef __cplusplus
}
#endif
#endif /* NIOH2_INP_HANDLER_H */
