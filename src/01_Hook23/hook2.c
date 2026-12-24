/* K2 校验技能、栏位与习得条件。调用原函数期间，当前线程的 D008 指向本帧的列号与技能号。退出或展开时恢复上一层指针。 */
#include <windows.h>
#include <string.h>
#include <stdlib.h>

#include "hook2.h"
#include "k23_diag.h"

#include "k23_glue.h"

const uint8_t hook2_prologue_expect[HOOK2_PROLOGUE_LEN] = {
    HOOK2_PROLOGUE_0, HOOK2_PROLOGUE_1, HOOK2_PROLOGUE_2,
    HOOK2_PROLOGUE_3, HOOK2_PROLOGUE_4
};

typedef struct Hook2WlEntry {
    uint16_t sid;
    uint8_t  bits;
} Hook2WlEntry;

static const Hook2WlEntry g_wl[] = {
#include "ni27_wl.inc"
};

#define G_WL_COUNT (sizeof(g_wl) / sizeof(g_wl[0]))

int hook2_wl_count(void)
{
    return (int)G_WL_COUNT;
}

uint32_t hook2_wl_bits(uint16_t sid)
{
    size_t lo = 0, hi = G_WL_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_wl[mid].sid == sid) return (uint32_t)g_wl[mid].bits;
        if (g_wl[mid].sid < sid) lo = mid + 1; else hi = mid;
    }
    return 0u;
}

/* 按序号取表项（只给自检用：真跑的那张表是否严格升序、二分是否命中每一项）。
 * 越界返回 0；出参可为 NULL。运行时路径不调用它。 */
int hook2_wl_entry(int idx, uint16_t* out_sid, uint8_t* out_bits)
{
    if (idx < 0 || (size_t)idx >= G_WL_COUNT) return 0;
    if (out_sid  != NULL) *out_sid  = g_wl[idx].sid;
    if (out_bits != NULL) *out_bits = g_wl[idx].bits;
    return 1;
}

int hook2_in_private_marker(uint16_t v)
{
    /* (uint16_t)(v - 0x304) > 0xFFF8  ⇔  v ∈ [0x2FD, 0x303] */
    return (uint16_t)((uint16_t)(v - 0x0304u)) > 0xFFF8u;
}

static char* k2c_str(char* p, const char* s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char* k2c_dec(char* p, long v)
{
    char     tmp[24];
    int      n = 0;
    uint64_t u;
    if (v < 0) { *p++ = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else u = (uint64_t)v;
    do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u != 0);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

unsigned hook2_snapshot_line(char* out, unsigned cap, const Hook2Counters* c)
{
    char*    p;
    unsigned n;

    if (out == NULL || cap < 80u || c == NULL) return 0;
    p = k2c_str(out, "K2: SNAPSHOT first 1000 calls: calls=");
    p = k2c_dec(p, (long)c->calls);
    p = k2c_str(p, " marker-hit=");
    p = k2c_dec(p, (long)c->marker_hit);
    p = k2c_str(p, " tls-write=");
    p = k2c_dec(p, (long)c->tls_write);
    p = k2c_str(p, " orig=");
    p = k2c_dec(p, (long)c->orig_calls);
    *p = 0;
    n = (unsigned)(p - out);
    return (n + 1u <= cap) ? n : 0;
}

unsigned hook2_summary_field(char* out, unsigned cap, const Hook2Counters* c)
{
    char*    p;
    unsigned n;

    if (out == NULL || cap < 64u || c == NULL) return 0;
    p = k2c_str(out, "hook2 calls=");
    p = k2c_dec(p, (long)c->calls);
    p = k2c_str(p, " marker-hit=");
    p = k2c_dec(p, (long)c->marker_hit);
    p = k2c_str(p, " tls-write=");
    p = k2c_dec(p, (long)c->tls_write);
    p = k2c_str(p, " orig=");
    p = k2c_dec(p, (long)c->orig_calls);
    *p = 0;
    n = (unsigned)(p - out);
    return (n + 1u <= cap) ? n : 0;
}

int hook2_prologue_insn_len(const uint8_t* p)
{

    uint8_t modrm, sib;
    if (p == NULL) return 0;
    if (p[0] != 0x48u || p[1] != 0x89u) return 0;
    modrm = p[2];
    if (((modrm >> 6) & 3u) != 1u) return 0;   /* mod = 01 ⇒ disp8，长度确定 */
    if (((modrm >> 3) & 7u) != 3u) return 0;   /* reg = rbx                   */
    if ((modrm & 7u) != 4u) return 0;          /* rm  = SIB                   */
    sib = p[3];
    if ((sib & 7u) != 4u) return 0;            /* SIB base = rsp              */
    if (((sib >> 3) & 7u) != 4u) return 0;     /* SIB index = none            */
    return (int)HOOK2_PROLOGUE_LEN;
}

static uint64_t hook2_make_e9(uint8_t dst[HOOK2_PROLOGUE_LEN],
                              uint64_t from_va, uint64_t to_va)
{
    int32_t rel = (int32_t)((int64_t)to_va - (int64_t)(from_va + HOOK2_PROLOGUE_LEN));
    dst[0] = 0xE9u;
    memcpy(dst + 1, &rel, 4);
    return (uint64_t)(from_va + HOOK2_PROLOGUE_LEN + (int64_t)rel);
}

uint64_t hook2_decode_e9_target(const uint8_t* patch, uint64_t patch_va)
{
    int32_t rel;
    if (patch == NULL || patch[0] != 0xE9u) return 0;
    memcpy(&rel, patch + 1, 4);
    return (uint64_t)((int64_t)patch_va + (int64_t)HOOK2_PROLOGUE_LEN + (int64_t)rel);
}

int hook2_plan_prologue(uint64_t site_va, const uint8_t* live,
                        void (*detour)(void), Hook2PatchPlan* out)
{
    uint64_t tgt;

    if (live == NULL || out == NULL || detour == NULL) return 0;

    if (live[0] == 0xE9u) return 0;

    /* 形状必须是“一条 5 B 指令”，且字节等于站点表 #0 签名 */
    if (hook2_prologue_insn_len(live) != (int)HOOK2_PROLOGUE_LEN) return 0;
    if (memcmp(live, hook2_prologue_expect, HOOK2_PROLOGUE_LEN) != 0) return 0;

    memset(out, 0, sizeof(*out));
    memcpy(out->expect, hook2_prologue_expect, HOOK2_PROLOGUE_LEN);
    out->site_va   = site_va;
    out->resume_va = site_va + HOOK2_PROLOGUE_LEN;   /* 0x87BE75：指令边界 */
    out->patch_len = HOOK2_PROLOGUE_LEN;
    tgt = hook2_make_e9(out->patch, site_va, (uint64_t)(uintptr_t)detour);
    return (tgt == (uint64_t)(uintptr_t)detour) ? 1 : 0;
}

int hook2_prologue_matches(const uint8_t* live)
{
    return (live != NULL) &&
           (memcmp(live, hook2_prologue_expect, HOOK2_PROLOGUE_LEN) == 0);
}

int hook2_gate_prologue(Hook2GateReadFn read, Hook2GateSleepFn sleeper, void* ctx,
                        uint32_t timeout_ms, Hook2PrologueGate* out)
{
    if (read == NULL || sleeper == NULL || out == NULL) return 0;

    memset(out, 0, sizeof(*out));

    /* 第 1 次读：既是 E9 判据的取样，也是“本来就好”的快路径 */
    read(ctx, out->live);
    out->polls = 1;
    if (out->live[0] == 0xE9u) {
        out->occupied_e9 = 1;
        return 0;
    }
    if (hook2_prologue_matches(out->live)) {
        out->matched = 1;
        return 1;
    }

    while (out->waited_ms < timeout_ms) {
        sleeper(ctx, HOOK2_GATE_POLL_MS);
        out->waited_ms += HOOK2_GATE_POLL_MS;
        read(ctx, out->live);
        out->polls++;
        /* 等待期间别人抢先占了位：立刻走，不硬耗到超时 */
        if (out->live[0] == 0xE9u) {
            out->occupied_e9 = 1;
            return 0;
        }
        if (hook2_prologue_matches(out->live)) {
            out->matched = 1;
            return 1;
        }
    }

    out->timed_out = 1;                   /* 现场保持 out->live，供日志复述 */
    return 0;
}

#define SELF_I64(self, off)   (*(const int64_t*)((const uint8_t*)(self) + (off)))
#define PTR_ADD(base, off)    ((int64_t)((uintptr_t)(base) + (uintptr_t)(off)))
#define PTR_I64(p)            (*(const int64_t*)(uintptr_t)(p))

static uint32_t slot_cell(const Hook2Env* env, void* self, uint32_t col)
{
    uint32_t w, s;
    int64_t  mod, owner, holder, t_b;
    const uint16_t* tbl;
    size_t   idx;
    uint16_t v;

    w = env->fn_798930(env->vt_1d0(self));
    if (w >= SLOT_GEOM_W_MAX) return 0;

    s = *(const uint32_t*)((const uint8_t*)self + SELF_OFF_STANCE);
    if (s >= SLOT_GEOM_S_MAX) return 0;                 /* 段位闸（D5）     */

    mod = SELF_I64(self, SELF_OFF_MODULE);              /* self+0x50        */
    if (mod == 0) return 0;                             /* D6 第 1 层       */
    owner = PTR_I64(PTR_ADD(mod, MODULE_OFF_OWNER));    /* +0x270           */
    if (owner == 0) return 0;                           /* D6 第 2 层       */

    holder = PTR_ADD(owner, OWNER_OFF_T_A);             /* T_A：+0x9B0      */
    t_b = PTR_I64(PTR_ADD(owner, OWNER_OFF_T_B));       /* T_B：+0xBE8      */
    if (t_b != 0) holder = t_b;                         /* cmove：T_B 优先  */

    tbl = *(const uint16_t* const*)PTR_ADD(holder, OWNER_OFF_TBL);    /* +0x218 */
    if (tbl == NULL) return 0;                          /* D6 第 3 层       */

    /* 行 = (w*3 + s)，一行 0x3E B = 31 列；列基址 0x458 */
    idx = ((size_t)w * 3u + (size_t)s) * (SLOT_ROW_STRIDE / 2)
        + (SLOT_COL_BASE / 2) + (size_t)col;
    v = tbl[idx];
    if (v == 0 || v == 0xFFFFu) return 0;               /* D7 槽值有效性    */
    return (uint32_t)v;
}

uint32_t hook2_slot_candidate(const Hook2Env* env, void* self, uint32_t col)
{
    uint32_t v, bits;
    v = slot_cell(env, self, col);
    if (v == 0) return 0;
    bits = env->wl_bits((uint16_t)v);
    if (((bits >> ((col - SLOT_COL10) & 0x1Fu)) & 1u) == 0) return 0;
    return v;
}

uint32_t hook2_slot_candidate_col10(const Hook2Env* env, void* self)
{
    uint32_t v;
    v = slot_cell(env, self, SLOT_COL10);                /* 常量 0x46C = 0x458+10*2 */
    if (v == 0) return 0;
    if ((env->wl_bits((uint16_t)v) & WL_BIT_COL10) == 0) return 0;
    return v;
}

uint16_t hook2_h4700_impl(const Hook2Env* env, void* self, uint32_t col)
{
    uint32_t v;
    if (self == NULL) return 0;
    if (PTR_I64(self) != (int64_t)env->actor_vtbl) return 0;          /* 类型闸 */
    if ((col & 0xFFFFFFFEu) != SLOT_COL10) return 0;
    v = slot_cell(env, self, col);
    if (v == 0) return 0;
    if (((env->wl_bits((uint16_t)v) >> ((col - SLOT_COL10) & 0x1Fu)) & 1u) == 0) return 0;
    return (uint16_t)v;
}

#define H2_INC(p) InterlockedIncrement((volatile LONG*)(p))

static void* env_skill_mgr(const Hook2Env* env)
{
    /* skillMgr 是进程级单例，进存档后才被赋值 ⇒ 每次调用现读 */
    if (env->skill_mgr_slot != NULL) return *env->skill_mgr_slot;
    return env->skill_mgr;
}

static int64_t self_action_node(void* self)
{
    int64_t act = SELF_I64(self, SELF_OFF_ACTION);       /* self+0x58 */
    if (act == 0) return 0;
    return PTR_I64(PTR_ADD(act, ACT_OFF_NODE));          /* +0x20     */
}

uint64_t hook2_core(const Hook2Env* env, void* self, void* rec_, Hook2Counters* cnt)
{
    void*          rec_arg = rec_;                 /* 原函数按 void* 收记录，不加 const（C4090）*/
    const uint16_t* rec = (const uint16_t*)rec_;
    uint32_t marker, sid, u1, col, cand, raw_ok;
    int      accept_route, rbx_bad;
    void*    old;
    void*    mgr;
    uint64_t raw, rbx_before;
    Hook2TlsD008 payload;

    rbx_before = 0;
    rbx_bad    = 0;

    H2_INC(&cnt->calls);

    k23_diag_h2_call();
    k23_diag_tick();

    /* 里程碑：calls 首次到达 1000 时写一次快照（只一次；热路径只多一次比较）*/
    if (cnt->calls == HOOK2_MILESTONE_CALLS && env->on_milestone != NULL)
        env->on_milestone(cnt);

    /* ---- 第 1 步：5×u16 里找 marker（:28-33）短路 ⇒ 停在第一个命中值 ---- */
    marker = 0;
    for (int i = 0; i < 5; i++) {
        uint16_t v = rec[i];
        if (hook2_in_private_marker(v)) { marker = (uint32_t)v; break; }
    }
    if (marker != 0) H2_INC(&cnt->marker_hit);

    k23_diag_h2_seen(marker, (const uint8_t*)rec);

    sid = *(const uint32_t*)((const uint8_t*)rec + REC_OFF_SKILL_ID);

    k23_diag_h2_rec(marker, sid, (const uint8_t*)rec);

    /* ---- 第 3 步：三条前置路由（:35-56）---- */
    if (marker == HOOK2_MARKER_LB_B || marker == HOOK2_MARKER_DODGE_HOLD ||
        marker == HOOK2_MARKER_RELEASE) {
        accept_route = 1;
    } else if (marker == HOOK2_MARKER_HOLD) {

        if (self != NULL &&
            PTR_I64(self) == (int64_t)env->actor_vtbl &&
            (*(const uint8_t*)((const uint8_t*)self + SELF_OFF_FLAGS_F0) &
             SELF_FLAGS_F0_FORBID) == 0) {
            H2_INC(&cnt->reject_301);
            k23_diag_h2_reject(K23_WHY_W2_301);
            return 0;
        }
        accept_route = 0;
    } else {

        accept_route = 0;
    }

    if (!accept_route) {

        if (sid > 0xFFFFu || env->wl_bits((uint16_t)sid) == 0) {
            H2_INC(&cnt->reject_whitelist);
            k23_diag_h2_reject(K23_WHY_W2_WL);
            H2_INC(&cnt->orig_calls);
            return hook2_ret_from_raw(env->call_orig(self, rec_arg));
        }
    }

    if (self == NULL || PTR_I64(self) != (int64_t)env->actor_vtbl) {
        H2_INC(&cnt->reject_type);
        k23_diag_h2_reject(K23_WHY_W2_TYPE);
        k23_diag_h2_step(K23_ST_TYPE_REJECT, (const uint8_t*)rec, sid,
                         SLOT_COL_NONE, 0xFFFFFFFFu);
        H2_INC(&cnt->orig_calls);
        return hook2_ret_from_raw(env->call_orig(self, rec_arg));
    }
    k23_diag_h2_step(K23_ST_TYPE_OK, (const uint8_t*)rec, sid,
                     SLOT_COL_NONE, 0xFFFFFFFFu);

    /* ---- 第 4/5 步：私有路径（:58-87）/ 普通路径（:88-126）---- */
    col = SLOT_COL_NONE;
    u1  = marker - HOOK2_MARKER_LO;

    if (u1 < 4u && u1 != 2u) {                             /* {0x2FD,0x2FE,0x300} */
        col = (marker == HOOK2_MARKER_LB_B) ? SLOT_COL10 : SLOT_COL11;
        cand = hook2_slot_candidate(env, self, col);
        k23_diag_h2_private(cand, sid);
        if (cand != sid) {
            H2_INC(&cnt->reject_private);
            k23_diag_h2_reject(K23_WHY_W2_COL);
            k23_diag_h2_step(K23_ST_COL_REJECT, (const uint8_t*)rec, sid,
                             col, cand);
            return 0;                                       /* 硬 false，不调原函数 */
        }
        mgr = env_skill_mgr(env);
        if (mgr == NULL) {
            H2_INC(&cnt->reject_private);
            k23_diag_h2_reject(K23_WHY_W2_MGR);
            k23_diag_h2_step(K23_ST_MGR_REJECT, (const uint8_t*)rec, sid,
                             col, cand);
            return 0;
        }

        if (env->fn_a24660(mgr, (uint16_t)sid) == 0) {
            H2_INC(&cnt->reject_private);
            k23_diag_h2_reject(K23_WHY_W2_LEARN);
            k23_diag_h2_step(K23_ST_LEARN_REJECT, (const uint8_t*)rec, sid,
                             col, cand);
            return 0;
        }
        H2_INC(&cnt->pass_private);
        k23_diag_h2_step(K23_ST_PASS_PRIV, (const uint8_t*)rec, sid,
                         col, cand);
    }
    else if (sid < 0x10000u) {
        uint32_t cur = 0;
        int64_t  node = self_action_node(self);
        if (node != 0) cur = *(const uint32_t*)((const uint8_t*)(uintptr_t)node + NODE_OFF_ACT_ID);
        if (cur == sid) {
            if (hook2_slot_candidate_col10(env, self) == sid) {
                col = SLOT_COL10;
            } else if (env->fn_h4700(env, self, SLOT_COL11) == (uint16_t)sid) {
                col = SLOT_COL11;
            }
            /* 否则 col 保持 0xFFFFFFFF ⇒ 第三钩天然不匹配（放行通用扫描）*/
        }
    }

    old = env->tls_get(HOOK2_TLS_D008);
    payload.col = col;                                      /* +0x00 */
    payload.sid = sid;
    H2_INC(&cnt->tls_write);                                /* 写 d008 的计数（与第三钩读同一块）*/
    __try {
        env->tls_set(HOOK2_TLS_D008, &payload);
        k23_diag_h2_tls(marker, sid, col);
        k23_diag_h2_step(K23_ST_TLS, (const uint8_t*)rec, sid, col,
                         0xFFFFFFFFu);

        if (env->rbx_assert_enabled && env->read_rbx != NULL) rbx_before = env->read_rbx();

        H2_INC(&cnt->orig_calls);
        raw = env->call_orig(self, rec_arg);

        if (env->rbx_assert_enabled && env->read_rbx != NULL) {
            if (env->read_rbx() != rbx_before) {
                rbx_bad = 1;
                H2_INC(&cnt->rbx_mismatch);
                if (env->log_once != NULL)
                    env->log_once("K2: RBX SNAPSHOT MISMATCH across orig -> treating as REJECT");
            }
        }
    } __finally {
        env->tls_set(HOOK2_TLS_D008, old);
    }

    raw_ok = (uint32_t)hook2_ok_from_raw(raw);              /* 只看低 8 位 */
    if (rbx_bad) raw_ok = 0;                                /* 断言报警 ⇒ 按拒绝处理 */

    /* ---- 第 7 步：三个门的布防/撤防（:132-167）---- */
    if (raw_ok == 0 || marker != HOOK2_MARKER_LB_B) {
        if (raw_ok != 0) {
            if (marker != HOOK2_MARKER_RELEASE && marker != HOOK2_MARKER_DODGE_HOLD)
                goto tail;
            if (env->g_release_gate != NULL) {
                *env->g_release_gate = 0;
                H2_INC(&cnt->clear_release);
            }
        }
        if (marker == HOOK2_MARKER_RELEASE) {
            void* p = env->tls_get(HOOK2_TLS_D010);
            if (p != NULL) *(uint32_t*)((uint8_t*)p + D010_OFF_VALID) = 0;
            if (env->g_follow_gate != NULL) {
                *env->g_follow_gate = 0;
                H2_INC(&cnt->clear_follow);
            }
            return hook2_ret_from_raw(raw);
        }
    } else {

        uint8_t* p = (uint8_t*)env->tls_get(HOOK2_TLS_D018);
        if (p == NULL) {
            p = (uint8_t*)env->alloc(D018_SIZE);
            if (p == NULL) goto tail;                                   /* D10 失败即保守出口 */
            env->tls_set(HOOK2_TLS_D018, p);
        }
        *(void**)p = self;
        *(void**)(p + D018_OFF_NODE) =
            (void*)(uintptr_t)self_action_node(self);
        *(uint32_t*)(p + D018_OFF_ANIM_ID) =
            (uint32_t)rec[REC_OFF_ANIM_ID / 2];
        *(uint32_t*)(p + D018_OFF_OLD_TARGET) = 0;
        *(uint32_t*)(p + D018_OFF_TIME) =
            (uint32_t)SELF_I64(self, SELF_OFF_TIME);
        *(uint32_t*)(p + D018_OFF_CHANGED) = 0;
        if (env->g_release_gate != NULL) {
            *env->g_release_gate = 1;
            H2_INC(&cnt->arm_release);
        }
    }

tail:
    /* ---- 第 8 步：一次性证据日志（:169-183，每个 marker 一辈子一次）---- */
    if (raw_ok != 0 && u1 < 2u && env->g_seen != NULL && env->log_once != NULL) {
        volatile LONG* slot = (volatile LONG*)&env->g_seen[u1];
        if (*slot == 0 && InterlockedExchange(slot, 1) == 0) {
            H2_INC((u1 == 0u) ? &cnt->seen_2fd : &cnt->seen_2fe);
            env->log_once((u1 == 0u)
                ? "K2: OBSERVED LB+B conditions accepted (not proof of animation execution)"
                : "K2: OBSERVED dodge-hold conditions accepted (not proof of animation execution)");
        }
    }

    return hook2_ret_from_raw(raw);
}

#ifdef HOOK2_WITH_MINHOOK

#include "MinHook.h"
#include "k23_relay.h"          /* 近距中继：站点 E9 -> cave 的 FF 25 -> detour */

typedef uint64_t (__fastcall *Hook2OrigFn)(void* self, void* rec);
typedef uint32_t (__fastcall *Fn_895080)(void* self);
typedef uint32_t (__fastcall *Fn_798930)(uint32_t weapon_obj_id);
typedef uint8_t  (__fastcall *Fn_A24660)(void* skill_mgr, uint16_t sid);

/* hook2_read_rbx 声明在 hook2.h；实现见 hook2_stub.asm */

static HMODULE           g_mod         = NULL;
static uintptr_t         g_base        = 0;
static Hook2OrigFn       g_orig        = NULL;
static int               g_installed   = 0;
static Hook2PatchPlan    g_plan;

static void*             g_relay2      = NULL;
static K23RelayPlan      g_plan2;

static volatile int32_t  g_release_gate;
static volatile int32_t  g_follow_gate;
static volatile int32_t  g_seen[2];
static Hook2Counters     g_cnt;
static Hook2Env          g_env;

static void hook2_log(const char* msg)
{
    k23_log(msg);
}

/* ---- 日志（只写自身目录下的文本，不碰游戏内存）----
 * 故意不用 wsprintfA（会额外拉 user32.lib）：这里用手写的小拼接，
 * DLL 只依赖 kernel32 + msvcrt（/MT 静态化），把依赖面压到最小。 */
static char* k2_str(char* p, const char* s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char* k2_hex(char* p, uint64_t v, int digits)
{
    static const char H[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; i--) p[i] = H[(v >> (4 * (digits - 1 - i))) & 0xFu];
    return p + digits;
}

static char* k2_dec(char* p, int64_t v)
{
    char tmp[24];
    int  n = 0;
    uint64_t u;
    if (v < 0) { *p++ = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else u = (uint64_t)v;
    do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u != 0);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

static void hook2_log_hex(const char* prefix, uint64_t value, int digits)
{
    char buf[200];
    char* p = k2_str(buf, prefix);
    p = k2_hex(p, value, digits);
    *p = 0;
    hook2_log(buf);
}

/* 里程碑回调：calls 首次到 1000 时由 hook2_core 调一次（行文由纯函数生成，
 * 自检直接比字符串 ⇒ 日志措辞也是被压过的东西，不是"随手写的一句"）*/
static void hook2_milestone(const Hook2Counters* c)
{
    char line[220];
    if (hook2_snapshot_line(line, (unsigned)sizeof(line), c) != 0)
        hook2_log(line);
}

static void hook2_log_dec(const char* prefix, int32_t value)
{
    char buf[200];
    char* p = k2_str(buf, prefix);
    p = k2_dec(p, value);
    *p = 0;
    hook2_log(buf);
}

/* ---- 真实回调 ---- */
static uint32_t real_wl_bits(uint16_t sid) { return hook2_wl_bits(sid); }

static uint32_t real_vt_1d0(void* self)
{
    /* A1：0x895080 = mov eax,[rcx+0x498];ret ⇒ 必须把 self 放 rcx */
    void** vt = *(void***)self;
    return ((Fn_895080)vt[0x1D0 / 8])(self);
}

static uint32_t real_798930(uint32_t weapon_obj_id)
{
    return ((Fn_798930)(g_base + HOOK2_FN_798930_RVA))(weapon_obj_id);
}

static uint8_t real_a24660(void* skill_mgr, uint16_t sid)
{
    /* A6：第二参数就是哈希查找键（0xA1DCA0 的 movzx r9d,dx），必须传 */
    return ((Fn_A24660)(g_base + HOOK2_FN_A24660_RVA))(skill_mgr, sid);
}

static uint16_t real_h4700(const Hook2Env* env, void* self, uint32_t col)
{
    return hook2_h4700_impl(env, self, col);
}

static void* real_tls_get(uint32_t block)
{

    return k23_tls_get(block);
}

static void real_tls_set(uint32_t block, void* value)
{
    k23_tls_set(block, value);
}

static void* real_alloc(size_t size)
{
    return HeapAlloc(GetProcessHeap(), 8, size);
}

static uint64_t real_call_orig(void* self, void* rec)
{
    extern uint64_t ni_k2_orig(void*,void*,Hook2OrigFn); return ni_k2_orig(self, rec, g_orig);
}

static uint64_t real_read_rbx(void)
{
    return hook2_read_rbx();
}

static uint64_t __fastcall Hook2Detour(void* self, void* rec)
{
    return hook2_core(&g_env, self, rec, &g_cnt);
}

/* ---- 安装 ---- */
#define K2_ERR_MINHOOK_INIT   10
#define K2_ERR_SITE_PATCHED   11
#define K2_ERR_PROLOGUE       12
#define K2_ERR_CREATE_HOOK    13
#define K2_ERR_ENABLE_HOOK    14
#define K2_ERR_NO_BASE        15
#define K2_ERR_TLS            16
#define K2_ERR_RELAY          17   /* 站点够不着 detour，且 ±2 GB 内拿不到可执行 cave */

static void k2_read_site(void* ctx, uint8_t dst[HOOK2_PROLOGUE_LEN])
{
    uintptr_t va = *(const uintptr_t*)ctx;
    if (!k23_readable((const void*)va, HOOK2_PROLOGUE_LEN)) {
        memset(dst, 0, HOOK2_PROLOGUE_LEN);
        return;
    }
    memcpy(dst, (const void*)va, HOOK2_PROLOGUE_LEN);
}

static void k2_gate_sleep(void* ctx, uint32_t ms)
{
    (void)ctx;
    Sleep((DWORD)ms);
}

int Hook2Install(void)
{
    MH_STATUS st;
    uint64_t site_va;
    uintptr_t site_arg;
    Hook2PrologueGate gate;
    void* hook_target = NULL;      /* MH_CreateHook 的 2 参：detour 或中继 cave */

    if (g_installed) return 0;

    g_mod = GetModuleHandleW(NULL);
    if (g_mod == NULL) return K2_ERR_NO_BASE;
    g_base  = (uintptr_t)g_mod;
    site_va = (uint64_t)(g_base + HOOK2_SITE_RVA);

    site_arg = (uintptr_t)site_va;
    if (!hook2_gate_prologue(k2_read_site, k2_gate_sleep, &site_arg,
                             HOOK2_GATE_TIMEOUT_MS, &gate)) {
        char buf[200];
        char* p;
        if (gate.occupied_e9) {
            /* 首字节 E9 = 别的钩已占位（帧 1 判的，没进轮询）*/
            hook2_log("K2: site 0x87BE70 already holds a 5-byte E9 "
                      "(Nioh2Key10.asi?) -> refusing to double-hook");
            if (gate.polls > 1u) {
                p = k2_str(buf, "K2: occupied-E9 first seen on poll ");
                p = k2_dec(p, (int64_t)gate.polls);
                p = k2_str(p, " after ");
                p = k2_dec(p, (int64_t)gate.waited_ms);
                p = k2_str(p, " ms");
                *p = 0;
                hook2_log(buf);
            }
            return K2_ERR_SITE_PATCHED;
        }
        p = k2_str(buf, "K2: prologue gate timeout: waited ");
        p = k2_dec(p, (int64_t)gate.waited_ms);
        p = k2_str(p, " ms / ");
        p = k2_dec(p, (int64_t)gate.polls);
        p = k2_str(p, " polls, still ");
        for (int i = 0; i < (int)HOOK2_PROLOGUE_LEN; i++) {
            p = k2_hex(p, gate.live[i], 2);
            *p++ = ' ';
        }
        p = k2_str(p, "(expect 48 89 5C 24 08) -> refusing, 0 bytes written");
        *p = 0;
        hook2_log(buf);
        return K2_ERR_PROLOGUE;
    }

    {
        int bytes_ok = (gate.live[0] != 0xE9u) &&
                       (hook2_prologue_insn_len(gate.live) == (int)HOOK2_PROLOGUE_LEN) &&
                       (hook2_prologue_matches(gate.live) != 0);

        if (!bytes_ok) {
            char buf[200];
            char* p = k2_str(buf, "K2: prologue mismatch at 0x87BE70: ");
            for (int i = 0; i < (int)HOOK2_PROLOGUE_LEN; i++) {
                p = k2_hex(p, gate.live[i], 2);
                *p++ = ' ';
            }
            p = k2_str(p, "(expect 48 89 5C 24 08) -> refusing");
            *p = 0;
            hook2_log(buf);
            return K2_ERR_PROLOGUE;
        }
    }

    {
        char buf[200];
        char* p = k2_str(buf, "K2: prologue gate ready: waited ");
        p = k2_dec(p, (int64_t)gate.waited_ms);
        p = k2_str(p, " ms / ");
        p = k2_dec(p, (int64_t)gate.polls);
        p = k2_str(p, " polls (48 89 5C 24 08)");
        *p = 0;
        hook2_log(buf);
    }

    {
        if (hook2_plan_prologue(site_va, gate.live, (void (*)(void))&Hook2Detour, &g_plan)) {
            hook_target = (void*)&Hook2Detour;
            hook2_log("K2: direct E9 in range (no relay cave needed)");
        } else {
            K23RelayAllocator near_alloc = k23_relay_sys_allocator;
            char why[160];
            char buf[320];
            char* p;

            /* 字节对、只是跳不到 —— 这一行是新措辞，**不许**再叫 mismatch */
            p = k2_str(buf, "K2: prologue OK but direct E9 out of range (dist=0x");
            p = k2_hex(p, (uint64_t)k23_rel32_dist(site_va, (uint64_t)(uintptr_t)&Hook2Detour), 16);
            p = k2_str(p, ", limit=0x7FFF0000) -> will use relay cave");
            *p = 0;
            hook2_log(buf);

            near_alloc.ctx = (void*)g_base;      /* cave 必须落在宿主模块附近 */
            if (!k23_relay_plan(site_va, (uint64_t)(uintptr_t)&Hook2Detour,
                                HOOK2_PROLOGUE_LEN, &near_alloc, &g_plan2,
                                why, (unsigned)sizeof(why))) {
                p = k2_str(buf, "K2: relay unavailable (");
                p = k2_str(p, why);
                p = k2_str(p, ") -> refusing, 0 bytes written");
                *p = 0;
                hook2_log(buf);
                return K2_ERR_RELAY;              /* MH 一次都没被调用 ⇒ 站点 0 字节改动 */
            }

            hook_target = (void*)(uintptr_t)g_plan2.relay_va;
            g_relay2    = hook_target;

            p = k2_str(buf, "K2: relay cave=0x");
            p = k2_hex(p, g_plan2.relay_va, 16);
            p = k2_str(p, " (FF 25 00 00 00 00 + imm64 detour=0x");
            p = k2_hex(p, (uint64_t)(uintptr_t)&Hook2Detour, 16);
            p = k2_str(p, ", site dist=0x");
            p = k2_hex(p, (uint64_t)g_plan2.site_dist, 16);
            p = k2_str(p, ")");
            *p = 0;
            hook2_log(buf);
        }
    }

    st = MH_Initialize();
    if (st != MH_OK) return K2_ERR_MINHOOK_INIT;

    st = MH_CreateHook((LPVOID)(uintptr_t)site_va, (LPVOID)hook_target,
                       (LPVOID*)&g_orig);
    if (st != MH_OK) {
        hook2_log_dec("K2: MH_CreateHook failed, status=", (int32_t)st);
        if (g_relay2 != NULL) { VirtualFree(g_relay2, 0, MEM_RELEASE); g_relay2 = NULL; }
        MH_Uninitialize();
        return K2_ERR_CREATE_HOOK;
    }
    if (g_orig == NULL) {          /* 第 3 参必须非 NULL：trampoline 是唯一出口 */
        hook2_log("K2: MH_CreateHook gave NULL trampoline -> abort");
        if (g_relay2 != NULL) { VirtualFree(g_relay2, 0, MEM_RELEASE); g_relay2 = NULL; }
        return K2_ERR_CREATE_HOOK;
    }

    if (!dsh_tls_init()) {
        hook2_log("K2: dsh_tls_init() failed -> abort (shared TLS indices unavailable)");
        MH_RemoveHook((LPVOID)(uintptr_t)site_va);
        MH_Uninitialize();
        return K2_ERR_TLS;
    }
    hook2_log("K2: shared TLS ready (d008 index = the one K3 reads; no per-hook TlsAlloc)");

    memset(&g_env, 0, sizeof(g_env));
    g_env.actor_vtbl        = g_base + HOOK2_ACTOR_VTBL_RVA;
    g_env.skill_mgr_slot    = (void**)(g_base + HOOK2_SKILLMGR_RVA);
    g_env.wl_bits           = real_wl_bits;
    g_env.vt_1d0            = real_vt_1d0;
    g_env.fn_798930         = real_798930;
    g_env.fn_a24660         = real_a24660;
    g_env.fn_h4700          = real_h4700;
    g_env.tls_get           = real_tls_get;
    g_env.tls_set           = real_tls_set;
    g_env.alloc             = real_alloc;
    g_env.call_orig         = real_call_orig;
    g_env.read_rbx          = real_read_rbx;
    g_env.g_release_gate    = &g_release_gate;
    g_env.g_follow_gate     = &g_follow_gate;
    g_env.g_seen            = g_seen;
    g_env.log_once          = hook2_log;
    g_env.on_milestone      = hook2_milestone;

    g_env.rbx_assert_enabled = 0;

    st = MH_EnableHook(MH_ALL_HOOKS);
    if (st != MH_OK) {
        hook2_log_dec("K2: MH_EnableHook failed, status=", (int32_t)st);
        MH_DisableHook(MH_ALL_HOOKS);
        MH_RemoveHook((LPVOID)(uintptr_t)site_va);
        MH_Uninitialize();
        return K2_ERR_ENABLE_HOOK;
    }

    g_installed = 1;
    {
        char buf[260];
        char* p = k2_str(buf, "K2: hook 0x87BE70 installed (prologue 5B, resume=0x");
        p = k2_hex(p, site_va + (uint64_t)HOOK2_PROLOGUE_LEN, 16);
        p = k2_str(p, ", relay=0x");
        p = k2_hex(p, (uint64_t)(uintptr_t)g_relay2, 16);   /* DIRECT 路径恒为 0 */
        p = k2_str(p, ", whitelist entries=");
        p = k2_dec(p, hook2_wl_count());
        p = k2_str(p, ")");
        *p = 0;
        hook2_log(buf);
    }
    return 0;
}

void Hook2Uninstall(void)
{
    if (!g_installed) return;
    MH_DisableHook(MH_ALL_HOOKS);
    MH_RemoveHook((LPVOID)(g_base + HOOK2_SITE_RVA));   /* 这一步把站点还原成原 5 B */
    MH_Uninitialize();
    /* 中继页：站点已还原，cave 不再被任何 E9 指着 ⇒ 整页释放。
     * 顺序不能反（先释 cave 再还原站点，会有"E9 指向已释放页"的窗口）。 */
    if (g_relay2 != NULL) {
        VirtualFree(g_relay2, 0, MEM_RELEASE);
        g_relay2 = NULL;
    }
    memset(&g_plan2, 0, sizeof(g_plan2));

    g_installed = 0;
    hook2_log("K2: hook 0x87BE70 removed (shared TLS indices kept for hook3, relay cave freed)");
}

int Hook2IsInstalled(void) { return g_installed; }

const Hook2Counters* Hook2GetCounters(void) { return &g_cnt; }

#endif /* HOOK2_WITH_MINHOOK */
