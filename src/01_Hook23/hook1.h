/* K1 在调用原输入判定前校验角色与私有标记。只有命中规则时才使用调用帧内的记录副本。 */
#ifndef E4Q_HOOK1_H
#define E4Q_HOOK1_H

#include <stdint.h>
#include <stddef.h>

#include "hook2.h"      /* 记录偏移 / marker 判据 / actor vtbl：同一份定义，不许分叉 */

#ifdef __cplusplus
extern "C" {
#endif

#define HOOK1_VERSION           "K1-1.0"
#define HOOK1_SITE_RVA          0x87BF70u
#define HOOK1_PROLOGUE_LEN      7u
#define HOOK1_RESUME_RVA        (HOOK1_SITE_RVA + HOOK1_PROLOGUE_LEN)  /* 0x87BF77 */
#define HOOK1_SIG_LEN           32u                                 /* 站点表 #1 签名长 */

/* 两条被搬的指令（逐字节；第 2 条依赖第 1 条给出的 rax） */
#define HOOK1_INS0_0 0x48u   /* 48 8B C4        mov rax,rsp      （3 B） */
#define HOOK1_INS0_1 0x8Bu
#define HOOK1_INS0_2 0xC4u
#define HOOK1_INS1_0 0x48u   /* 48 89 58 08     mov [rax+8],rbx  （4 B） */
#define HOOK1_INS1_1 0x89u
#define HOOK1_INS1_2 0x58u
#define HOOK1_INS1_3 0x08u
/* +7 处必须是下一条指令的开头（48 89 70 10 = mov [rax+0x10],rsi）
 * —— 这条是"7 B 落在指令边界上"的边界证据，比"搬够 5 B 就停"强 */
#define HOOK1_INS2_0 0x48u
#define HOOK1_INS2_1 0x89u
#define HOOK1_INS2_2 0x70u
#define HOOK1_INS2_3 0x10u

/* 站点表 #1 的 32 B 期望签名（= 磁盘原版前 0x20 字节，两路互证）【字节】 */
extern const uint8_t kHook1Sig32[HOOK1_SIG_LEN];

#define HOOK1_INPUT_MGR_RVA    0x229B900u   /* inputMgr = *(void**)(base + this) */
#define HOOK1_PLAYER_STRIDE    0x1D0u       /* 每个 player 一段 */
#define HOOK1_ACT_OFFSET       0x34u        /* act 在该段内的偏移 */
#define HOOK1_ACT_L1_HELD      0x00040000u
#define HOOK1_ACT_O_PRESS      0x00080000u  /* ○ 按下沿（实测：残心+○ 的首帧） */
#define HOOK1_ACT_O_COMBO_DEPRECATED 0x00200000u
#define HOOK1_ACT_O_COMBO      HOOK1_ACT_O_COMBO_DEPRECATED
#define HOOK1_ACT_O_COMBO_HOLD 0x00240000u
#define HOOK1_ACT_L1           HOOK1_ACT_L1_HELD  /* 旧名兼容别名，与判据位同值 */
#define HOOK1_ACT_TRIANGLE     0x00100000u  /* △ */

int hook1_act_allows_skip(uint32_t act);

#define HOOK1_SKIP_GROUP0_ENV   "NIOH2_K23_SKIP_GROUP0"

extern volatile long g_k1_skip_group0;          /* 0 = 关（默认）/ 1 = 开 */

int      hook1_skip_group0_get(void);
void     hook1_skip_group0_set(int on);
int      hook1_skip_group0_parse(const char* value);  /* 纯函数：环境变量字符串 ⇒ 0/1 */
int      hook1_skip_group0_load_env(void);            /* 安装时读一次（幂等） */
int      hook1_skip_group0_reload_env(void);          /* 清"已读"标记后再读（自检用） */
/* 日志/横幅用的一行状态文本："group0-skip=OFF (default)" / "group0-skip=ON (...)" */
unsigned hook1_skip_group0_state_text(char* out, unsigned cap);

/* 真读 inputMgr 的那一半（判空 + SEH 兜底）。
 * 返回 1 = 读到了（*out_act 有效）；0 = 基址为 0 / inputMgr 为 0 / 页不可读。
 * 任何失败都必须让调用方走"不跳组"，绝不许把"读不到"当"带 ○ 组合位"。 */
int hook1_read_input_act(uintptr_t module_base, uint32_t player, uint32_t* out_act);

extern volatile uint32_t g_k1_last_act;

#define HOOK1_FRAME_SIZE        0x98u
#define HOOK1_FRAME_DEAD_OFF    0x00u
#define HOOK1_FRAME_DEAD_LEN    0x20u
#define HOOK1_FRAME_SHADOW_OFF  0x20u
#define HOOK1_FRAME_COPY_OFF    0x40u
#define HOOK1_FRAME_COPY_LEN    0x40u    /* 64 B：整块拷（含 +0x37..+0x3F 填充） */
#define HOOK1_FRAME_SELF_OFF    0x80u
#define HOOK1_FRAME_REC_OFF     0x88u

/* 返回"前两条指令合计的搬迁长度"：合法形态恒为 7（且 +7 处是第三条指令的开头）；
 * 任何形态不对（首字节 E9 / 第 2 条 modrm 不是 [rax+8],rbx / +7 不在指令边界）
 * 一律返回 0 ⇒ 拒绝装钩，绝不瞎搬。 */
int hook1_prologue_insn_len(const uint8_t* p);

/* 现场 7 B 是否等于原版 prologue */
int hook1_prologue_matches(const uint8_t* live);

typedef struct Hook1PrologueGate {
    uint8_t  live[HOOK1_SIG_LEN];   /* 最后一次读到的 32 B（前 7 就是 prologue）*/
    uint32_t waited_ms;
    uint32_t polls;
    int32_t  occupied_e9;
    int32_t  matched;
    int32_t  timed_out;
} Hook1PrologueGate;

typedef void (*Hook1GateReadFn)(void* ctx, uint8_t dst[HOOK1_SIG_LEN]);
typedef void (*Hook1GateSleepFn)(void* ctx, uint32_t ms);

#define HOOK1_GATE_TIMEOUT_MS 8000u
#define HOOK1_GATE_POLL_MS      20u

int hook1_gate_prologue(Hook1GateReadFn read, Hook1GateSleepFn sleeper, void* ctx,
                        uint32_t timeout_ms, Hook1PrologueGate* out);

/* 站点补丁规划：E9 rel32 覆盖 7 B + 回填 resume = site+7（不是 +5） */
typedef struct Hook1PatchPlan {
    uint8_t  expect[HOOK1_PROLOGUE_LEN];
    uint8_t  patch[16];                 /* 前 7 B = E9 rel32 + 2×NOP */
    uint64_t site_va;
    uint64_t resume_va;                 /* == site + 7（指令边界） */
    uint32_t patch_len;                 /* == 7，永不为 5 */
} Hook1PatchPlan;

int      hook1_plan_prologue(uint64_t site_va, const uint8_t* live,
                             const void* target, Hook1PatchPlan* out);
uint64_t hook1_decode_e9_target(const uint8_t* patch, uint64_t patch_va);

#define HOOK1_TRAMP_LEN 21
int hook1_build_trampoline(const uint8_t* site, uint64_t resume_va,
                           uint8_t out[HOOK1_TRAMP_LEN]);

typedef struct Hook1Counters {
    volatile long calls;            /* detour 被调次数                   */
    volatile long marker_hit;       /* 五个 cond u16 里命中私有区间的次数 */
    volatile long group0_skipped;   /* 造了副本并把组 0 写 0xFF 的次数   */
    volatile long type_reject;      /* actor 类型闸不符（原记录直通）    */
    volatile long act_reject;
} Hook1Counters;

#define HOOK1_MILESTONE_CALLS 1000L /* calls 首次到达这个值时写一次快照 */

unsigned hook1_snapshot_line(char* out, unsigned cap, const Hook1Counters* c);

/* 卸载汇总片段（纯函数）：
 *   "hook1 calls=N marker-hit=N group0-skipped=N type-reject=N act-reject=N"
 * 由 merged_asi.c 拼进 "K23: COUNTERS ..." 那一行。 */
unsigned hook1_summary_field(char* out, unsigned cap, const Hook1Counters* c);

typedef void (*Hook1LogFn)(const char* msg);

typedef int (*Hook1ActFn)(void* ctx, uint32_t* out_act);

typedef struct Hook1Env {
    uintptr_t   actor_vtbl;     /* base + 0x155FC50 */
    Hook1LogFn  log;            /* 可空：离线自检注入假日志；asi 里是 k23_log */
    Hook1ActFn  act_read;       /* 可空：空 ⇒ 用 game_base 走真读法 */
    void*       act_ctx;        /* 注入件的上下文（自检用） */
    uintptr_t   game_base;      /* 模块基址；0 ⇒ 读不到输入 ⇒ 不跳组（安全侧） */
    uint32_t    player;         /* player 索引（已知简化：单机战役 = 0，见说明书） */
} Hook1Env;

void* hook1_core(const Hook1Env* env, Hook1Counters* cnt,
                 void* self, const void* rec, uint8_t* copy64);

/* 汇编薄壳 call 进来的入口（用全局 env/计数）*/
void* __fastcall hook1_decide(void* self, void* rec, uint8_t* copy64);

/* 全局 env / 计数的注入（离线自检用；asi 里由 Hook1Install 填）*/
void hook1_set_env(const Hook1Env* env);
const Hook1Counters* hook1_counters_ref(void);

extern void* g_hook1_orig;             /* trampoline 地址（tramp 页首） */
void hook1_set_orig(void* tramp);

uint64_t __fastcall Hook1Detour(void* self, void* rec);

int __fastcall hook1_frame_probe(void* self, void* rec,
                                 uint8_t out_dead[0x20], uint8_t out_copy[0x40]);
void __fastcall hook1_test_tramp(void);

void __fastcall hook1_frame_layout(uint32_t out[6]);

#ifdef DSH_BUILD_INSTALL
int  Hook1Install(void);        /* 0 = OK，非 0 = 失败码（不装假成功） */
void Hook1Uninstall(void);
int  Hook1IsInstalled(void);
const Hook1Counters* Hook1GetCounters(void);
#endif

#ifdef __cplusplus
}
#endif
#endif /* E4Q_HOOK1_H */
