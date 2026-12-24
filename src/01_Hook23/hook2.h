/* K2 校验技能、栏位与习得条件。调用原函数期间，当前线程的 D008 指向本帧的列号与技能号。退出或展开时恢复上一层指针。 */
#ifndef E4Q_HOOK2_H
#define E4Q_HOOK2_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOOK2_VERSION          "K2-1.0"

#define HOOK2_SITE_RVA         0x87BE70u   /* 站点表 #0（不是 #1）           */
#define HOOK2_PROLOGUE_LEN     5u
#define HOOK2_RESUME_RVA       (HOOK2_SITE_RVA + HOOK2_PROLOGUE_LEN)  /* 0x87BE75 */

#define HOOK2_BF70_SITE_RVA    0x87BF70u
#define HOOK2_BF70_PROLOGUE_LEN 7u

#define HOOK2_ACTOR_VTBL_RVA   0x155FC50u  /* 类型闸：*self == base+0x155FC50 */
#define HOOK2_SKILLMGR_RVA     0x1E66418u  /* skillMgr 单例槽（每次调用现读）*/
#define HOOK2_FN_798930_RVA    0x798930u   /* 武器索引（12 路跳表）          */
#define HOOK2_FN_A24660_RVA    0xA24660u   /* 已学/持有（第 2 参必须传）     */

/* 原 prologue 首 5 字节（站点表 #0 签名前 5 B，【字节】） */
#define HOOK2_PROLOGUE_0 0x48u
#define HOOK2_PROLOGUE_1 0x89u
#define HOOK2_PROLOGUE_2 0x5Cu
#define HOOK2_PROLOGUE_3 0x24u
#define HOOK2_PROLOGUE_4 0x08u

extern const uint8_t hook2_prologue_expect[HOOK2_PROLOGUE_LEN];

#define HOOK2_MARKER_LO        0x2FDu
#define HOOK2_MARKER_HI        0x303u
#define HOOK2_MARKER_LB_B      0x2FDu   /* LB+B 按下        → 列 10 */
#define HOOK2_MARKER_DODGE_HOLD 0x2FEu  /* 闪避长按重攻击   → 列 11 */
#define HOOK2_MARKER_UNKNOWN   0x2FFu
#define HOOK2_MARKER_RELEASE   0x300u   /* 松手             → 列 11 */
#define HOOK2_MARKER_HOLD      0x301u   /* hold 计时器       → 硬 false */
#define HOOK2_MARKER_GRP_A     0x302u   /* 输入组重映射 A    → 普通路由 */
#define HOOK2_MARKER_GRP_B     0x303u   /* 输入组重映射 B    → 普通路由 */

int hook2_in_private_marker(uint16_t v);

#define REC_OFF_COND           0x00u   /* u16 cond[5]                     */
#define REC_OFF_GRP0_IN        0x0Bu
#define REC_OFF_GRP0_TRIG      0x0Cu
#define REC_OFF_GRP1_IN        0x0Du
#define REC_OFF_GRP1_TRIG      0x0Eu
#define REC_OFF_Q0             0x10u
#define REC_OFF_ANIM_ID        0x14u
#define REC_OFF_GATE24         0x24u   /* s16 段位闸（原函数内部，本钩不读）*/
#define REC_OFF_MASK31         0x31u   /* 5 bit 极性位（A3）              */
#define REC_OFF_SKILL_ID       0x2Cu

/* MotNode（self，RTTI ?AVCActModuleActionMotNode@@） */
#define SELF_OFF_VTBL          0x00u
#define SELF_OFF_TIME          0x28u   /* f32 帧时间戳                    */
#define SELF_OFF_MODULE        0x50u   /* CActModule*；判非空             */
#define SELF_OFF_ACTION        0x58u   /* 动作持有者；+0x20 = node         */
#define SELF_OFF_FLAGS_F0      0xF0u   /* & 5 == 0（0x301 硬 false 前置） */
#define SELF_OFF_STANCE        0x340u  /* u32 段位索引，要求 < 3          */

/* 动作节点 */
#define ACT_OFF_NODE           0x20u
#define NODE_OFF_ACT_ID        0xA0u   /* u32 当前动作 id                 */

#define MODULE_OFF_OWNER       0x270u
#define OWNER_OFF_TBL          0x218u  /* u16* 槽表基址                   */
#define OWNER_OFF_T_A          0x9B0u  /* 内联默认副本                    */
#define OWNER_OFF_T_B          0xBE8u  /* 非零优先（每帧深拷贝）          */

#define SLOT_ROW_STRIDE        0x3Eu   /* 一行 = 31 列 × u16              */
#define SLOT_COL_BASE          0x458u
#define SLOT_GEOM_W_MAX        0x0Fu   /* w < 0xF                         */
#define SLOT_GEOM_S_MAX        0x03u   /* s < 3                           */
#define SLOT_COL_NONE          0xFFFFFFFFu  /* 哨兵：不重定向              */
#define SLOT_COL10             10u
#define SLOT_COL11             11u

/* 白名单位语义：bit0 = 可占第 10 列；bit1 = 可占第 11 列 */
#define WL_BIT_COL10           0x01u
#define WL_BIT_COL11           0x02u

/* 私有路径专用：0x301 硬 false 的 (actor+0xF0)&5 */
#define SELF_FLAGS_F0_FORBID   0x05u

#pragma pack(push, 4)
typedef struct Hook2TlsD008 {
    uint32_t col;      /* +0x00  10 / 11 / 0xFFFFFFFF          */
    uint32_t sid;      /* +0x04  = *(uint32_t*)(rec + 0x2C)    */
} Hook2TlsD008;
#pragma pack(pop)

/* release 窗口（d018，堆 0x20） */
#define D018_OFF_SELF          0x00u
#define D018_OFF_NODE          0x08u
#define D018_OFF_ANIM_ID       0x10u
#define D018_OFF_OLD_TARGET    0x14u
#define D018_OFF_TIME          0x18u
#define D018_OFF_CHANGED       0x1Cu
#define D018_SIZE              0x20u

/* follow-up（d010，堆 0x18）：+0x14 = 有效位（本钩在 0x300 时清 0） */
#define D010_OFF_VALID         0x14u

#define HOOK2_TLS_D008         0
#define HOOK2_TLS_D010         1
#define HOOK2_TLS_D018         2
#define HOOK2_TLS_COUNT        3

typedef struct Hook2Env Hook2Env;

/* 前向声明：里程碑回调的形参类型（完整定义在本文件后半段）*/
struct Hook2Counters;

struct Hook2Env {
    /* 类型闸常量 = 运行时 base + 0x155FC50 */
    uintptr_t actor_vtbl;

    /* skillMgr 单例：优先用槽地址现读（安装后可能才被赋值） */
    void**    skill_mgr_slot;
    void*     skill_mgr;             /* skill_mgr_slot == NULL 时用它      */

    /* 白名单查表：返回 bit0/bit1 */
    uint32_t (*wl_bits)(uint16_t sid);

    /* vtbl+0x1D0 (0x895080) —— A1：必须传 self */
    uint32_t (*vt_1d0)(void* self);
    /* 0x798930(武器对象id) → 武器索引 */
    uint32_t (*fn_798930)(uint32_t weapon_obj_id);
    /* 0xA24660(skillMgr, sid) —— A6：第 2 参必须传 (uint16_t)技能号 */
    uint8_t  (*fn_a24660)(void* skill_mgr, uint16_t sid);

    uint16_t (*fn_h4700)(const Hook2Env* env, void* self, uint32_t col);

    /* TLS / 堆 / 原函数 / rbx */
    void*    (*tls_get)(uint32_t block);
    void     (*tls_set)(uint32_t block, void* value);
    void*    (*alloc)(size_t size);
    uint64_t (*call_orig)(void* self, void* rec);
    uint64_t (*read_rbx)(void);

    volatile int32_t* g_release_gate;
    volatile int32_t* g_follow_gate;
    volatile int32_t* g_seen;

    void (*log_once)(const char* msg);
    void (*on_milestone)(const struct Hook2Counters* cnt);   /* calls 首次到 1000 时回调（可空）*/

    int rbx_assert_enabled;
};

typedef struct Hook2Counters {
    volatile long calls;
    volatile long marker_hit;         /* 五个 cond u16 里命中私有区间的次数（K1 版新增）*/
    volatile long tls_write;          /* 往 d008 写 {col,sid} 的次数（K1 版新增）    */
    volatile long reject_301;         /* 0x301 硬 false（不调 orig）       */
    volatile long reject_whitelist;   /* 白名单闸拒（直通 orig）          */
    volatile long reject_type;        /* actor 类型闸不符（直通 orig）    */
    volatile long reject_private;     /* 私有路径槽值/持有不成立（硬 false）*/
    volatile long pass_private;       /* 私有路径复核通过                 */
    volatile long orig_calls;
    volatile long arm_release;        /* d018 布防次数                    */
    volatile long clear_release;      /* d3d0 撤防次数                    */
    volatile long clear_follow;       /* d3dc 撤防次数                    */
    volatile long rbx_mismatch;       /* rbx 快照不一致（按拒绝处理）     */
    volatile long seen_2fd;           /* 一次性证据日志：0x2FD            */
    volatile long seen_2fe;           /* 一次性证据日志：0x2FE            */
} Hook2Counters;

/* calls 首次到达这个值时写一次快照（只一次；热路径上只多一次比较） */
#define HOOK2_MILESTONE_CALLS 1000L

unsigned hook2_snapshot_line(char* out, unsigned cap, const Hook2Counters* c);
unsigned hook2_summary_field(char* out, unsigned cap, const Hook2Counters* c);

static __inline int hook2_ok_from_raw(uint64_t raw)
{
    return (int)(raw & 0xFFu) != 0;
}

static __inline uint64_t hook2_ret_from_raw(uint64_t raw)
{
    return raw & 0xFFu;
}

uint32_t hook2_wl_bits(uint16_t sid);
int      hook2_wl_count(void);
/* 按序号取表项（自检用：证明全表严格升序 + 每一项都能被二分查找命中）。
 * idx 越界返回 0；out_* 可为 NULL。 */
int      hook2_wl_entry(int idx, uint16_t* out_sid, uint8_t* out_bits);

typedef struct Hook2PatchPlan {
    uint8_t  expect[HOOK2_PROLOGUE_LEN];  /* 期望现场字节                     */
    uint8_t  patch[HOOK2_PROLOGUE_LEN];   /* E9 rel32                         */
    uint64_t site_va;                     /* 补丁落点                         */
    uint64_t resume_va;                   /* == site_va + 5（指令边界）       */
    uint32_t patch_len;                   /* == 5（永不为 7）                 */
} Hook2PatchPlan;

/* 返回该 5 字节是否恰好是“一条完整指令”（mov [rsp+disp8],rbx）；
 * 是 ⇒ 返回指令长度（5）；不是 ⇒ 返回 0。 */
int hook2_prologue_insn_len(const uint8_t* p);

/* 填 plan：校验现场 5 B、算 E9 rel32（目标 = detour）、回跳地址 = site+5。
 * 现场不等于期望字节 / 现场是别人的 E9 ⇒ 返回 0（不装钩）。 */
int hook2_plan_prologue(uint64_t site_va, const uint8_t* live,
                        void (*detour)(void), Hook2PatchPlan* out);

/* 从 E9 rel32 反解目标（自检用，验证编码正确） */
uint64_t hook2_decode_e9_target(const uint8_t* patch, uint64_t patch_va);

#define HOOK2_GATE_TIMEOUT_MS  8000u   /* 默认等 8 s                          */
#define HOOK2_GATE_POLL_MS       20u   /* 每 20 ms 一轮                       */

typedef struct Hook2PrologueGate {
    uint8_t  live[HOOK2_PROLOGUE_LEN];  /* 最后一次读到的 5 B（超时日志用它） */
    uint32_t waited_ms;                 /* 实际等了多少 ms                     */
    uint32_t polls;                     /* 读了几次（含首读）                  */
    int32_t  occupied_e9;               /* 首字节 0xE9 ⇒ 别人已占位            */
    int32_t  matched;                   /* 1 = 现场已是原版 prologue           */
    int32_t  timed_out;
} Hook2PrologueGate;

typedef void (*Hook2GateReadFn)(void* ctx, uint8_t dst[HOOK2_PROLOGUE_LEN]);
typedef void (*Hook2GateSleepFn)(void* ctx, uint32_t ms);

/* 返回 1 = 可以继续装钩（matched=1）；0 = 拒绝（看 out->occupied_e9 / timed_out）。
 * 只读不改：本函数没有任何写站点的路径。 */
int hook2_gate_prologue(Hook2GateReadFn read, Hook2GateSleepFn sleeper, void* ctx,
                        uint32_t timeout_ms, Hook2PrologueGate* out);

/* 现场 5 B 是否等于期望原版 prologue（48 89 5C 24 08） */
int hook2_prologue_matches(const uint8_t* live);

/* asm 薄壳（hook2_stub.asm，ml64）：读当前 rbx 快照 —— C 里取不到 rbx */
uint64_t __fastcall hook2_read_rbx(void);

uint32_t hook2_slot_candidate(const Hook2Env* env, void* self, uint32_t col);

uint32_t hook2_slot_candidate_col10(const Hook2Env* env, void* self);

uint16_t hook2_h4700_impl(const Hook2Env* env, void* self, uint32_t col);

uint64_t hook2_core(const Hook2Env* env, void* self, void* rec, Hook2Counters* cnt);

#ifdef HOOK2_WITH_MINHOOK
int  Hook2Install(void);       /* 0 = OK，非 0 = 失败码（不装假成功）  */
void Hook2Uninstall(void);
int  Hook2IsInstalled(void);
const Hook2Counters* Hook2GetCounters(void);
#else
/* 自检/单元测试构建下不提供安装层，避免任何“能装钩”的假象 */
#endif

#ifdef __cplusplus
}
#endif
#endif /* E4Q_HOOK2_H */
