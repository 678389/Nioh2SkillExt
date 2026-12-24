/* 在同一进程中检查 K2、K3 和真实 TLS 接口的配合。 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "hook2.h"
#include "hook3.h"
#include "k23_glue.h"

static int j_pass  = 0;
static int j_fail  = 0;
static int j_total = 0;

#define JC(cond, ...)                                                          \
    do {                                                                       \
        ++j_total;                                                             \
        if (cond) { ++j_pass; printf("  PASS  "); }                             \
        else      { ++j_fail; printf("  FAIL  "); }                             \
        printf(__VA_ARGS__);                                                   \
        printf("\n");                                                          \
    } while (0)

static void jsection(const char* name)
{
    printf("\n---------------- J: %s ----------------\n", name);
}

#define J_FAKE_VTBL        ((uintptr_t)0x140155FC50ull)
#define J_ROW_CELLS        (SLOT_ROW_STRIDE / 2)        /* 31            */
#define J_COL0_IDX         (SLOT_COL_BASE / 2)          /* 556 = 0x458/2 */

static __declspec(align(16)) uint8_t  j_actor[0x400];
static __declspec(align(16)) uint8_t  j_module[0x300];
static __declspec(align(16)) uint8_t  j_owner[0xC00];
static __declspec(align(16)) uint8_t  j_action[0x40];
static __declspec(align(16)) uint8_t  j_node[0x100];
static __declspec(align(16)) uint16_t j_tbl[2400];
static __declspec(align(16)) uint8_t  j_rec[0x40];
static __declspec(align(16)) uint8_t  j_t2[0x220];       /* 第三钩视角：+0x218 = tbl */
static __declspec(align(16)) uint8_t  j_agg_store[0x70]; /* 聚合块的替身分配器 */

static volatile int32_t j_release_gate;
static volatile int32_t j_follow_gate;
static volatile int32_t j_seen[2];

static int      j_log_count;
static int      j_orig_calls;
static int      j_a24660_calls;
static uint64_t j_orig_ret = 1;

static int      j_pair_valid;
static uint32_t j_pair_col;
static uint32_t j_pair_id;
static int      j_probe_enable;
static bool     j_probe_ret;
static uint32_t j_probe_w = 3, j_probe_s = 1, j_probe_skill;

static DshTlsPair j_outer;          /* "外层"调用者已经放在 d008 里的值 */

/* ---- 环境回调 ---- */
static uint32_t j_vt_1d0(void* self) { (void)self; return 0x498u; }
static uint32_t j_798930(uint32_t id) { (void)id; return 3u; }
static uint8_t  j_a24660(void* mgr, uint16_t sid) { (void)mgr; (void)sid; ++j_a24660_calls; return 1u; }
static uint16_t j_h4700(const Hook2Env* env, void* self, uint32_t col)
{
    return hook2_h4700_impl(env, self, col);
}
static void* j_alloc(size_t n)
{
    if (n > sizeof j_agg_store) return NULL;
    memset(j_agg_store, 0, n);
    return j_agg_store;
}
static void j_log_once(const char* msg) { (void)msg; ++j_log_count; }

static uint64_t j_call_orig(void* self, void* rec)
{
    const DshTlsPair* p;

    (void)self;
    (void)rec;
    ++j_orig_calls;

    /* ① 第三钩读者看到的同一索引 */
    p = dsh_tls_get_pair();
    if (p != NULL) {
        j_pair_valid = 1;
        j_pair_col   = p->col;
        j_pair_id    = p->id;
    }

    /* ② 真的把第三钩 detour 跑一遍（同一个 TLS、同一张槽表） */
    if (j_probe_enable)
        j_probe_ret = DshDetour3(j_t2, j_probe_w, j_probe_s, j_probe_skill);

    return j_orig_ret;
}

static Hook2Env g_env;

static void joint_world_reset(void)
{
    memset(j_actor, 0, sizeof j_actor);
    memset(j_module, 0, sizeof j_module);
    memset(j_owner, 0, sizeof j_owner);
    memset(j_action, 0, sizeof j_action);
    memset(j_node, 0, sizeof j_node);
    memset(j_tbl, 0, sizeof j_tbl);
    memset(j_rec, 0, sizeof j_rec);
    memset(j_t2, 0, sizeof j_t2);
    memset(&j_outer, 0xFF, sizeof j_outer);   /* col=0xFFFFFFFF, id=0xFFFFFFFF */

    j_log_count = 0;
    j_orig_calls = 0;
    j_a24660_calls = 0;
    j_orig_ret = 1;
    j_pair_valid = 0;
    j_pair_col = j_pair_id = 0;
    j_probe_enable = 0;
    j_probe_ret = false;
    j_probe_skill = 0;
    j_release_gate = 0;
    j_follow_gate = 0;
    j_seen[0] = j_seen[1] = 0;

    *(void**)(j_actor + SELF_OFF_VTBL)   = (void*)J_FAKE_VTBL;
    *(void**)(j_actor + SELF_OFF_MODULE) = j_module;
    *(void**)(j_actor + SELF_OFF_ACTION) = j_action;
    *(void**)(j_action + ACT_OFF_NODE)   = j_node;
    *(float*)(j_actor + SELF_OFF_TIME)   = 7.5f;
    *(uint32_t*)(j_actor + SELF_OFF_STANCE) = 1;
    j_actor[SELF_OFF_FLAGS_F0] = 0;

    *(void**)(j_module + MODULE_OFF_OWNER) = j_owner;
    /* 唯一挂表方式：holder = +0xBE8 ?: +0x9B0，然后 +0x218 = tbl（链里没有 +0xBC8） */
    *(void**)(j_owner + OWNER_OFF_T_A + OWNER_OFF_TBL) = j_tbl;
    *(void**)(j_t2 + DSH_T2_TABLE_OFF) = j_tbl;   /* 第三钩看同一张表 */
}

static void j_set_cell(uint32_t w, uint32_t s, uint32_t col, uint16_t v)
{
    size_t row = (size_t)w * 3u + (size_t)s;
    j_tbl[row * J_ROW_CELLS + J_COL0_IDX + col] = v;
}

static void j_mk_rec(uint16_t marker, uint32_t sid, uint16_t anim_id)
{
    memset(j_rec, 0, sizeof j_rec);
    *(uint16_t*)(j_rec + 0)               = marker;
    *(uint32_t*)(j_rec + REC_OFF_SKILL_ID) = sid;
    *(uint16_t*)(j_rec + REC_OFF_ANIM_ID)  = anim_id;
}

static void joint_env_build(void)
{
    memset(&g_env, 0, sizeof g_env);
    g_env.actor_vtbl   = J_FAKE_VTBL;
    g_env.skill_mgr    = (void*)(uintptr_t)0x5A5A0000ull;
    g_env.wl_bits      = hook2_wl_bits;
    g_env.vt_1d0       = j_vt_1d0;
    g_env.fn_798930    = j_798930;
    g_env.fn_a24660    = j_a24660;
    g_env.fn_h4700     = j_h4700;

    g_env.tls_get      = k23_tls_get;
    g_env.tls_set      = k23_tls_set;
    g_env.alloc        = j_alloc;
    g_env.call_orig    = j_call_orig;
    g_env.read_rbx     = NULL;
    g_env.g_release_gate = &j_release_gate;
    g_env.g_follow_gate  = &j_follow_gate;
    g_env.g_seen         = j_seen;
    g_env.log_once       = j_log_once;
    g_env.rbx_assert_enabled = 0;
}

static bool RefShadowScanJoint(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    uint8_t* tbl = NULL;
    if (T2 == NULL) return false;
    memcpy(&tbl, (uint8_t*)T2 + DSH_T2_TABLE_OFF, sizeof tbl);
    if (tbl == NULL) return false;
    {
        uint8_t* row = tbl + ((uint64_t)w * 3u + s) * DSH_SLOT_ROW_STRIDE + DSH_SLOT_HEADER_OFF;
        const uint16_t q = (uint16_t)(skill & 0xFFFFu);
        for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) {
            if (i == 10u) continue;
            if (*(const uint16_t*)(row + (uint64_t)i * 2u) == q) return true;
        }
    }
    return false;
}

static void j1_shared_index(void)
{
    Hook2Counters cnt;
    long priv0 = g_dsh_private;

    jsection("J1 同一索引：K2 写 d008={10,0x40D6} -> K3 在 orig 窗口内读到同一对值");

    joint_world_reset();
    joint_env_build();
    j_set_cell(3, 1, 10, 0x40D6);
    j_set_cell(3, 1, 11, 0xDEAD);
    j_mk_rec(HOOK2_MARKER_LB_B, 0x40D6u, 0x0123u);

    dsh_tls_set_pair(&j_outer);                 /* 外层已有值（栈上） */
    JC(dsh_tls_get_pair() == &j_outer, "装料：d008 当前 = 外层指针（%p）", (void*)&j_outer);

    j_probe_enable = 1;                         /* 让 orig 窗口里跑第三钩 */
    j_probe_skill  = 0x40D6u;

    memset(&cnt, 0, sizeof cnt);
    (void)hook2_core(&g_env, j_actor, j_rec, &cnt);

    JC(cnt.pass_private == 1, "K2 走私有路径 1 次（实得 %ld）", (long)cnt.pass_private);
    JC(cnt.orig_calls == 1, "K2 调 orig 1 次（实得 %ld）", (long)cnt.orig_calls);
    JC(j_pair_valid == 1, "K3 在 orig 窗口内读到了 d008（不是 NULL）");
    JC(j_pair_col == 10u, "K3 读到 col = 10（实得 %u）", j_pair_col);
    JC(j_pair_id == 0x40D6u, "K3 读到 id = 0x40D6（实得 0x%X）", j_pair_id);
    JC(j_probe_ret == true, "K3 私有双闸命中后直接比第 10 格 -> true");
    JC(g_dsh_private == priv0 + 1, "K3 私有路径计数 +1（%ld -> %ld）", priv0, g_dsh_private);

    /* D018 也真的落在聚合块里（映射 d018 -> agg->release 的机械证据） */
    {
        DshTlsAgg* agg = dsh_tls_get_agg();
        JC(agg != NULL, "聚合块已建（dsh_tls_get_agg 非空）");
        if (agg != NULL) {
            JC(agg->release.actor == (void*)j_actor, "K2 的 d018.actor 落在 agg+0x00（实得 %p）",
               agg->release.actor);
            JC(j_release_gate == 1, "K2 布防了 release 门（g_release_gate = 1）");
        }
    }
}

static void j2_col11(void)
{
    Hook2Counters cnt;

    jsection("J2 列 11：K2 写 d008={11,0x40D6} -> K3 只比 row[11]");

    joint_world_reset();
    joint_env_build();
    j_set_cell(3, 1, 10, 0xDEAD);               /* 第 10 格故意不是它 */
    j_set_cell(3, 1, 11, 0x40D6);
    j_mk_rec(HOOK2_MARKER_RELEASE, 0x40D6u, 0x0456u);

    dsh_tls_set_pair(&j_outer);
    j_probe_enable = 1;
    j_probe_skill  = 0x40D6u;

    memset(&cnt, 0, sizeof cnt);
    (void)hook2_core(&g_env, j_actor, j_rec, &cnt);

    JC(cnt.pass_private == 1, "K2 走私有路径（0x300 -> 列 11）");
    JC(j_pair_col == 11u, "K3 读到 col = 11（实得 %u）", j_pair_col);
    JC(j_pair_id == 0x40D6u, "K3 读到 id = 0x40D6（实得 0x%X）", j_pair_id);
    JC(j_probe_ret == true, "row[10]=0xDEAD / row[11]=0x40D6 时仍 true ⇒ 读的是第 11 格");
}

static void j3_restore(void)
{
    Hook2Counters cnt;

    jsection("J3 外层还原：K2 退出后 d008 == 外层指针（不是 NULL、不是悬空栈地址）");

    joint_world_reset();
    joint_env_build();
    j_set_cell(3, 1, 10, 0x40D6);
    j_mk_rec(HOOK2_MARKER_LB_B, 0x40D6u, 0x0789u);

    dsh_tls_set_pair(&j_outer);
    j_probe_enable = 0;
    memset(&cnt, 0, sizeof cnt);
    (void)hook2_core(&g_env, j_actor, j_rec, &cnt);

    JC(dsh_tls_get_pair() == &j_outer, "退出后指针身份还原（%p）", (void*)dsh_tls_get_pair());
    JC(dsh_tls_get_pair()->col == j_outer.col && dsh_tls_get_pair()->id == j_outer.id,
       "退出后内容仍是外层 {0x%X,0x%X}", dsh_tls_get_pair()->col, dsh_tls_get_pair()->id);

    dsh_tls_set_pair(NULL);
    JC(dsh_tls_get_pair() == NULL, "清空后读者看到 NULL（B 路）");
}

static void j4_no_skip_col10(void)
{
    DshTlsPair directed = { 10u, 0x40D6u };   /* 定向到别的 id ⇒ 落 B 路 */
    bool got, ref;

    jsection("J4跳过第 10 格：定向 id 不匹配时 B 路也看不见第 10 格");

    joint_world_reset();
    j_set_cell(3, 1, 10, 0x1234u);            /* 只在第 10 格存在的技能 */
    dsh_tls_set_pair(&directed);

    got = DshDetour3(j_t2, 3u, 1u, 0x1234u);  /* 私有闸 id 不匹配 -> B 路 */
    ref = RefShadowScanJoint(j_t2, 3u, 1u, 0x1234u);

    JC(got == false, "K3 的 B 路看不见只在第 10 格存在的 0x1234 -> false（31 格减第 10 格）");
    JC(ref == false, "对照扫描（i==10 continue）同样 false");
    JC(got == ref, "两条实现答案一致");

    /* col=0xFFFFFFFF（未定向）时 B 路 == 参考写法；第 10 格必须隐身、其余 30 格照旧 */
    {
        DshTlsPair none = { 0xFFFFFFFFu, 0xFFFFFFFFu };
        int        mismatch = 0, col10_seen = 0, col11_hits = 0;
        uint8_t*   row = (uint8_t*)j_tbl + (3u * 3u + 1u) * DSH_SLOT_ROW_STRIDE + DSH_SLOT_HEADER_OFF;

        for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i)
            *(uint16_t*)(row + i * 2u) = (uint16_t)(0x100u + i * 37u);
        dsh_tls_set_pair(&none);
        for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) {
            uint16_t v = *(const uint16_t*)(row + i * 2u);
            bool     a = DshDetour3(j_t2, 3u, 1u, v);
            bool     b = RefShadowScanJoint(j_t2, 3u, 1u, v);
            if (a != b) ++mismatch;
            if (i == DSH_SHADOW_COL && a) ++col10_seen;
            if (i == 11u && a) ++col11_hits;
        }
        {
            bool a = DshDetour3(j_t2, 3u, 1u, 0x7777u);             /* 表里没有 */
            if (a != RefShadowScanJoint(j_t2, 3u, 1u, 0x7777u)) ++mismatch;
        }
        JC(mismatch == 0, "未定向时 B 路 == 参考写法（31 个逐值 + 1 个不命中，mismatch=%d）",
           mismatch);
        JC(col10_seen == 0, "第 10 格的值被查询时一次都没命中（col10_seen=%d）", col10_seen);
        JC(col11_hits == 1, "第 11 格的值仍然命中（col11_hits=%d）—— 只藏第 10 格", col11_hits);
    }
    dsh_tls_set_pair(NULL);
}

typedef struct JGate {
    uint8_t site[16];
    int     mode;
    int     good_from;
    int     reads;
    int     sleeps;
    int     len;
    uint8_t expect[7];
} JGate;

static void jgate_read(void* ctx, uint8_t* dst)
{
    JGate* g = (JGate*)ctx;
    ++g->reads;
    if (g->mode == 1 && g->reads >= g->good_from)
        memset(g->site, 0, sizeof g->site), memcpy(g->site, g->expect, (size_t)g->len);
    memcpy(dst, g->site, (size_t)g->len);
}

static void jgate_sleep(void* ctx, uint32_t ms)
{
    JGate* g = (JGate*)ctx;
    (void)ms;
    ++g->sleeps;
}

static void jgate_init(JGate* g, const uint8_t* expect, int len, uint8_t fill)
{
    memset(g, 0, sizeof *g);
    memset(g->site, fill, sizeof g->site);
    memcpy(g->expect, expect, (size_t)len);
    g->len = len;
}

/* ---- 第三钩：7 B ---- */
static void j5_gate_hook3(void)
{
    JGate g;
    DshPrologueGate7 out;
    uint8_t snap[16];

    jsection("J5 第三钩 7 B 轮询闸（A 无效字节->原版 / B 一直无效字节 / C 首字节 E9）");

    jgate_init(&g, kDshSig3, 7, 0xA5);
    g.mode = 1; g.good_from = 3;
    JC(DshGatePrologue7(jgate_read, jgate_sleep, &g, DSH_GATE_TIMEOUT_MS, &out) == true,
       "A: 等到 4C 8B 99 18 02 00 00 后放行");
    JC(out.matched == 1 && out.polls == 3u && out.waited_ms == 40u && g.sleeps == 2,
       "A: polls=%u waited=%u ms sleeps=%d（期望 3 / 40 / 2）", out.polls, out.waited_ms, g.sleeps);

    jgate_init(&g, kDshSig3, 7, 0x5A);
    g.mode = 0;
    memcpy(snap, g.site, sizeof snap);
    JC(DshGatePrologue7(jgate_read, jgate_sleep, &g, DSH_GATE_TIMEOUT_MS, &out) == false,
       "B: 一直无效字节 ⇒ 拒绝");
    JC(out.timed_out == 1 && out.waited_ms == DSH_GATE_TIMEOUT_MS &&
       out.polls == DSH_GATE_TIMEOUT_MS / DSH_GATE_POLL_MS + 1u,
       "B: timed_out=1 waited=%u polls=%u（期望 %u / %u）",
       out.waited_ms, out.polls, DSH_GATE_TIMEOUT_MS, DSH_GATE_TIMEOUT_MS / DSH_GATE_POLL_MS + 1u);
    JC(memcmp(snap, g.site, sizeof snap) == 0,
       "B: 站点缓冲 16 B 逐字节未变（闸没有任何写路径）");
    JC(out.live[0] == 0x5A && out.live[6] == 0x5A, "B: 超时日志里复述的是最后读到的无效字节字节");

    /* C：首字节 E9 ⇒ 轮询之前就拒，零 sleep */
    jgate_init(&g, kDshSig3, 7, 0x5A);
    g.site[0] = 0xE9;
    g.mode = 0;
    memcpy(snap, g.site, sizeof snap);
    JC(DshGatePrologue7(jgate_read, jgate_sleep, &g, DSH_GATE_TIMEOUT_MS, &out) == false,
       "C: 首字节 E9 ⇒ 拒绝（别人已占位）");
    JC(out.occupied_e9 == 1 && out.polls == 1u && g.sleeps == 0 && out.waited_ms == 0u,
       "C: polls=1 sleeps=0 waited=0（零 sleep 即拒）");
    JC(memcmp(snap, g.site, sizeof snap) == 0, "C: 站点缓冲 16 B 未变");
}

/* ---- 第二钩：5 B ---- */
static void j6_gate_hook2(void)
{
    JGate g;
    Hook2PrologueGate out;
    uint8_t snap[16];

    jsection("J6 第二钩 5 B 轮询闸（同 A/B/C，16 B 缓冲同一纪律）");

    jgate_init(&g, hook2_prologue_expect, 5, 0xA5);
    g.mode = 1; g.good_from = 3;
    JC(hook2_gate_prologue(jgate_read, jgate_sleep, &g, HOOK2_GATE_TIMEOUT_MS, &out) == 1,
       "A: 等到 48 89 5C 24 08 后放行");
    JC(out.matched == 1 && out.polls == 3u && out.waited_ms == 40u && g.sleeps == 2,
       "A: polls=%u waited=%u sleeps=%d", out.polls, out.waited_ms, g.sleeps);

    jgate_init(&g, hook2_prologue_expect, 5, 0x5A);
    g.mode = 0;
    memcpy(snap, g.site, sizeof snap);
    JC(hook2_gate_prologue(jgate_read, jgate_sleep, &g, HOOK2_GATE_TIMEOUT_MS, &out) == 0,
       "B: 一直无效字节 ⇒ 拒绝");
    JC(out.timed_out == 1 && out.waited_ms == HOOK2_GATE_TIMEOUT_MS &&
       out.polls == HOOK2_GATE_TIMEOUT_MS / HOOK2_GATE_POLL_MS + 1u,
       "B: timed_out=1 waited=%u polls=%u", out.waited_ms, out.polls);
    JC(memcmp(snap, g.site, sizeof snap) == 0, "B: 站点缓冲 16 B 逐字节未变");

    jgate_init(&g, hook2_prologue_expect, 5, 0x5A);
    g.site[0] = 0xE9;
    g.mode = 0;
    memcpy(snap, g.site, sizeof snap);
    JC(hook2_gate_prologue(jgate_read, jgate_sleep, &g, HOOK2_GATE_TIMEOUT_MS, &out) == 0,
       "C: 首字节 E9 ⇒ 拒绝");
    JC(out.occupied_e9 == 1 && out.polls == 1u && g.sleeps == 0 && out.waited_ms == 0u,
       "C: polls=1 sleeps=0 waited=0（零 sleep 即拒）");
    JC(memcmp(snap, g.site, sizeof snap) == 0, "C: 站点缓冲 16 B 未变");
}

static void j7_structure(void)
{
    DshTlsAgg* agg;

    jsection("J7 TLS 结构与映射（d008 = 8 B，聚合 = 0x70，两块地址固定）");

    JC(sizeof(Hook2TlsD008) == 8 && sizeof(DshTlsPair) == 8, "两个视角的 d008 都是 8 B");
    JC(offsetof(Hook2TlsD008, col) == 0 && offsetof(Hook2TlsD008, sid) == 4,
       "Hook2TlsD008: col@+0 / sid@+4");
    JC(offsetof(DshTlsPair, col) == 0 && offsetof(DshTlsPair, id) == 4,
       "DshTlsPair:    col@+0 / id@+4（同一块字节）");
    JC(sizeof(DshTlsAgg) == 0x70, "DshTlsAgg = 0x%zX（0x20+0x18+0x18+0x20）", sizeof(DshTlsAgg));
    JC(offsetof(DshTlsAgg, release) == 0x00 && offsetof(DshTlsAgg, hold) == 0x20 &&
       offsetof(DshTlsAgg, follow) == 0x38 && offsetof(DshTlsAgg, sub) == 0x50,
       "聚合四块偏移 = 0x00/0x20/0x38/0x50");

    agg = dsh_tls_get_agg();
    JC(agg != NULL, "聚合块可用");
    if (agg != NULL) {
        JC(k23_tls_get(HOOK2_TLS_D018) == (void*)&agg->release, "D018 -> agg+0x00（release）");
        JC(k23_tls_get(HOOK2_TLS_D010) == (void*)&agg->follow,  "D010 -> agg+0x38（follow）");
    }
    JC(HOOK2_TLS_D008 == 0u && HOOK2_TLS_D010 == 1u && HOOK2_TLS_D018 == 2u,
       "第二钩逻辑块号 = 0/1/2（映射到共享索引，不再是自己的 TlsAlloc）");
    JC(HOOK2_PROLOGUE_LEN == 5u && DSH_HOOK3_PROLOGUE_LEN == 7u,
       "两钩搬迁长度各自独立：5 B / 7 B");
    JC(HOOK2_SITE_RVA == 0x87BE70u && DSH_HOOK3_RVA == 0x7D8D60u,
       "两钩站点 RVA 未被改动：0x87BE70 / 0x7D8D60");
    JC(DSH_HOOK3_RESUME_RVA == 0x7D8D67u && HOOK2_RESUME_RVA == 0x87BE75u,
       "回跳地址：0x7D8D67 / 0x87BE75");
    JC(HOOK2_MARKER_LO == 0x2FDu && HOOK2_MARKER_HI == 0x303u,
       "marker 区间未被改动：0x2FD..0x303");
    JC(hook2_wl_count() == 248 && hook2_wl_bits(0x432F)==1 && hook2_wl_bits(0x2D5A)==1 && hook2_wl_bits(0x5410)==1 && hook2_wl_bits(0x07E4)==1 && hook2_wl_bits(0x4AFB)==1 && hook2_wl_bits(0x9131)==1 && hook2_wl_bits(0x3436)==1 && hook2_wl_bits(0xC788)==1 && hook2_wl_bits(0xB793)==1 && hook2_wl_bits(0x6CE1)==1 && hook2_wl_bits(0x718D)==3 && hook2_wl_bits(0xD459)==3 && hook2_wl_bits(0x65C9)==3 && hook2_wl_bits(0x39EF)==3 && hook2_wl_bits(0xD15F)==3 && hook2_wl_bits(0x147B)==3 && hook2_wl_bits(0x5CC1)==3 && hook2_wl_bits(0x69D2)==3 && hook2_wl_bits(0x1EEF)==3 && hook2_wl_bits(0xAB6C)==2 && hook2_wl_bits(0xACDA)==3 && hook2_wl_bits(0x9CAC)==1 && hook2_wl_bits(0x23F3)==1 && hook2_wl_bits(0x3856)==1 && hook2_wl_bits(0x24F0)==1 && hook2_wl_bits(0xA57F)==1 && hook2_wl_bits(0xC609)==1 && hook2_wl_bits(0x5A7F)==1 && hook2_wl_bits(0x2C24)==1 && hook2_wl_bits(0x3CF6)==1 && hook2_wl_bits(0x610B)==1 && hook2_wl_bits(0x55B9)==1 && hook2_wl_bits(0x44C3)==1 && hook2_wl_bits(0x1D40)==3 && hook2_wl_bits(0xECCE)==1 && hook2_wl_bits(0x4B98)==1 && hook2_wl_bits(0x38FF)==1 && hook2_wl_bits(0x7E6B)==1 && hook2_wl_bits(0x427F)==1 && hook2_wl_bits(0x8289)==1 && hook2_wl_bits(0xB4EC)==1 && hook2_wl_bits(0x588B)==1 && hook2_wl_bits(0x7E05)==1 && hook2_wl_bits(0xF6E8)==3 && hook2_wl_bits(0xEB0D)==1 && hook2_wl_bits(0x165D)==1 && hook2_wl_bits(0xCC6E)==1 && hook2_wl_bits(0x9DC6)==3 && hook2_wl_bits(0x8C94)==1 && hook2_wl_bits(0xD250)==2 && hook2_wl_bits(0xD16A)==3,
       "NI27 roster including the five retained skills = %d",
       hook2_wl_count());
    JC(hook2_wl_bits(0xA4F2) == 0x03u,
       "0xA4F2 四方斩 键10 可达（bits=0x%02X）", hook2_wl_bits(0xA4F2));
    JC(hook2_wl_bits(0xC7D3) == 0x03u,
       "0xC7D3 暗影剑 键10 可达（bits=0x%02X）", hook2_wl_bits(0xC7D3));
    JC(hook2_wl_bits(0x8905) == 0x03u,
       "0x8905 鬼舞(块296) 键10 可达（bits=0x%02X）", hook2_wl_bits(0x8905));
    JC(hook2_wl_bits(0xA62F) == 0x03u,
       "0xA62F 推突(块296 最终样本) 键10 可达（bits=0x%02X）", hook2_wl_bits(0xA62F));
}

static void j8_hexformat(void)
{
    char b[32];

    jsection("J8 十六进制格式化（地址类日志的可读性前提）");

    JC(k23_hex_str(b, sizeof b, 0x00007FF900000000ull, 16) == 16 &&
       strcmp(b, "00007FF900000000") == 0,
       "16 位地址原样输出：%s（期望 00007FF900000000）", b);
    JC(k23_hex_str(b, sizeof b, 0x87BE70u, 6) == 6 && strcmp(b, "87BE70") == 0,
       "6 位 RVA：%s（期望 87BE70）", b);
    JC(k23_hex_str(b, sizeof b, 0x48u, 2) == 2 && strcmp(b, "48") == 0,
       "2 位字节：%s（期望 48）", b);
    JC(k23_hex_str(b, sizeof b, 0u, 4) == 4 && strcmp(b, "0000") == 0,
       "补零：%s（期望 0000）", b);
    JC(k23_hex_str(b, 4, 0x1234u, 8) == 0, "缓冲不够时返回 0（不越界写）");
    JC(strcmp(b, "0000") == 0, "被拒的调用没有破坏缓冲（仍为 %s）", b);
}

int joint_suite_main(void)
{
    printf("\n============================================================\n");
    printf(" K23 合并工程 · 联调自检（J 段：同一 TLS 索引 + 两个 prologue 闸）\n");
    printf("============================================================\n");

    g_dsh_alloc = j_alloc;
    if (!dsh_tls_init()) {
        printf("  FAIL  dsh_tls_init() 失败，后续无法进行\n");
        ++j_total; ++j_fail;
    }

    j1_shared_index();
    j2_col11();
    j3_restore();
    j4_no_skip_col10();
    j5_gate_hook3();
    j6_gate_hook2();
    j7_structure();
    j8_hexformat();

    printf("\n--- J 段结果：PASS %d / FAIL %d / 共 %d ---\n", j_pass, j_fail, j_total);
    return (j_fail == 0) ? 0 : 1;
}

int joint_suite_pass(void)  { return j_pass; }
int joint_suite_fail(void)  { return j_fail; }
int joint_suite_total(void) { return j_total; }
