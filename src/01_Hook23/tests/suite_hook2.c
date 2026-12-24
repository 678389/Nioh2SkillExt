/* 合成条件、栏位、重入和失败分支测试。 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "hook2.h"

static int g_pass = 0;
static int g_fail = 0;
static int g_total = 0;

#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        g_total++;                                                            \
        if (cond) { g_pass++; printf("  PASS  "); }                            \
        else      { g_fail++; printf("  FAIL  "); }                            \
        printf(__VA_ARGS__);                                                  \
        printf("\n");                                                         \
    } while (0)

static void section(const char* name)
{
    printf("\n---------------- %s ----------------\n", name);
}

#define FAKE_VTBL        ((uintptr_t)0x140155FC50ull)
#define SLOT_CELLS_ROW   (SLOT_ROW_STRIDE / 2)          /* 31        */
#define SLOT_COL0_IDX    (SLOT_COL_BASE / 2)            /* 556 = 0x458/2 */

static __declspec(align(16)) uint8_t  g_actor[0x400];
static __declspec(align(16)) uint8_t  g_module[0x300];
static __declspec(align(16)) uint8_t  g_owner[0xC00];
static __declspec(align(16)) uint8_t  g_owner2[0xC00];
static __declspec(align(16)) uint8_t  g_action[0x40];
static __declspec(align(16)) uint8_t  g_node[0x100];
static __declspec(align(16)) uint16_t g_tbl[2400];
static __declspec(align(16)) uint8_t  g_rec[0x40];

static void*    g_tls[HOOK2_TLS_COUNT];
static volatile int32_t g_release_gate;
static volatile int32_t g_follow_gate;
static volatile int32_t g_seen[2];

typedef struct Mock {
    /* 几何注入 */
    uint32_t vt_ret;
    uint32_t weapon_idx;
    uint8_t  owned;
    int      alloc_fail;
    int      skill_mgr_null;
    /* 观测 */
    void*    vt_self_seen;
    uint32_t w798930_seen;
    uint32_t a24660_sid_seen;
    int      a24660_calls;
    int      h4700_calls;
    uint32_t h4700_col_seen;
    /* orig */
    uint64_t orig_ret;
    int      orig_calls;
    int      d008_set_calls;
    int      d008_seen_valid;
    void*    d008_seen_ptr;
    uint32_t d008_col;
    uint32_t d008_sid;
    /* 嵌套 */
    void*    nested_rec;
    int      nested_done;
    int      nested_d008_valid;
    uint32_t nested_col;
    uint32_t nested_sid;
    uint32_t col_after_nested;
    /* rbx */
    int      rbx_enabled;
    int      rbx_mismatch;
    int      rbx_seq;
    /* 日志 */
    int      log_count;
} Mock;

static Mock   g_m;
static Hook2Env g_env;

static void* m_tls_get(uint32_t block)
{
    if (block >= HOOK2_TLS_COUNT) return NULL;
    return g_tls[block];
}

static void m_tls_set(uint32_t block, void* value)
{
    if (block >= HOOK2_TLS_COUNT) return;
    if (block == HOOK2_TLS_D008) g_m.d008_set_calls++;
    g_tls[block] = value;
}

static uint32_t m_vt_1d0(void* self)
{
    g_m.vt_self_seen = self;
    return g_m.vt_ret;
}

static uint32_t m_798930(uint32_t weapon_obj_id)
{
    g_m.w798930_seen = weapon_obj_id;
    return g_m.weapon_idx;
}

static uint8_t m_a24660(void* skill_mgr, uint16_t sid)
{
    (void)skill_mgr;
    g_m.a24660_calls++;
    g_m.a24660_sid_seen = sid;
    return g_m.owned;
}

static uint16_t m_h4700(const Hook2Env* env, void* self, uint32_t col)
{
    g_m.h4700_calls++;
    g_m.h4700_col_seen = col;
    return hook2_h4700_impl(env, self, col);
}

static void* m_alloc(size_t size)
{
    if (g_m.alloc_fail) return NULL;
    return calloc(1, size);
}

static uint64_t m_read_rbx(void)
{
    g_m.rbx_seq++;
    if (g_m.rbx_mismatch && g_m.rbx_seq >= 2) return 0x0000111122223333ull;
    return 0x7FF70000AAAA5555ull;
}

static void m_log(const char* msg)
{
    (void)msg;
    g_m.log_count++;
}

static uint64_t m_call_orig(void* self, void* rec)
{
    g_m.orig_calls++;

    /* 这就是第三钩 0x7D8D60 会做的事：同一个 TLS 指针，连续取 [0]、[1] */
    {
        const uint32_t* p = (const uint32_t*)g_tls[HOOK2_TLS_D008];
        if (p != NULL) {
            g_m.d008_seen_valid = 1;
            g_m.d008_seen_ptr   = (void*)p;
            g_m.d008_col        = p[0];
            g_m.d008_sid        = p[1];
        }
    }

    if (g_m.nested_rec != NULL && !g_m.nested_done) {
        Hook2Counters tmp;
        memset(&tmp, 0, sizeof(tmp));
        g_m.nested_done = 1;
        (void)hook2_core(&g_env, self, g_m.nested_rec, &tmp);
        {
            const uint32_t* p = (const uint32_t*)g_tls[HOOK2_TLS_D008];
            g_m.col_after_nested = (p != NULL) ? p[0] : 0xDEADBEEFu;
        }
    }
    (void)rec;
    return g_m.orig_ret;
}

static void build_env(void)
{
    memset(&g_env, 0, sizeof(g_env));
    g_env.actor_vtbl      = FAKE_VTBL;
    g_env.skill_mgr       = (void*)(uintptr_t)0x5A5A0000;
    g_env.wl_bits         = hook2_wl_bits;
    g_env.vt_1d0          = m_vt_1d0;
    g_env.fn_798930       = m_798930;
    g_env.fn_a24660       = m_a24660;
    g_env.fn_h4700        = m_h4700;
    g_env.tls_get         = m_tls_get;
    g_env.tls_set         = m_tls_set;
    g_env.alloc           = m_alloc;
    g_env.call_orig       = m_call_orig;
    g_env.read_rbx        = m_read_rbx;
    g_env.g_release_gate  = &g_release_gate;
    g_env.g_follow_gate   = &g_follow_gate;
    g_env.g_seen          = g_seen;
    g_env.log_once        = m_log;
    g_env.rbx_assert_enabled = 0;
}

static void reset_world(void)
{
    memset(&g_m, 0, sizeof(g_m));
    memset(g_tbl, 0, sizeof(g_tbl));
    memset(g_actor, 0, sizeof(g_actor));
    memset(g_module, 0, sizeof(g_module));
    memset(g_owner, 0, sizeof(g_owner));
    memset(g_owner2, 0, sizeof(g_owner2));
    memset(g_action, 0, sizeof(g_action));
    memset(g_node, 0, sizeof(g_node));
    g_tls[0] = g_tls[1] = g_tls[2] = NULL;
    g_release_gate = 0;
    g_follow_gate  = 0;
    g_seen[0] = g_seen[1] = 0;

    g_m.vt_ret     = 0x0000498;
    g_m.weapon_idx = 3;
    g_m.owned      = 1;
    g_m.orig_ret   = 0x00000001ull;

    *(void**)(g_actor + SELF_OFF_VTBL)    = (void*)FAKE_VTBL;
    *(void**)(g_actor + SELF_OFF_MODULE)  = g_module;
    *(void**)(g_actor + SELF_OFF_ACTION)  = g_action;
    *(void**)(g_action + ACT_OFF_NODE)    = g_node;
    *(float*)(g_actor + SELF_OFF_TIME)    = 12.5f;
    *(uint32_t*)(g_actor + SELF_OFF_STANCE) = 1;
    g_actor[SELF_OFF_FLAGS_F0] = 0;

    *(void**)(g_module + MODULE_OFF_OWNER) = g_owner;
    *(void**)(g_owner + OWNER_OFF_T_B)     = NULL;
    /* 唯一的挂表方式：holder(+0xBE8 优先，否则 +0x9B0) + 0x218 = tbl
     * —— 链里没有任何快捷偏移，写在这里就是 forcing function */
    *(void**)(g_owner + OWNER_OFF_T_A + OWNER_OFF_TBL) = g_tbl;

    build_env();
}

static void set_cell(uint32_t w, uint32_t s, uint32_t col, uint16_t v)
{
    size_t row = (size_t)w * 3u + (size_t)s;
    g_tbl[row * SLOT_CELLS_ROW + SLOT_COL0_IDX + col] = v;
}

static void mk_rec(const uint16_t* cond5, uint32_t sid, uint16_t anim_id)
{
    memset(g_rec, 0, sizeof(g_rec));
    memcpy(g_rec, cond5, 5 * sizeof(uint16_t));
    *(uint32_t*)(g_rec + REC_OFF_SKILL_ID) = sid;
    *(uint16_t*)(g_rec + REC_OFF_ANIM_ID)  = anim_id;
}

static Hook2Counters run_core(void)
{
    Hook2Counters cnt;
    memset(&cnt, 0, sizeof(cnt));
    (void)hook2_core(&g_env, g_actor, g_rec, &cnt);
    return cnt;
}

static void fake_detour(void) { }

static const uint8_t SITE32[32] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0xA5, 0x5A, 0xA5
};

static void test_prologue(void)
{

    const uint64_t game_site_va = 0x7FF700000000ull + HOOK2_SITE_RVA;
    const uint64_t site_va      = (uint64_t)(uintptr_t)&fake_detour + 0x10000ull;
    Hook2PatchPlan plan;
    uint8_t  image[32];
    uint8_t  patched[32];
    int      n;

    section("A. prologue = 5 B（7 B 边界只属于 0x87BF70）");

    n = hook2_prologue_insn_len(SITE32);
    CHECK(n == 5, "首指令 mov [rsp+8],rbx 长度 = %d（应为 5，自成一条指令）", n);
    CHECK(n != (int)HOOK2_BF70_PROLOGUE_LEN,
          "本钩搬迁长度 %d != 第一钩的 7（%d）—— 没把 7 B 边界套错",
          n, (int)HOOK2_BF70_PROLOGUE_LEN);
    CHECK(HOOK2_RESUME_RVA == 0x87BE75u,
          "回跳地址 HOOK2_RESUME_RVA = 0x%X（应为 0x87BE75）", HOOK2_RESUME_RVA);
    CHECK(HOOK2_SITE_RVA + HOOK2_PROLOGUE_LEN == 0x87BE75u,
          "真实落点算术：0x%X + 5 = 0x%X（指令边界，不是 +7）",
          HOOK2_SITE_RVA, HOOK2_SITE_RVA + HOOK2_PROLOGUE_LEN);

    memcpy(image, SITE32, sizeof(image));
    CHECK(hook2_plan_prologue(site_va, image, &fake_detour, &plan) == 1,
          "合成记录的入口字节匹配 ⇒ 规划成功");

    CHECK(plan.patch_len == 5u, "patch_len = %u（只覆盖 5 B）", plan.patch_len);
    CHECK(plan.resume_va == site_va + 5u,
          "resume_va = 0x%llX == site+5（指令边界）",
          (unsigned long long)plan.resume_va);
    CHECK(plan.resume_va != site_va + 7u,
          "resume_va != site+7（若按 7 B 搬就会撕碎 0x87BE75 的 mov [rsp+0x10],rbp）");
    CHECK(plan.site_va == site_va, "plan.site_va 回填正确");

    CHECK(plan.patch[0] == 0xE9u, "补丁首字节 = E9");
    CHECK(hook2_decode_e9_target(plan.patch, site_va) == (uint64_t)(uintptr_t)&fake_detour,
          "E9 rel32 反解目标 = 0x%llX == detour",
          (unsigned long long)hook2_decode_e9_target(plan.patch, site_va));

    /* 只覆盖 5 B：把补丁落到 32 B 签名副本上，第 5..31 字节必须原样 */
    memcpy(patched, SITE32, sizeof(patched));
    memcpy(patched, plan.patch, plan.patch_len);
    CHECK(memcmp(patched + 5, SITE32 + 5, 32 - 5) == 0,
          "落补丁后 offset 5..31 一字未动（1 条 5 B 指令，边界干净）");
    CHECK(patched[5] == 0xA5u && patched[6] == 0x5Au && patched[7] == 0xA5u,
          "回跳位置的合成标记保持原值");

    {
        void (*far_detour)(void) = (void (*)(void))(uintptr_t)(site_va + 0x90000000ull);
        CHECK(hook2_plan_prologue(site_va, image, far_detour, &plan) == 0,
              "detour 距落点 > 2 GB ⇒ 拒绝手写 E9（rel32 溢出；真机由 MinHook relay 兜底）");
    }
    /* 反向确认：正常距离下 5 B E9 的编码是自洽的（反解回原目标） */
    {
        Hook2PatchPlan ok2;
        CHECK(hook2_plan_prologue(site_va, image, &fake_detour, &ok2) == 1 &&
              hook2_decode_e9_target(ok2.patch, ok2.site_va) ==
                  (uint64_t)(uintptr_t)&fake_detour,
              "同距离下 5 B E9 自洽（编码→反解 == 目标）");
        (void)game_site_va;
    }

    /* 负向：拿第一钩的 7 B 形态来这里规划，必须被拒 */
    {
        static const uint8_t bf70[8] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x90 };
        Hook2PatchPlan bad;
        CHECK(hook2_plan_prologue(site_va, bf70, &fake_detour, &bad) == 0,
              "0x87BF70 形态（48 8B C4 …）在本钩点被拒（形状不符，不瞎搬）");
    }
    /* 负向：现场已被别的 5 B E9 占住 */
    {
        uint8_t e9[5] = { 0xE9, 0x1E, 0x51, 0x77, 0xFF };
        Hook2PatchPlan bad;
        CHECK(hook2_plan_prologue(site_va, e9, &fake_detour, &bad) == 0,
              "现场是别人的 E9⇒ 拒绝二次装钩（MH_ERROR_ALREADY_CREATED 前置）");
    }
    /* 负向：单个字节被改 */
    {
        uint8_t mut[5];
        Hook2PatchPlan bad;
        memcpy(mut, SITE32, 5);
        mut[3] = 0x2Cu;
        CHECK(hook2_plan_prologue(site_va, mut, &fake_detour, &bad) == 0,
              "签名不符（disp8 被改成 0x2C）⇒ 拒绝");
    }
}

static void test_raw_semantics(void)
{
    section("B. ok = (raw & 0xFF) != 0 / return raw & 0xFF");
    uint16_t cond[5] = { 0x2FD, 0, 0, 0, 0 };
    Hook2Counters cnt;

    CHECK(hook2_ok_from_raw(0x12340000ull) == 0,
          "hook2_ok_from_raw(0x1234_0000) = 0  脏高位必须判假");
    CHECK(hook2_ok_from_raw(0x00000001ull) == 1,
          "hook2_ok_from_raw(0x0000_0001) = 1");
    CHECK(hook2_ret_from_raw(0x12340000ull) == 0x00ull,
          "hook2_ret_from_raw(0x1234_0000) = 0x00（对外抹掉脏高位）");
    CHECK(hook2_ret_from_raw(0x12340001ull) == 0x01ull,
          "hook2_ret_from_raw(0x1234_0001) = 0x01");
    CHECK(hook2_ok_from_raw(0x7FF700AAA500ull) == 0,
          "0x7D8D60 假出口的指针残值 0x7FF7_00AA_A500 ⇒ 判假");
    CHECK(hook2_ok_from_raw(0x7FF700AAA501ull) == 1,
          "同一残值 + al=1 ⇒ 判真");

    /* 端到端：orig 返回脏高位 0x1234_0000，私有路径本会通过 ⇒ 不得布防 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(cond, 0x40D6, 0x1234);
    g_m.orig_ret = 0x12340000ull;
    cnt = run_core();
    CHECK(g_m.orig_calls == 1, "端到端：orig 被调 1 次（%d）", g_m.orig_calls);
    CHECK(g_release_gate == 0,
          "marker=0x2FD 且 orig=0x1234_0000 ⇒ release 门不布防（gate=%d）", g_release_gate);
    CHECK(cnt.arm_release == 0, "arm_release 计数 = %ld（应为 0）", cnt.arm_release);
    {
        /* 直接再问一次返回值：hook2_core 的出口必须是 raw & 0xFF */
        uint64_t r = hook2_core(&g_env, g_actor, g_rec, &cnt);
        CHECK(r == 0x00ull, "core 返回值 = 0x%llX（= raw & 0xFF，不是造真也不是原样 0x12340000）",
              (unsigned long long)r);
    }

    /* 端到端：orig 返回 1 ⇒ 布防 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(cond, 0x40D6, 0x1234);
    g_m.orig_ret = 0x00000001ull;
    cnt = run_core();
    CHECK(g_release_gate == 1, "orig=1 ⇒ release 门布防（gate=%d）", g_release_gate);
    CHECK(cnt.arm_release == 1, "arm_release = %ld", cnt.arm_release);
}

static void test_tls_d008(void)
{
    section("C. TLS d008 = { u32 col @+0x00, u32 sid @+0x04 } 紧邻 8 B");
    uint16_t cond[5] = { 0x2FD, 0, 0, 0, 0 };
    uint16_t cond_11[5] = { 0x2FE, 0, 0, 0, 0 };
    Hook2Counters cnt;

    CHECK(offsetof(Hook2TlsD008, col) == 0, "offsetof(col) = %zu", offsetof(Hook2TlsD008, col));
    CHECK(offsetof(Hook2TlsD008, sid) == 4, "offsetof(sid) = %zu（必须紧贴 col，不连续就读无效字节）",
          offsetof(Hook2TlsD008, sid));
    CHECK(sizeof(Hook2TlsD008) == 8, "sizeof = %zu（8 B，4 对齐）", sizeof(Hook2TlsD008));
    CHECK(offsetof(Hook2TlsD008, sid) == offsetof(Hook2TlsD008, col) + 4,
          "sid 偏移 − col 偏移 = 4（同一个指针连续取 [0]/[1]）");

    /* 运行期：orig 期间同一指针连读 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(cond, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_seen_valid == 1, "orig 期间 d008 非 NULL（第三钩能读到）");
    CHECK(g_m.d008_col == 10u, "orig 期间 *(u32*)p = %u（列 10）", g_m.d008_col);
    CHECK(g_m.d008_sid == 0x40D6u, "orig 期间 *((u32*)p+1) = 0x%X（技能号紧邻）", g_m.d008_sid);
    CHECK(g_tls[HOOK2_TLS_D008] == NULL, "orig 返回后 d008 已还原（= NULL，不是 Set(NULL) 硬清）");
    CHECK(cnt.pass_private == 1, "pass_private = %ld", cnt.pass_private);
}

/* 还原语义：进 detour 前 d008 有外层值 ⇒ 出 detour 必须还是那个值 */
static void test_tls_restore_outer(void)
{
    uint16_t cond[5] = { 0x2FD, 0, 0, 0, 0 };
    static uint32_t outer[2] = { 0xFFFFFFFFu, 0x7777u };
    reset_world();
    g_tls[HOOK2_TLS_D008] = outer;
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(cond, 0x40D6, 0x1234);
    (void)run_core();
    CHECK(g_tls[HOOK2_TLS_D008] == (void*)outer,
          "进 detour 前 d008 = 外层值 ⇒ 出来后仍是外层值（重入安全）");
}

static void test_marker_range(void)
{
    section("D. marker 区间 0x2FD..0x303（0x2FC 不进 / 0x304 不进）");
    CHECK(hook2_in_private_marker(0x2FCu) == 0, "0x2FC → 不进区间");
    CHECK(hook2_in_private_marker(0x2FDu) == 1, "0x2FD → 进区间（LB+B → 第 10 列）");
    CHECK(hook2_in_private_marker(0x2FEu) == 1, "0x2FE → 进区间（dodge-hold → 第 11 列）");
    CHECK(hook2_in_private_marker(0x2FFu) == 1, "0x2FF → 进区间（语义未定，本轮直通）");
    CHECK(hook2_in_private_marker(0x300u) == 1, "0x300 → 进区间（release）");
    CHECK(hook2_in_private_marker(0x301u) == 1, "0x301 → 进区间（hold 计时器）");
    CHECK(hook2_in_private_marker(0x302u) == 1, "0x302 → 进区间（输入组重映射）");
    CHECK(hook2_in_private_marker(0x303u) == 1, "0x303 → 进区间（输入组重映射）");
    CHECK(hook2_in_private_marker(0x304u) == 0, "0x304 → 不进区间");
    CHECK(hook2_in_private_marker(0x0000u) == 0, "0x0000 → 不进区间");
    CHECK(hook2_in_private_marker(0xFFFFu) == 0, "0xFFFF → 不进区间");
    CHECK(hook2_in_private_marker(0x1234u) == 0, "0x1234 → 不进区间");
    CHECK(hook2_in_private_marker(0x2FCu) == 0 && hook2_in_private_marker(0x2FDu) == 1 &&
          hook2_in_private_marker(0x303u) == 1 && hook2_in_private_marker(0x304u) == 0,
          "四个边界一起复核（0x2FC/0x2FD/0x303/0x304）");

    /* 短路求值：五个槽里第一个命中值就是 marker */
    {
        uint16_t cond[5] = { 0x1000, 0x2FE, 0x2FD, 0x2FE, 0x2FD };
        Hook2Counters cnt;
        reset_world();
        set_cell(g_m.weapon_idx, 1, 11, 0x0C19);
        mk_rec(cond, 0x0C19, 0x1234);
        cnt = run_core();
        CHECK(g_m.d008_col == 11u,
              "cond={0x1000,0x2FE,0x2FD,…} ⇒ marker 取第一个命中的 0x2FE（列 11），实际列 = %u",
              g_m.d008_col);
        (void)cnt;
    }
}

static void test_whitelist(void)
{
    int i, b0 = 0, b1 = 0, only1 = 0, only2 = 0;
    int n = hook2_wl_count();
    int asc = 1, hits = 0;
    uint16_t prev_sid = 0;
    section("E. 白名单查表 hook2_wl_bits(sid) → bit0=可占第10列 / bit1=可占第11列");

    CHECK(n == 248, "NI27 K2 entries = %d", n);
    CHECK(hook2_wl_bits(0x40D6) == 0x03u, "0x40D6 → 0x%02X（bit0+bit1 都可）", hook2_wl_bits(0x40D6));
    CHECK(hook2_wl_bits(0x0C19) == 0x03u, "0x0C19 → 0x%02X", hook2_wl_bits(0x0C19));
    CHECK((hook2_wl_bits(0x40D6) & WL_BIT_COL10) != 0, "0x40D6 bit0 = 可占第 10 列");
    CHECK((hook2_wl_bits(0x40D6) & WL_BIT_COL11) != 0, "0x40D6 bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0xAB6C) == 0x02u, "0xAB6C → 0x%02X（只有 bit1）", hook2_wl_bits(0xAB6C));
    CHECK((hook2_wl_bits(0xAB6C) & WL_BIT_COL10) == 0, "0xAB6C 不可占第 10 列（bit0=0）");
    CHECK(hook2_wl_bits(0xC900) == 0u, "0xC900 → 0（金刚，纯增益排除 ⇒ 负对照）");
    CHECK(hook2_wl_bits(0x0000) == 0u, "0x0000 → 0");
    CHECK(hook2_wl_bits(0xFFFF) == 0u, "0xFFFF → 0");
    CHECK(hook2_wl_bits(0x2FD) == 0u && hook2_wl_bits(0x303) == 0u,
          "marker 自身 0x2FD..0x303 → 0（marker 永远过不了白名单闸）");

    CHECK(hook2_wl_bits(0xA4F2) == 0x03u,
          "0xA4F2 四方斩 → 0x%02X（与 0x40D6 同档）", hook2_wl_bits(0xA4F2));
    CHECK((hook2_wl_bits(0xA4F2) & WL_BIT_COL10) != 0,
          "0xA4F2 bit0 = 可占第 10 列（L1+○ 键 10 的前提）");
    CHECK((hook2_wl_bits(0xA4F2) & WL_BIT_COL11) != 0, "0xA4F2 bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0x1234) == 0u, "0x1234 → 0（肯定不在表里的对照组）");
    CHECK(hook2_wl_bits(0xA023) == 0x03u && hook2_wl_bits(0xA5A1) == 0x03u,
          "插入点两侧 0xA023 / 0xA5A1 未被挤坏（仍 0x%02X / 0x%02X）",
          hook2_wl_bits(0xA023), hook2_wl_bits(0xA5A1));

    CHECK(hook2_wl_bits(0xC7D3) == 0x03u,
          "0xC7D3 暗影剑 → 0x%02X（与 0x40D6 / 0xA4F2 同档）", hook2_wl_bits(0xC7D3));
    CHECK((hook2_wl_bits(0xC7D3) & WL_BIT_COL10) != 0,
          "0xC7D3 bit0 = 可占第 10 列（键 10 影槽的前提）");
    CHECK((hook2_wl_bits(0xC7D3) & WL_BIT_COL11) != 0, "0xC7D3 bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0xC5E1) == 0x03u && hook2_wl_bits(0xCA2B) == 0x03u,
          "0xC7D3 插入点两侧 0xC5E1 / 0xCA2B 未被挤坏（仍 0x%02X / 0x%02X）",
          hook2_wl_bits(0xC5E1), hook2_wl_bits(0xCA2B));

    CHECK(hook2_wl_bits(0x8905) == 0x03u,
          "0x8905 鬼舞 → 0x%02X（与 0x40D6 / 0xA4F2 / 0xC7D3 同档）", hook2_wl_bits(0x8905));
    CHECK((hook2_wl_bits(0x8905) & WL_BIT_COL10) != 0,
          "0x8905 bit0 = 可占第 10 列（键 10 影槽的前提）");
    CHECK((hook2_wl_bits(0x8905) & WL_BIT_COL11) != 0, "0x8905 bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0x8812) == 0x03u && hook2_wl_bits(0x8D00) == 0x03u,
          "0x8905 插入点两侧 0x8812 / 0x8D00 未被挤坏（仍 0x%02X / 0x%02X）",
          hook2_wl_bits(0x8812), hook2_wl_bits(0x8D00));

    CHECK(hook2_wl_bits(0xA62F) == 0x03u,
          "0xA62F 推突 → 0x%02X（与 0x40D6/0xA4F2/0xC7D3 同档）", hook2_wl_bits(0xA62F));
    CHECK((hook2_wl_bits(0xA62F) & WL_BIT_COL10) != 0,
          "0xA62F bit0 = 可占第 10 列（键 10 影槽的前提）");
    CHECK((hook2_wl_bits(0xA62F) & WL_BIT_COL11) != 0, "0xA62F bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0xA5A1) == 0x03u && hook2_wl_bits(0xA6F1) == 0x03u,
          "0xA62F 插入点两侧 0xA5A1 / 0xA6F1 未被挤坏（仍 0x%02X / 0x%02X）",
          hook2_wl_bits(0xA5A1), hook2_wl_bits(0xA6F1));

    {
        static const uint16_t nine[10] = {
            0x3D88, 0x66C0, 0x58B8, 0xF266, 0xC211, 0x59AB, 0xBCC7, 0x995E,
            0x741B, 0x7854
        };
        static const char* const nine_nm[10] = {
            "飞龙剑/双刀291", "空木踢/长枪292", "缚绝/锁镰293", "上踢/大斧294",
            "秘剑燕返/大太刀296", "伏蟹/手斧298", "虚空棍/机关棍300", "手刀击/手甲301",
            "闪突刃/薙刀镰299(点按)", "慈悲裁/薙刀镰299(改位)"
        };
        for (i = 0; i < 10; i++) {
            uint32_t v = hook2_wl_bits(nine[i]);
            CHECK(v == 0x03u, "0x%04X %s → 0x%02X（九把样本，必须 bit0+bit1）",
                  nine[i], nine_nm[i], v);
        }
    }

    CHECK(hook2_wl_bits(0x741B) == 0x03u,
          "0x741B 闪突刃 → 0x%02X（点按类，与 0x40D6 同档）", hook2_wl_bits(0x741B));
    CHECK((hook2_wl_bits(0x741B) & WL_BIT_COL10) != 0,
          "0x741B bit0 = 可占第 10 列（L1+○ 键 10 的前提）");
    CHECK((hook2_wl_bits(0x741B) & WL_BIT_COL11) != 0, "0x741B bit1 = 可占第 11 列");
    CHECK(hook2_wl_bits(0x718D) == 0x03u && hook2_wl_bits(0x751B) == 0x02u,
          "0x741B 插入点两侧 0x718D / 0x751B 未被挤坏（仍 0x%02X / 0x%02X）",
          hook2_wl_bits(0x718D), hook2_wl_bits(0x751B));

    for (i = 0; i < 0x10000; i++) {
        uint32_t v = hook2_wl_bits((uint16_t)i);
        if (v & 1u) b0++;
        if (v & 2u) b1++;
        if (v == 1u) only1++;
        if (v == 2u) only2++;
    }
    CHECK(b0 == 232, "NI27 eligible column 10 = %d (229 + 3)", b0);
    CHECK(b1 == 213, "NI27 column 11 = %d (unchanged)", b1);
    CHECK(only2 == 16, "NI27 column 11 only = %d (retired D250)", only2);
    CHECK(only1 == 35, "NI27 column 10 only = %d", only1);

    for (i = 0; i < n; i++) {
        uint16_t sid = 0;
        uint8_t  bits = 0;
        if (!hook2_wl_entry(i, &sid, &bits)) { asc = 0; break; }
        if (i > 0 && sid <= prev_sid) asc = 0;
        if (hook2_wl_bits(sid) != (uint32_t)bits) asc = 0; else hits++;
        prev_sid = sid;
    }
    CHECK(asc, "全表 %d 项按 sid 严格递增，且每项都能被二分查找命中（命中 %d 项）", n, hits);
    CHECK(hook2_wl_entry(0, NULL, NULL) == 1 && hook2_wl_entry(-1, NULL, NULL) == 0 &&
          hook2_wl_entry(n, NULL, NULL) == 0,
          "表项访问器：0 号可读，-1 与 %d 越界即拒（返回 0，不越界读）", n);
}

static void test_behavior(void)
{
    section("F. 路由与全链路行为");
    uint16_t c2fd[5] = { 0x2FD, 0, 0, 0, 0 };
    uint16_t c2fe[5] = { 0x2FE, 0, 0, 0, 0 };
    uint16_t c300[5] = { 0x300, 0, 0, 0, 0 };
    uint16_t c301[5] = { 0x301, 0, 0, 0, 0 };
    uint16_t c302[5] = { 0x302, 0, 0, 0, 0 };
    uint16_t c2ff[5] = { 0x2FF, 0, 0, 0, 0 };
    uint16_t cplain[5] = { 0x0100, 0x0101, 0x0102, 0x0103, 0x0104 };
    Hook2Counters cnt;

    {
        static const uint16_t added[]={0x9cac,0x24f0,0x23f3,0x3856,0xa57f,0xacda,0xc609,0x5a7f,0x2c24,0x3cf6,0x610b,0x55b9,0x44c3,0xecce,0x1d40,0x4b98,0x38ff,0x7e6b,0x427f,0x8289,0xb4ec,0x588b,0x7e05,0xf6e8,0xeb0d,0x165d,0xcc6e,0x9dc6,0x8c94,0xd16a};
        for (unsigned i=0;i<sizeof added/sizeof *added;i++) {
            uint16_t x=added[i];
            reset_world();set_cell(g_m.weapon_idx,1,10,x);
            mk_rec(c2fd,x,0x1234);cnt=run_core();
            CHECK(cnt.pass_private==1 && g_m.orig_calls==1 && g_m.d008_col==10u && g_m.d008_sid==x,"NI27 %04X learned and equipped",x);
            reset_world();set_cell(g_m.weapon_idx,1,10,x);g_m.owned=0;
            mk_rec(c2fd,x,0x1234);cnt=run_core();
            CHECK(cnt.reject_private==1 && !g_m.orig_calls,"NI27 %04X not learned",x);
            reset_world();set_cell(g_m.weapon_idx,1,10,0x40d6);
            mk_rec(c2fd,x,0x1234);cnt=run_core();
            CHECK(cnt.reject_private==1 && !g_m.orig_calls,"NI27 %04X not equipped",x);
        }
    }
/* A saved, learned, now-retired slot cannot intercept either original path. */
    {
        static const uint16_t removed[]={0x288e,0xdc6e,0xf8ac,0x00b1,0xf63c,0x720f,0x3aca,0x6dd3,0xdb0e,0xc130,0x57ba,0x8d56,0x8e8b,0x751b,0xab6c,0xd250};
        for(unsigned i=0;i<sizeof(removed)/sizeof(*removed);i++){
            uint16_t x=removed[i];
            reset_world();
            set_cell(g_m.weapon_idx,1,10,x);mk_rec(c2fd,x,0x1234);
            cnt=run_core();
            CHECK(cnt.reject_private==1 && !g_m.orig_calls,"NI27 %04X legacy slot 10 rejected",x);
            reset_world();
            set_cell(g_m.weapon_idx,1,10,x);set_cell(g_m.weapon_idx,1,11,x);
            mk_rec(c2fe,x,0x1234);cnt=run_core();
            CHECK(cnt.pass_private==1 && g_m.d008_col==11u,"NI27 %04X slot 11 preserved",x);
            for(unsigned also11=0;also11<=1;also11++){
                reset_world();
                *(uint32_t*)(g_node + NODE_OFF_ACT_ID)=x;
                set_cell(g_m.weapon_idx,1,10,x);
                set_cell(g_m.weapon_idx,1,11,also11?x:0x0c19);
                mk_rec(cplain,x,0x1234);cnt=run_core();
                CHECK(g_m.orig_calls==1 && g_m.d008_col==(also11?11u:SLOT_COL_NONE),
                      "NI27 %04X native scan with stale slot and col11=%u",x,also11);
            }
        }
    }

    /* F1 私有路径通过（0x2FD → 列 10） */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_col == 10u && g_m.d008_sid == 0x40D6u,
          "F1 0x2FD + 槽10=0x40D6 + 已学 ⇒ 列 10 / sid 0x40D6");
    CHECK(cnt.pass_private == 1 && g_m.orig_calls == 1, "F1 私有路径通过并调 orig");
    CHECK(g_release_gate == 1, "F1 orig=1 ⇒ d018 布防（release 门 = 1）");
    CHECK(g_m.vt_self_seen == (void*)g_actor,
          "F1 A1：vtbl+0x1D0 收到的是 self（不是残值 rcx）");
    CHECK(g_m.a24660_sid_seen == 0x40D6u,
          "F1 A6：0xA24660 第二参数 = 0x%X（技能号，必须显式传）", g_m.a24660_sid_seen);
    CHECK(g_m.w798930_seen == g_m.vt_ret,
          "F1 0x798930 的入参 = 0x1D0 的返回值（0x%X）", g_m.w798930_seen);

    /* F2 槽值 != 记录技能号 ⇒ 硬 false，不调 orig */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x0C19);
    mk_rec(c2fd, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 0, "F2 槽值(0x0C19) != sid(0x40D6) ⇒ 硬 false，orig 0 次（%d）",
          g_m.orig_calls);
    CHECK(cnt.reject_private == 1, "F2 reject_private = %ld", cnt.reject_private);

    /* F3 槽里的值不在白名单 ⇒ 候选 0 ⇒ 硬 false */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0xC900);
    mk_rec(c2fd, 0xC900, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 0 && cnt.reject_private == 1,
          "F3 槽值 0xC900 不在白名单 ⇒ 硬 false（槽值须过 WL[槽值] 的 bit0）");

    /* F4 技能未持有 ⇒ 硬 false */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_m.owned = 0;
    cnt = run_core();
    CHECK(g_m.orig_calls == 0 && cnt.reject_private == 1,
          "F4 0xA24660 返回 0（未学）⇒ 硬 false，orig 0 次");

    /* F5 0x301 且 actor 合法、flags&5==0 ⇒ 硬 false */
    reset_world();
    mk_rec(c301, 0x40D6, 0x1234);
    g_actor[SELF_OFF_FLAGS_F0] = 0;
    cnt = run_core();
    CHECK(g_m.orig_calls == 0, "F5 0x301 + actor 合法 + (actor+0xF0)&5==0 ⇒ 硬 false，orig 0 次");
    CHECK(cnt.reject_301 == 1, "F5 reject_301 = %ld", cnt.reject_301);
    CHECK(g_m.d008_set_calls == 0, "F5 硬 false 路径不写 TLS（d008 set 次数 = %d）",
          g_m.d008_set_calls);

    /* F6 0x301 但 flags&5 != 0 ⇒ 落普通路由（继续走白名单/原函数） */
    reset_world();
    mk_rec(c301, 0x40D6, 0x1234);
    g_actor[SELF_OFF_FLAGS_F0] = 0x01;
    cnt = run_core();
    CHECK(g_m.orig_calls == 1 && cnt.reject_301 == 0,
          "F6 0x301 + flags&5!=0 ⇒ 不硬 false，正常调 orig（%d 次）", g_m.orig_calls);
    CHECK(g_m.d008_col == SLOT_COL_NONE,
          "F6 0x301 不属私有路径 ⇒ 列号停在哨兵 0x%X", g_m.d008_col);

    /* F7 白名单闸拒 ⇒ 直通且不写 TLS */
    reset_world();
    mk_rec(cplain, 0xC900, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 1, "F7 sid=0xC900 不在白名单 ⇒ 直通 orig 1 次");
    CHECK(g_m.d008_set_calls == 0, "F7 直通路径不写 TLS（d008 set = %d）", g_m.d008_set_calls);
    CHECK(cnt.reject_whitelist == 1, "F7 reject_whitelist = %ld", cnt.reject_whitelist);

    /* F8 普通路径第 10 列命中 */
    reset_world();
    *(uint32_t*)(g_node + NODE_OFF_ACT_ID) = 0x40D6;      /* 当前动作 == sid */
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(cplain, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_col == 10u, "F8 普通路径 cur==sid 且槽10==sid ⇒ 列 10（实际 %u）", g_m.d008_col);

    reset_world();
    *(uint32_t*)(g_node + NODE_OFF_ACT_ID) = 0x0C19;
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);              /* 第 10 列不是它 */
    set_cell(g_m.weapon_idx, 1, 11, 0x0C19);              /* 第 11 列才是 */
    mk_rec(cplain, 0x0C19, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_col == 11u, "F9 第 10 列不匹配、第 11 列匹配 ⇒ 列 11（实际 %u）", g_m.d008_col);
    CHECK(g_m.h4700_calls == 1 && g_m.h4700_col_seen == 11u,
          "F9 FUN_10004700 以第 11 列为参被调（%d 次, col=%u）",
          g_m.h4700_calls, g_m.h4700_col_seen);

    /* F10 普通路径两列都不匹配 ⇒ 哨兵 0xFFFFFFFF */
    reset_world();
    *(uint32_t*)(g_node + NODE_OFF_ACT_ID) = 0x40D6;
    set_cell(g_m.weapon_idx, 1, 10, 0x0C19);
    set_cell(g_m.weapon_idx, 1, 11, 0x0C19);
    mk_rec(cplain, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_col == SLOT_COL_NONE,
          "F10 两列都不匹配 ⇒ 列号 = 0x%X（第三钩 (col&~1)==10 天然不匹配）", g_m.d008_col);

    /* F11 0x300：撤 d010 有效位 + 撤 follow 门 */
    reset_world();
    {
        static uint8_t d010[D018_SIZE];
        memset(d010, 0, sizeof(d010));
        *(uint32_t*)(d010 + D010_OFF_VALID) = 1;
        g_tls[HOOK2_TLS_D010] = d010;
        g_follow_gate = 1;
        set_cell(g_m.weapon_idx, 1, 11, 0x0C19);
        mk_rec(c300, 0x0C19, 0x1234);
        g_m.orig_ret = 1;
        cnt = run_core();
        CHECK(g_m.d008_col == 11u, "F11 0x300 ⇒ 列 11（实际 %u）", g_m.d008_col);
        CHECK(*(uint32_t*)(d010 + D010_OFF_VALID) == 0, "F11 d010+0x14 被清 0");
        CHECK(g_follow_gate == 0, "F11 follow 门（原 DAT_1009d3dc）被撤");
        CHECK(cnt.clear_follow == 1, "F11 clear_follow = %ld", cnt.clear_follow);
    }

    /* F12 d018 分配失败 ⇒ 不布防、不崩 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_m.alloc_fail = 1;
    g_m.orig_ret = 1;
    cnt = run_core();
    CHECK(g_release_gate == 0, "F12 HeapAlloc 失败 ⇒ 不布防（保守出口，D10）");
    CHECK(cnt.arm_release == 0, "F12 arm_release = %ld", cnt.arm_release);

    /* F13 rbx 快照不一致 ⇒ 按拒绝处理（不布防），但返回值不造真 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_m.orig_ret = 0x00000001ull;
    g_env.rbx_assert_enabled = 1;
    g_m.rbx_mismatch = 1;
    cnt = run_core();
    CHECK(cnt.rbx_mismatch == 1, "F13 rbx 快照断言报警（%ld 次）", cnt.rbx_mismatch);
    CHECK(g_release_gate == 0, "F13 报警 ⇒ 按拒绝处理：release 门未布防");
    CHECK(cnt.arm_release == 0, "F13 报警 ⇒ arm_release 0");
    CHECK(g_m.d008_set_calls == 2,
          "F13 TLS 仍对称（set %d 次 = 写 1 + 还原 1）", g_m.d008_set_calls);

    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_m.orig_ret = 0x00000001ull;
    g_env.rbx_assert_enabled = 0;      /* 出厂默认值（B2 修复后）*/
    g_m.rbx_mismatch = 1;              /* mock：第二次起返回脏值 ⇒ 若断言开着必然报警 */
    {
        Hook2Counters cntb;
        int k;
        memset(&cntb, 0, sizeof(cntb));
        for (k = 0; k < 5; ++k) (void)hook2_core(&g_env, g_actor, g_rec, &cntb);
        CHECK(cntb.rbx_mismatch == 0,
              "F13b 断言关闭 ⇒ 不进 rbx 断言分支（mismatch=%ld）", cntb.rbx_mismatch);
        CHECK(g_m.rbx_seq == 0,
              "F13b 断言关闭 ⇒ read_rbx 零调用（seq=%d，B1 热路径不可达）", g_m.rbx_seq);
    }

    /* F14 类型闸不符 ⇒ 直通，不写 TLS */
    reset_world();
    *(void**)(g_actor + SELF_OFF_VTBL) = (void*)(uintptr_t)0xDEADBEEF;
    mk_rec(c2fd, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 1 && cnt.reject_type == 1,
          "F14 *self != base+0x155FC50 ⇒ 直通 orig、不写 TLS");
    CHECK(g_m.d008_set_calls == 0, "F14 类型闸拒后 d008 set = %d", g_m.d008_set_calls);

    /* F15 rec+0x2E != 0（sid >= 0x10000）⇒ 私有路径必拒（D8 数据层义务） */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_rec[REC_OFF_SKILL_ID + 2] = 0x01;                   /* 高字节脏 */
    cnt = run_core();
    CHECK(g_m.orig_calls == 0 && cnt.reject_private == 1,
          "F15 rec+0x2E != 0（sid=0x0140D6）⇒ 32 位读对不上槽值 ⇒ 硬 false");

    /* F16 T_B(+0xBE8) 非零优先（cmove 语义） */
    reset_world();
    *(void**)(g_owner + OWNER_OFF_T_B) = g_owner2;
    *(void**)(g_owner2 + OWNER_OFF_T_A + OWNER_OFF_TBL) = g_tbl;
    set_cell(g_m.weapon_idx, 1, 10, 0x0C19);              /* T_A 里的值（不该被读） */
    /* T_B 走另一张表更彻底：T_B 是**另一个对象**，它自己的 +0x218 才是表基址 */
    {
        static uint16_t tbl_b[2400];
        memset(tbl_b, 0, sizeof(tbl_b));
        *(void**)(g_owner2 + OWNER_OFF_T_A + OWNER_OFF_TBL) = g_tbl;  /* 干扰值（不该被读）*/
        *(void**)(g_owner2 + OWNER_OFF_TBL) = tbl_b;
        tbl_b[((size_t)g_m.weapon_idx * 3 + 1) * SLOT_CELLS_ROW + SLOT_COL0_IDX + 10] = 0x40D6;
        mk_rec(c2fd, 0x40D6, 0x1234);
        cnt = run_core();
        CHECK(cnt.pass_private == 1,
              "F16 +0xBE8 非零 ⇒ holder 取 T_B（跳过 +0x9B0 内联副本），私有路径通过");
    }

    /* F17 0x302 / 0x303 ⇒ 普通路由（不硬 false） */
    reset_world();
    mk_rec(c302, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 1 && cnt.reject_private == 0,
          "F17 0x302 ⇒ 普通路由直通（本轮不实现输入组重映射）");

    reset_world();
    mk_rec(c2ff, 0x40D6, 0x1234);
    cnt = run_core();
    CHECK(g_m.orig_calls == 1, "F18 0x2FF ⇒ 按直通实现：orig 1 次，不做子状态机");

    /* F19 0x2FE ⇒ 列 11 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 11, 0x0C19);
    mk_rec(c2fe, 0x0C19, 0x1234);
    cnt = run_core();
    CHECK(g_m.d008_col == 11u, "F19 0x2FE ⇒ 列 11（实际 %u）", g_m.d008_col);

    /* F20 嵌套调用：内层 payload 独立、外层被还原 */
    reset_world();
    {
        static uint8_t rec_inner[0x40];
        memset(rec_inner, 0, sizeof(rec_inner));
        *(uint16_t*)rec_inner = 0x2FD;
        *(uint32_t*)(rec_inner + REC_OFF_SKILL_ID) = 0x0C19;
        set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
        set_cell(g_m.weapon_idx, 1, 11, 0x0C19);
        mk_rec(c2fd, 0x40D6, 0x1234);
        g_m.nested_rec = rec_inner;
        cnt = run_core();
        CHECK(g_m.nested_done == 1, "F20 内层 core 在 orig 期间被调（模拟遍历重入）");
        CHECK(g_m.col_after_nested == 10u,
              "F20 内层返回后外层 payload 复原为列 10（实际 %u）", g_m.col_after_nested);
    }

    /* F21 一次性证据日志：同一 marker 只记一次 */
    reset_world();
    set_cell(g_m.weapon_idx, 1, 10, 0x40D6);
    mk_rec(c2fd, 0x40D6, 0x1234);
    g_m.orig_ret = 1;
    cnt = run_core();
    (void)run_core();
    (void)run_core();
    CHECK(g_m.log_count == 1,
          "F21 marker 0x2FD 的证据日志只打一次（log=%d 次 / 三次调用）", g_m.log_count);
    CHECK(cnt.seen_2fd == 1, "F21 seen_2fd = %ld", cnt.seen_2fd);
}

#define GATE_SITE_SIZE 16

typedef struct GateFx {
    uint8_t  site[GATE_SITE_SIZE];         /* 模拟站点页（前 5 B 有效）      */
    uint8_t  site_shadow[GATE_SITE_SIZE];  /* 现场快照（比对“未变”）          */
    int      reads;                        /* 被读次数                        */
    int      sleeps;                       /* 被 sleep 次数                   */
    uint32_t sleep_ms_sum;                 /* sleep 累计毫秒                  */
    int      writes;                       /* 模拟写入次数（只有放行才可能 >0）*/
    int      mode;
    int      good_from;                    /* 第 N 次读起返回原版（1-based）  */
} GateFx;

static void gate_reset(GateFx* fx, int mode, int good_from, const uint8_t* five)
{
    memset(fx, 0, sizeof(*fx));
    fx->mode = mode;
    fx->good_from = good_from;
    memset(fx->site, 0x00, sizeof(fx->site));
    memcpy(fx->site, five, HOOK2_PROLOGUE_LEN);
    memcpy(fx->site_shadow, fx->site, sizeof(fx->site));
}

static void gate_read(void* ctx, uint8_t dst[HOOK2_PROLOGUE_LEN])
{
    GateFx* fx = (GateFx*)ctx;
    fx->reads++;
    if (fx->mode == 2) {                    /* 一直被别人 5 B E9 占着 */
        memset(dst, 0, HOOK2_PROLOGUE_LEN);
        dst[0] = 0xE9u;
        return;
    }
    if (fx->mode == 3 && fx->reads >= 3) {  /* 等到第 3 次读时别人装上了 E9 */
        memset(dst, 0, HOOK2_PROLOGUE_LEN);
        dst[0] = 0xE9u;
        return;
    }
    if (fx->mode == 0 && fx->reads >= fx->good_from) {
        /* 模拟函数入口就绪 */
        memcpy(fx->site, hook2_prologue_expect, HOOK2_PROLOGUE_LEN);
    }
    memcpy(dst, fx->site, HOOK2_PROLOGUE_LEN);
}

static void gate_sleep(void* ctx, uint32_t ms)
{
    GateFx* fx = (GateFx*)ctx;
    fx->sleeps++;
    fx->sleep_ms_sum += ms;
}

/* 模拟“装钩写入站点”：真实安装层在闸放行后才会 patch */
static int gate_apply_patch(GateFx* fx)
{
    if (!hook2_prologue_matches(fx->site)) return 0;
    fx->site[0] = 0xE9u;
    fx->writes++;
    return 1;
}

static void test_prologue_gate(void)
{
    static const uint8_t garbage[HOOK2_PROLOGUE_LEN] = { 0x84, 0x98, 0xC5, 0x42, 0x80 };
    static const uint8_t e9site[HOOK2_PROLOGUE_LEN]  = { 0xE9, 0x11, 0x22, 0x33, 0x44 };
    const uint64_t site_va = (uint64_t)(uintptr_t)&fake_detour + 0x10000ull;
    GateFx fx;
    Hook2PrologueGate gate;
    Hook2PatchPlan plan;

    section("H. prologue 轮询闸（等到了 / 一直无效字节 / 别人已占位）");

    gate_reset(&fx, 0, 2, garbage);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, HOOK2_GATE_TIMEOUT_MS, &gate) == 1,
          "A 首读无效字节(84 98 C5 42 80)、次读变原版 ⇒ 闸放行（返回 1）");
    CHECK(gate.matched == 1 && gate.timed_out == 0 && gate.occupied_e9 == 0,
          "A 结果位只有 matched（matched=%d timed_out=%d occupied_e9=%d）",
          gate.matched, gate.timed_out, gate.occupied_e9);
    CHECK(gate.polls == 2u && gate.waited_ms == HOOK2_GATE_POLL_MS,
          "A 读 %u 次、等 %u ms（= 1 轮 × %u ms）",
          gate.polls, gate.waited_ms, HOOK2_GATE_POLL_MS);
    CHECK(fx.sleeps == 1 && fx.sleep_ms_sum == HOOK2_GATE_POLL_MS,
          "A sleep %d 次、累计 %u ms（每轮 %u ms）",
          fx.sleeps, fx.sleep_ms_sum, HOOK2_GATE_POLL_MS);
    CHECK(hook2_prologue_matches(gate.live),
          "A 放行时 live = 48 89 5C 24 08（原版 prologue，不再是残页）");
    CHECK(hook2_plan_prologue(site_va, gate.live, &fake_detour, &plan) == 1 &&
          plan.patch[0] == 0xE9u && plan.patch_len == 5u && plan.resume_va == site_va + 5u,
          "A 拿闸给的字节建 plan：成功、E9、5 B、回跳 = site+5 ⇒ 装钩成功");
    CHECK(gate_apply_patch(&fx) == 1 && fx.writes == 1 && fx.site[0] == 0xE9u,
          "A 放行后写入 1 次（站点首字节变 E9）");

    /* ---- A'：首读就正确 ⇒ 零等待（不给正常路径加 20 ms 税）---- */
    gate_reset(&fx, 0, 1, hook2_prologue_expect);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, HOOK2_GATE_TIMEOUT_MS, &gate) == 1 &&
          gate.polls == 1u && gate.waited_ms == 0u && fx.sleeps == 0,
          "A' 首读即原版 ⇒ 放行且 0 轮 sleep（polls=%u waited=%u ms）",
          gate.polls, gate.waited_ms);

    gate_reset(&fx, 1, 0, garbage);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, 60u, &gate) == 0,
          "B 一直无效字节 ⇒ 闸拒绝（返回 0）");
    CHECK(gate.timed_out == 1 && gate.matched == 0 && gate.occupied_e9 == 0,
          "B 结果位只有 timed_out（timed_out=%d matched=%d occupied_e9=%d）",
          gate.timed_out, gate.matched, gate.occupied_e9);
    CHECK(gate.waited_ms == 60u && gate.polls == 4u,
          "B 等到 %u ms 超时、共读 %u 次（首读 + 3 轮 × %u ms）",
          gate.waited_ms, gate.polls, HOOK2_GATE_POLL_MS);
    CHECK(hook2_prologue_matches(gate.live) == 0 &&
          memcmp(gate.live, garbage, HOOK2_PROLOGUE_LEN) == 0,
          "B 超时日志能复述现场：live 仍是 84 98 C5 42 80");
    CHECK(memcmp(fx.site, fx.site_shadow, sizeof(fx.site)) == 0 && fx.writes == 0,
          "B 拒绝时站点缓冲区 %d B 逐字节未变、写入 %d 次",
          (int)sizeof(fx.site), fx.writes);

    /* ---- B'：timeout = 0 ⇒ 不轮询，按现场直接判 ---- */
    gate_reset(&fx, 1, 0, garbage);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, 0u, &gate) == 0 &&
          gate.timed_out == 1 && gate.polls == 1u && gate.waited_ms == 0u && fx.sleeps == 0,
          "B' timeout=0 ⇒ 读 1 次即判超时、0 轮 sleep（轮询边界正确）");

    /* ---- C：首字节 E9 ⇒ 立刻拒绝、记 occupied-E9、不进轮询 ---- */
    gate_reset(&fx, 2, 0, e9site);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, HOOK2_GATE_TIMEOUT_MS, &gate) == 0,
          "C 首字节 E9 ⇒ 闸立刻拒绝（返回 0）");
    CHECK(gate.occupied_e9 == 1 && gate.timed_out == 0 && gate.matched == 0,
          "C 结果位只有 occupied_e9（occupied=%d timed_out=%d matched=%d）",
          gate.occupied_e9, gate.timed_out, gate.matched);
    CHECK(gate.polls == 1u && gate.waited_ms == 0u && fx.sleeps == 0 && fx.reads == 1,
          "C 没进轮询：读 %d 次 / sleep %d 次 / 等 %u ms（E9 判在轮询之前）",
          fx.reads, fx.sleeps, gate.waited_ms);
    CHECK(memcmp(fx.site, fx.site_shadow, sizeof(fx.site)) == 0 && fx.writes == 0,
          "C 拒绝时站点缓冲区逐字节未变、写入 %d 次（E9 场景不写）", fx.writes);

    /* ---- C'：轮询中途别人抢先装 E9 ⇒ 立即按占位拒，不耗满超时 ---- */
    gate_reset(&fx, 3, 0, garbage);
    CHECK(hook2_gate_prologue(gate_read, gate_sleep, &fx, HOOK2_GATE_TIMEOUT_MS, &gate) == 0 &&
          gate.occupied_e9 == 1 && gate.timed_out == 0,
          "C' 轮询中途冒出 E9 ⇒ 记 occupied_e9、不当成超时（两条拒绝理由不混）");
    CHECK(gate.polls == 3u && gate.waited_ms == 2u * HOOK2_GATE_POLL_MS,
          "C' 第 %u 次读发现 E9、只等了 %u ms（没耗满 %u ms）",
          gate.polls, gate.waited_ms, HOOK2_GATE_TIMEOUT_MS);

    CHECK(HOOK2_GATE_TIMEOUT_MS == 8000u && HOOK2_GATE_POLL_MS == 20u,
          "闸默认参数 = %u ms 超时 / %u ms 一轮",
          HOOK2_GATE_TIMEOUT_MS, HOOK2_GATE_POLL_MS);
    CHECK(HOOK2_GATE_TIMEOUT_MS / HOOK2_GATE_POLL_MS == 400u,
          "满超时 = %u 轮（%u / %u）",
          HOOK2_GATE_TIMEOUT_MS / HOOK2_GATE_POLL_MS,
          HOOK2_GATE_TIMEOUT_MS, HOOK2_GATE_POLL_MS);
}

static void test_invariants(void)
{
    section("G. 常量与边界复查");
    CHECK(HOOK2_SITE_RVA == 0x87BE70u, "钩点 RVA = 0x%X（站点表 #0）", HOOK2_SITE_RVA);
    CHECK(HOOK2_PROLOGUE_LEN == 5u, "搬迁长度常量 = %u（不是 7）", HOOK2_PROLOGUE_LEN);
    CHECK(HOOK2_BF70_PROLOGUE_LEN == 7u, "第一钩 0x87BF70 的 7 B 常量独立存在、未被借用");
    CHECK(hook2_prologue_expect[0] == 0x48 && hook2_prologue_expect[1] == 0x89 &&
          hook2_prologue_expect[2] == 0x5C && hook2_prologue_expect[3] == 0x24 &&
          hook2_prologue_expect[4] == 0x08,
          "期望 prologue = 48 89 5C 24 08");
    CHECK(OWNER_OFF_T_A == 0x9B0u && OWNER_OFF_T_B == 0xBE8u && OWNER_OFF_TBL == 0x218u,
          "槽链偏移 = +0x9B0 / +0xBE8 / +0x218（三段都在链上）");

    CHECK(OWNER_OFF_T_A + OWNER_OFF_TBL == 0xBC8u,
          "0x9B0+0x218 = 0x%X：派生地址，绝不是代码里的独立读点",
          (unsigned)(OWNER_OFF_T_A + OWNER_OFF_TBL));
    CHECK(MODULE_OFF_OWNER == 0x270u && SLOT_COL_BASE == 0x458u && SLOT_ROW_STRIDE == 0x3Eu,
          "槽表几何 = self+0x50 → +0x270 → +0xBE8/+0x9B0 → +0x218 → 0x458+col*2");
}

int hook2_suite_main(void)
{

    printf("=== K2 第二钩 0x87BE70 · 离线自检（零游戏进程）===\n");
    printf("hook2 版本 %s\n\n", HOOK2_VERSION);

    test_prologue();
    test_raw_semantics();
    test_tls_d008();
    test_tls_restore_outer();
    test_marker_range();
    test_whitelist();
    test_behavior();
    test_prologue_gate();
    test_invariants();

    printf("\n=== 结果：PASS %d / FAIL %d / 共 %d ===\n", g_pass, g_fail, g_total);
    if (g_fail == 0) printf("=== ALL PASS===\n");
    return (g_fail == 0) ? 0 : 1;
}

/* ---- K23 合并自检入口的计数出口（本 TU 内 static 计数，唯一出口） ---- */
int hook2_suite_pass(void)  { return g_pass; }
int hook2_suite_fail(void)  { return g_fail; }
int hook2_suite_total(void) { return g_total; }
