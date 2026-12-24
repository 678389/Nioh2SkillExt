/* 合成输入、寄存器和栈帧副本测试。 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "hook1.h"
#include "hook2.h"
#include "k23_relay.h"

static int g_pass = 0;
static int g_fail = 0;
static int g_total = 0;

#define RC(cond, ...)                                                         \
    do {                                                                      \
        g_total++;                                                            \
        if (cond) { g_pass++; printf("  PASS  "); }                            \
        else      { g_fail++; printf("  FAIL  "); }                            \
        printf(__VA_ARGS__);                                                   \
        printf("\n");                                                          \
    } while (0)

static void section(const char* t)
{
    printf("\n---------------- %s ----------------\n", t);
}

#define FAKE_VTBL      ((uintptr_t)0x00007FF700001000ull)

static __declspec(align(16)) uint8_t g_actor[0x400];
static uint8_t g_module[0x300];
static uint8_t g_owner[0xA00];
static uint16_t g_tbl[0x1000];

static uint16_t g_sid_wl = 0;      /* 白名单里第一个 bit0 命中的技能号（运行时找） */

static void set_cell(uint32_t w, uint32_t s, uint32_t col, uint16_t v)
{
    size_t row = (size_t)w * 3u + (size_t)s;
    g_tbl[row * (SLOT_ROW_STRIDE / 2) + (SLOT_COL_BASE / 2) + col] = v;
}

static void build_world(void)
{
    uint32_t sid;

    memset(g_actor,  0, sizeof(g_actor));
    memset(g_module, 0, sizeof(g_module));
    memset(g_owner,  0, sizeof(g_owner));
    memset(g_tbl,    0, sizeof(g_tbl));

    *(void**)(g_actor + SELF_OFF_VTBL)   = (void*)FAKE_VTBL;
    *(void**)(g_actor + SELF_OFF_MODULE) = g_module;
    *(uint32_t*)(g_actor + SELF_OFF_STANCE) = 1;
    *(float*)(g_actor + SELF_OFF_TIME)   = 12.5f;

    *(void**)(g_module + MODULE_OFF_OWNER) = g_owner;
    *(void**)(g_owner + OWNER_OFF_T_B)     = NULL;
    *(void**)(g_owner + OWNER_OFF_T_A + OWNER_OFF_TBL) = g_tbl;

    for (sid = 1; sid < 0x10000u; ++sid) {
        if ((hook2_wl_bits((uint16_t)sid) & WL_BIT_COL10) != 0) { g_sid_wl = (uint16_t)sid; break; }
    }
}

static void build_rec(uint8_t rec[0x40], uint16_t marker, uint32_t sid, uint16_t anim)
{
    int i;
    memset(rec, 0, 0x40);
    for (i = 0; i < 0x40; ++i) rec[i] = (uint8_t)(0x31u + (uint32_t)i);   /* 0x31..0x70 花纹 */
    if (marker != 0) ((uint16_t*)rec)[0] = marker;
    rec[0x0B] = 0x05;
    rec[0x0C] = 0x00;
    rec[0x0D] = 0x03;
    rec[0x0E] = 0x01;
    *(uint16_t*)(rec + 0x14) = anim;
    *(uint32_t*)(rec + 0x2C) = sid;
}

/* 假原函数：记下"它收到的记录指针"和那 64 B 的内容，返回一个**高位脏**的值，
 * 用来同时压"原值直传（不 mask）"这条纪律。 */
static uint64_t __fastcall fake_orig(void* self, void* rec);
static void*    g_orig_rec_ptr   = NULL;
static uint8_t  g_orig_rec_copy[0x40];
static int      g_orig_calls     = 0;
static uint64_t g_orig_ret       = 0x00007FF700004500ull;

static uint64_t __fastcall fake_orig(void* self, void* rec)
{
    (void)self;
    g_orig_calls++;
    g_orig_rec_ptr = rec;
    if (rec != NULL) memcpy(g_orig_rec_copy, rec, 0x40);
    return g_orig_ret;
}

static uint32_t g_act_now  = 0u;
static int      g_act_ok   = 1;
static int      g_act_calls = 0;

static int act_read(void* ctx, uint32_t* out)
{
    (void)ctx;
    g_act_calls++;
    if (out != NULL) *out = g_act_now;
    return g_act_ok;
}

/* 装好"actor 闸 + 输入位注入"的全局 env（F2/F3/F5/G1 都用它，避免各写一份） */
static void set_env_act(uint32_t act, int ok)
{
    Hook1Env env;
    memset(&env, 0, sizeof(env));
    env.actor_vtbl = FAKE_VTBL;
    env.log        = NULL;
    env.act_read   = act_read;
    env.act_ctx    = NULL;
    env.game_base  = 0;          /* 走注入件，不用真读法 */
    env.player     = 0u;
    g_act_now      = act;
    g_act_ok       = ok;
    hook1_set_env(&env);
}

static void set_env_combo(void)
{
    hook1_skip_group0_set(1);
    set_env_act(HOOK1_ACT_O_COMBO_HOLD, 1);
}

static uint32_t k1_checksum(void)
{
    uint32_t checksum = 2166136261u;
    for (size_t i = 0; i < HOOK1_SIG_LEN; ++i)
        checksum = (checksum ^ kHook1Sig32[i]) * 16777619u;
    return checksum;
}

typedef struct GateScript {
    int      calls;
    int      sleep_calls;
    uint32_t sleep_total;
    int      e9_at;          /* 第几次读开始返回 E9（1 = 首读）      */
    int      good_at;        /* 第几次读开始返回原版（0 = 永不好）   */
    uint8_t  junk[HOOK1_PROLOGUE_LEN];
} GateScript;

static void gs_read(void* ctx, uint8_t dst[HOOK1_PROLOGUE_LEN])
{
    GateScript* s = (GateScript*)ctx;
    s->calls++;
    if (s->e9_at > 0 && s->calls >= s->e9_at) {
        memset(dst, 0, HOOK1_PROLOGUE_LEN);
        dst[0] = 0xE9u;
        dst[1] = 0x60u;
        return;
    }
    if (s->good_at > 0 && s->calls >= s->good_at) {
        memcpy(dst, kHook1Sig32, HOOK1_PROLOGUE_LEN);
        return;
    }
    memcpy(dst, s->junk, HOOK1_PROLOGUE_LEN);
}

static void gs_sleep(void* ctx, uint32_t ms)
{
    GateScript* s = (GateScript*)ctx;
    s->sleep_calls++;
    s->sleep_total += ms;
}

static void test_f1_prologue(void)
{
    Hook1PrologueGate gate;
    GateScript        s;
    Hook1PatchPlan    plan;
    uint64_t          site_va = (uint64_t)(uintptr_t)&fake_orig + 0x10000ull;
    int               n;

    section("F1. 第一钩 prologue = 7 B（不是 5 B）/ 回跳 site+7 / 拒装条件");

    /* --- 签名就是站点表 #1 的 32 B（两路互证的字节）--- */
    RC(k1_checksum() == 0xC9A0F0DEu,
       "K1 入口 32 字节校验和匹配");
    RC(kHook1Sig32[0] == 0x48 && kHook1Sig32[1] == 0x8B && kHook1Sig32[2] == 0xC4 &&
       kHook1Sig32[3] == 0x48 && kHook1Sig32[4] == 0x89 && kHook1Sig32[5] == 0x58 &&
       kHook1Sig32[6] == 0x08,
       "首两条 = 48 8B C4 (mov rax,rsp, 3 B) + 48 89 58 08 (mov [rax+8],rbx, 4 B)");
    RC(kHook1Sig32[7] == 0x48 && kHook1Sig32[8] == 0x89 &&
       kHook1Sig32[9] == 0x70 && kHook1Sig32[10] == 0x10,
       "+7 处是下一条指令的开头 48 89 70 10（mov [rax+0x10],rsi）—— 7 B 落在指令边界上");

    /* --- 识别器：只认这一种形态 --- */
    n = hook1_prologue_insn_len(kHook1Sig32);
    RC(n == 7, "hook1_prologue_insn_len(原版) = %d（必须 7）", n);
    RC(HOOK1_PROLOGUE_LEN == 7u && HOOK2_PROLOGUE_LEN == 5u,
       "两个常量不混：HOOK1_PROLOGUE_LEN=%u / HOOK2_PROLOGUE_LEN=%u",
       HOOK1_PROLOGUE_LEN, HOOK2_PROLOGUE_LEN);
    RC(HOOK1_RESUME_RVA == 0x87BF77u,
       "回跳地址 HOOK1_RESUME_RVA = 0x%X（= 0x87BF70 + 7）", HOOK1_RESUME_RVA);

    {   /* 只搬 5 B 的形态（第二钩那种）必须被第一钩拒 */
        static const uint8_t five[16] = { 0x48,0x89,0x5C,0x24,0x08, 0x48,0x89,0x6C,0x24,0x10 };
        RC(hook1_prologue_insn_len(five) == 0,
           "第二钩形态 48 89 5C 24 08 … 在 0x87BF70 被拒（形状不符，不瞎搬）");
    }
    {
        uint8_t mut[16];
        memcpy(mut, kHook1Sig32, sizeof(mut));
        mut[5] = 0x59;               /* modrm 改成 [rcx+8] */
        RC(hook1_prologue_insn_len(mut) == 0,
           "第 2 条被改成 mov [rax+8],rcx ⇒ 拒（第二条的基址/寄存器必须逐字节对上）");
    }
    {   /* +7 不在指令边界（第三条被改） */
        uint8_t mut[16];
        memcpy(mut, kHook1Sig32, sizeof(mut));
        mut[9] = 0x71;
        RC(hook1_prologue_insn_len(mut) == 0,
           "+7 处不是 48 89 70 10 ⇒ 拒（'7 B 落在边界'不成立就不许搬）");
    }

    /* --- 规划：E9 覆盖 7 B、resume = site+7 --- */
    RC(hook1_plan_prologue(site_va, kHook1Sig32, (const void*)&fake_orig, &plan) == 1,
       "原版现场 ⇒ 规划成功");
    RC(plan.patch_len == 7u, "patch_len = %u（覆盖 7 B，与搬走的长度一致）", plan.patch_len);
    RC(plan.resume_va == site_va + 7u,
       "resume_va = 0x%llX == site+7（指令边界，不是 site+5）",
       (unsigned long long)plan.resume_va);
    RC(plan.patch[0] == 0xE9u && plan.patch[5] == 0x90u && plan.patch[6] == 0x90u,
       "补丁形态 = E9 rel32 + 2×NOP（不留残骸）");
    RC(hook1_decode_e9_target(plan.patch, site_va) == (uint64_t)(uintptr_t)&fake_orig,
       "E9 rel32 反解 == detour");
    {   /* 落补丁后 +7 起一字未动：这是"回跳点真的在指令边界"的另一半证据 */
        uint8_t patched[32];
        memcpy(patched, kHook1Sig32, sizeof(patched));
        memcpy(patched, plan.patch, plan.patch_len);
        RC(memcmp(patched + 7, kHook1Sig32 + 7, 32 - 7) == 0,
           "落 7 B 补丁后 offset 7..31 一字未动（mov [rax+0x10],rsi 仍在回跳点）");
        RC(patched[7] == 0x48 && patched[8] == 0x89, "0x87BF77 起仍是 48 89 70 10");
    }

    /* --- 拒装：首字节 E9 --- */
    {
        uint8_t e9[32];
        Hook1PatchPlan bad;
        memcpy(e9, kHook1Sig32, sizeof(e9));
        e9[0] = 0xE9u;
        RC(hook1_plan_prologue(site_va, e9, (const void*)&fake_orig, &bad) == 0,
           "现场首字节 E9（别人的钩）⇒ 拒绝二次装钩，0 字节写入");
    }
    {   /* 单个字节被改（签名漂移） */
        uint8_t mut[32];
        Hook1PatchPlan bad;
        memcpy(mut, kHook1Sig32, sizeof(mut));
        mut[20] = 0x00;
        RC(hook1_plan_prologue(site_va, mut, (const void*)&fake_orig, &bad) == 0,
           "签名漂移（+20 被改）⇒ 拒绝");
    }

    /* --- 轮询闸：E9 ⇒ 零 sleep 即拒 --- */
    memset(&s, 0, sizeof(s));
    s.e9_at = 1;
    s.good_at = 1;
    RC(hook1_gate_prologue(gs_read, gs_sleep, &s, 8000u, &gate) == 0 &&
       gate.occupied_e9 == 1,
       "首读即 E9 ⇒ 判 occupied_e9（不靠等）");
    RC(s.sleep_calls == 0 && gate.waited_ms == 0u && gate.polls == 1u,
       "零 sleep 即拒：sleep_calls=%d waited=%u polls=%u", s.sleep_calls,
       gate.waited_ms, gate.polls);

    /* --- 闸：首读就好（快路径）--- */
    memset(&s, 0, sizeof(s));
    s.good_at = 1;
    RC(hook1_gate_prologue(gs_read, gs_sleep, &s, 8000u, &gate) == 1 &&
       gate.matched == 1 && s.sleep_calls == 0,
       "首读就是原版 7 B ⇒ 立即放行（0 次 sleep）");

    /* --- 闸：等到第 3 次读才好（模拟延迟就绪）--- */
    memset(&s, 0, sizeof(s));
    memset(s.junk, 0xCC, sizeof(s.junk));
    s.good_at = 3;
    RC(hook1_gate_prologue(gs_read, gs_sleep, &s, 8000u, &gate) == 1 &&
       gate.matched == 1 && gate.polls == 3u && gate.waited_ms == 2u * HOOK1_GATE_POLL_MS,
       "无效字节前 2 读 → 第 3 读对上 ⇒ 放行（polls=%u waited=%u ms）",
       gate.polls, gate.waited_ms);

    memset(&s, 0, sizeof(s));
    memset(s.junk, 0xCC, sizeof(s.junk));
    RC(hook1_gate_prologue(gs_read, gs_sleep, &s, 100u, &gate) == 0 &&
       gate.timed_out == 1 && gate.occupied_e9 == 0,
       "一直无效字节 ⇒ timed_out（不是 occupied）");
    RC(gate.waited_ms == 100u && s.sleep_calls == 5,
       "超时：waited=%u ms / sleep %d 次（20 ms 一轮）", gate.waited_ms, s.sleep_calls);
    RC(memcmp(gate.live, s.junk, HOOK1_PROLOGUE_LEN) == 0,
       "超时后 live 保留最后一次读到的 7 B（33 CC …）");

    /* --- 闸：等待期间别人抢位 ⇒ 立刻走 --- */
    memset(&s, 0, sizeof(s));
    memset(s.junk, 0xCC, sizeof(s.junk));
    s.e9_at = 3;
    RC(hook1_gate_prologue(gs_read, gs_sleep, &s, 8000u, &gate) == 0 &&
       gate.occupied_e9 == 1 && gate.polls == 3u,
       "轮询中别人占了位 ⇒ 立刻返回 occupied_e9（polls=%u）", gate.polls);

    /* --- trampoline：7 B 原字节 + FF 25 + imm64(resume) --- */
    {
        uint8_t tramp[HOOK1_TRAMP_LEN];
        uint64_t resume = 0x00007FF70087BF77ull;
        uint64_t got;
        RC(hook1_build_trampoline(kHook1Sig32, resume, tramp) == HOOK1_TRAMP_LEN,
           "trampoline 构建 = %d B（7 + 6 + 8）", HOOK1_TRAMP_LEN);
        RC(memcmp(tramp, kHook1Sig32, 7) == 0,
           "trampoline 前 7 B == 原版 prologue（整体搬，不撕成 3+4）");
        RC(tramp[7] == 0xFF && tramp[8] == 0x25 && tramp[9] == 0 && tramp[10] == 0 &&
           tramp[11] == 0 && tramp[12] == 0,
           "trampoline +7 = FF 25 00 00 00 00（jmp qword ptr [rip+0]）");
        memcpy(&got, tramp + 13, 8);
        RC(got == resume, "trampoline +13 = imm64(回跳) = 0x%llX（site+7，不是 site+5）",
           (unsigned long long)got);
        RC(tramp[5] != 0x90 && tramp[6] != 0x90,
           "trampoline 里没有 NOP 填充（5/6 字节仍是原指令的尾巴 58 08）");

        {   /* 5 B 形态必须被拒（不许出现"搬 5 B + 残骸"）*/
            static const uint8_t five[16] = { 0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10 };
            uint8_t out[HOOK1_TRAMP_LEN];
            RC(hook1_build_trampoline(five, resume, out) == 0,
               "首指令不是 7 B ⇒ trampoline 构建拒绝（0 字节）");
        }
    }
}

static void test_f2_copy_semantics(void)
{
    uint8_t rec[0x40];
    uint8_t before[0x40];
    uint64_t r;
    long c0, m0, g0;

    section("F2. 栈副本：原记录逐字节未变 / 副本组0=0xFF / 原函数收到的指针指向副本");

    build_world();
    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
    memcpy(before, rec, sizeof(rec));

    g_orig_calls = 0;
    g_orig_rec_ptr = NULL;
    memset(g_orig_rec_copy, 0, sizeof(g_orig_rec_copy));
    g_orig_ret = 0x00007FF700004500ull;          /* 高位脏：用来压"原值直传" */

    hook1_set_orig((void*)&fake_orig);
    set_env_combo();
    c0 = (long)hook1_counters_ref()->calls;
    m0 = (long)hook1_counters_ref()->marker_hit;
    g0 = (long)hook1_counters_ref()->group0_skipped;

    r = (uint64_t)(uintptr_t)Hook1Detour((void*)g_actor, rec);

    RC(g_orig_calls == 1, "原函数被调用 1 次（calls=%d）", g_orig_calls);
    RC(memcmp(rec, before, sizeof(rec)) == 0,
       "原记录 64 B 逐字节未被修改（0x0B 仍是 0x05）");
    RC(rec[0x0B] == 0x05, "原记录 +0x0B = 0x%02X（未被写成 0xFF）", rec[0x0B]);
    RC(g_orig_rec_ptr != NULL && g_orig_rec_ptr != (void*)rec,
       "原函数收到的指针 0x%llX != 原记录 0x%llX（是副本，不是原地改）",
       (unsigned long long)(uintptr_t)g_orig_rec_ptr,
       (unsigned long long)(uintptr_t)rec);
    RC(g_orig_rec_copy[0x0B] == 0xFF,
       "副本 +0x0B = 0xFF（组 0 整组跳过；原函数判据 cmp byte[rec+0xB],0x3F; ja）");
    RC(memcmp(g_orig_rec_copy, before, 0x0B) == 0,
       "副本 +0x00..+0x0A 与原记录逐字节相同（只动输入码一个字节）");
    RC(memcmp(g_orig_rec_copy + 0x0C, before + 0x0C, 0x40 - 0x0C) == 0,
       "副本 +0x0C..+0x3F 与原记录逐字节相同（触发码/尾填充都没被碰）");
    RC(r == g_orig_ret,
       "返回值原值直传：0x%llX == 原函数返回 0x%llX（不 mask、不造真）",
       (unsigned long long)r, (unsigned long long)g_orig_ret);
    RC((long)hook1_counters_ref()->calls - c0 == 1,
       "calls +1（%ld → %ld）", c0, (long)hook1_counters_ref()->calls);
    RC((long)hook1_counters_ref()->marker_hit - m0 == 1, "marker_hit +1（命中 0x2FD）");
    RC((long)hook1_counters_ref()->group0_skipped - g0 == 1, "group0_skipped +1");

    /* --- 对照组：非私有记录 ⇒ 原指针直通（一个字节都不拷）--- */
    {
        uint8_t plain[0x40];
        uint8_t plain_before[0x40];
        build_rec(plain, 0, g_sid_wl, 0x4321);
        ((uint16_t*)plain)[0] = 0x0012;             /* cond 不在私有区间 */
        memcpy(plain_before, plain, sizeof(plain));

        g_orig_calls = 0;
        g_orig_rec_ptr = NULL;
        r = (uint64_t)(uintptr_t)Hook1Detour((void*)g_actor, plain);
        RC(g_orig_rec_ptr == (void*)plain,
           "非私有记录 ⇒ 原函数收到**原指针**（不造副本：0x%llX）",
           (unsigned long long)(uintptr_t)g_orig_rec_ptr);
        RC(memcmp(plain, plain_before, sizeof(plain)) == 0 && plain[0x0B] == 0x05,
           "非私有记录逐字节未变（+0x0B 仍是 0x05）");
        RC(r == g_orig_ret, "非私有记录也原值直传");
        RC((long)hook1_counters_ref()->group0_skipped == g0 + 1,
           "group0_skipped 不为非私有记录增长（仍 %ld）",
           (long)hook1_counters_ref()->group0_skipped);
    }

    /* --- 类型闸：*self != actor vtbl ⇒ 直通（不造副本）--- */
    {
        uint8_t rec2[0x40];
        build_rec(rec2, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        *(void**)(g_actor + SELF_OFF_VTBL) = (void*)0x00007FF700009999ull;
        g_orig_rec_ptr = NULL;
        (void)Hook1Detour((void*)g_actor, rec2);
        RC(g_orig_rec_ptr == (void*)rec2,
           "actor 类型闸不符 ⇒ 原指针直通（别的 actor 的记录一个字节都不改）");
        *(void**)(g_actor + SELF_OFF_VTBL) = (void*)FAKE_VTBL;
    }

    {
        static const uint16_t others[] = { 0x2FE, 0x300, 0x301, 0x302, 0x303 };
        int i, ok = 1;
        for (i = 0; i < (int)(sizeof(others) / sizeof(others[0])); ++i) {
            uint8_t rr[0x40];
            build_rec(rr, others[i], g_sid_wl, 0x1234);
            g_orig_rec_ptr = NULL;
            (void)Hook1Detour((void*)g_actor, rr);
            if (g_orig_rec_ptr != (void*)rr) ok = 0;
        }
        RC(ok == 1, "marker 0x2FE/0x300/0x301/0x302/0x303 ⇒ 全部原指针直通（本轮只动 0x2FD）");
    }

    /* --- orig 未装配：绝不假装成功（返回 0，不崩）--- */
    hook1_set_orig(NULL);
    {
        uint8_t rec3[0x40];
        build_rec(rec3, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        g_orig_calls = 0;
        r = (uint64_t)(uintptr_t)Hook1Detour((void*)g_actor, rec3);
        RC(r == 0, "orig 未装配 ⇒ 返回 0（不造真、不崩）");
        RC(g_orig_calls == 0, "orig 未装配 ⇒ 假原函数一次都没被调");
    }
    hook1_set_orig((void*)&fake_orig);
}

static void test_f3_frame(void)
{
    uint32_t layout[6];
    uint8_t  rec[0x40];
    uint8_t  dead[0x20];
    uint8_t  copy[0x40];
    int      flags;
    int      i, hi_clean = 1;

    section("F3. 帧纪律：detour 帧最低 0x20 B 不放活数据（哨兵 + tramp 替身）");

    /* --- tramp 替身必须与真实 trampoline 前三条指令逐字节相同 --- */
    RC(memcmp((const void*)&hook1_test_tramp, kHook1Sig32, 11) == 0,
       "hook1_test_tramp 的机器码 == 原版 prologue 前 11 B（48 8B C4 / 48 89 58 08 / 48 89 70 10）");
    RC(((const uint8_t*)&hook1_test_tramp)[0] == 0x48 &&
       ((const uint8_t*)&hook1_test_tramp)[1] == 0x8B &&
       ((const uint8_t*)&hook1_test_tramp)[2] == 0xC4,
       "替身第一条 = 48 8B C4（mov rax,rsp）—— 它决定了写入基址");
    /* --- 汇编侧帧常量 == 头文件宏 --- */
    memset(layout, 0, sizeof(layout));
    hook1_frame_layout(layout);
    RC(layout[0] == HOOK1_FRAME_SIZE && layout[1] == HOOK1_FRAME_DEAD_OFF &&
       layout[2] == HOOK1_FRAME_SHADOW_OFF && layout[3] == HOOK1_FRAME_COPY_OFF &&
       layout[4] == HOOK1_FRAME_SELF_OFF && layout[5] == HOOK1_FRAME_REC_OFF,
       "汇编帧常量 == 头文件宏（size=0x%X dead=0x%X copy=0x%X）",
       layout[0], layout[1], layout[3]);
    RC(HOOK1_FRAME_DEAD_LEN == 0x20u && HOOK1_FRAME_COPY_OFF >= HOOK1_FRAME_DEAD_OFF + HOOK1_FRAME_DEAD_LEN,
       "死区 0x%X..0x%X 在副本区（0x%X）之下，且死区长度 = 0x%X",
       HOOK1_FRAME_DEAD_OFF, HOOK1_FRAME_DEAD_OFF + HOOK1_FRAME_DEAD_LEN - 1,
       HOOK1_FRAME_COPY_OFF, HOOK1_FRAME_DEAD_LEN);

    /* --- 探针：真跑一次（decide + tramp 替身 + 哨兵比对）--- */
    build_world();
    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
    set_env_combo();                       /* 输入位闸：L1 位在场才跳组（G1，0x40000） */
    memset(dead, 0, sizeof(dead));
    memset(copy, 0, sizeof(copy));
    flags = hook1_frame_probe((void*)g_actor, rec, dead, copy);

    RC((flags & 0x01) != 0, "死区 +0x00 被 trampoline 写（bit0=1，写入确实落在死区）");
    RC((flags & 0x02) != 0, "死区 +0x08 被写（bit1=1，第二条 mov [rax+8]… 的对称项）");
    RC((flags & 0x04) == 0, "死区 +0x10..+0x1F 一个字节都没被写（bit2=0）");
    RC((flags & 0x08) == 0, "64 B 副本区没被写穿（bit3=0 ⇒ trampoline 的写没有越出 0x20）");
    RC((flags & 0x10) != 0, "decide 返回的指针 == 副本区地址（bit4=1）");
    RC((flags & 0x20) != 0, "副本 +0x0B == 0xFF（bit5=1）");
    RC(flags == 0x33, "位图 = 0x%X（期望 0x33 = bit0|bit1|bit4|bit5：写入落在死区、其余四项全对）", flags);

    for (i = 0x10; i < 0x20; ++i) if (dead[i] != 0xA5u) hi_clean = 0;
    RC(hi_clean == 1, "死区 +0x10..+0x1F 的实际字节仍是 0xA5 哨兵（逐字节）");
    RC(dead[0] != 0xA5u && dead[8] != 0xA5u,
       "死区 +0x00/+0x08 已被 tramp 替身覆盖（0x%02X / 0x%02X）", dead[0], dead[8]);
    RC(copy[0x0B] == 0xFFu, "副本快照 +0x0B = 0xFF");
    RC(memcmp(copy, rec, 0x0B) == 0 && memcmp(copy + 0x0C, rec + 0x0C, 0x40 - 0x0C) == 0,
       "副本快照 = 原记录 64 B，仅 +0x0B 一处变异（tramp 替身没写穿它）");
    RC(rec[0x0B] == 0x05u, "探针跑完后原记录 +0x0B 仍是 0x05（原记录没被碰）");
}

static void test_f4_f6_relay(void)
{
    HMODULE  host_mod = GetModuleHandleW(NULL);
    uint64_t host     = (uint64_t)(uintptr_t)host_mod;
    uint64_t site1    = host + (uint64_t)HOOK1_SITE_RVA;      /* 0x87BF70 */
    uint64_t site3    = host + 0x7D8D60ull;                   /* 第三钩站点 */
    uint64_t site2    = host + 0x87BE70ull;                   /* 第二钩站点 */

    uint64_t far1     = site1 + 0x2BAD70000ull;
    uint64_t far2     = site2 + 0x1BAD70000ull;
    uint64_t far3     = site3 + 0x0BAD70000ull;
    K23RelayAllocator sysa = k23_relay_sys_allocator;
    K23RelayPlan p1, p2, p3;
    char why[160];
    uint8_t snap1[64];

    section("F4/F6. relay：第一钩 cave 独立 / E9 反解 == 自己的 cave / 三页互不覆盖");

    sysa.ctx = (void*)(uintptr_t)host;
    memset(&p1, 0, sizeof(p1));
    memset(&p2, 0, sizeof(p2));
    memset(&p3, 0, sizeof(p3));

    RC(k23_relay_plan(site1, far1, HOOK1_PROLOGUE_LEN, &sysa, &p1, why, sizeof(why)) == 1,
       "第一钩（cover=7 B）远距 detour ⇒ 规划成功（走中继）");
    RC(p1.mode == K23_RELAY_MODE_RELAY, "第一钩 mode = RELAY");
    RC(p1.cover_len == 7u, "第一钩覆盖长度 = %u（7 B，与 trampoline 搬走的一致）", p1.cover_len);
    RC(p1.relay_va != 0ull && p1.relay_va % 0x1000ull == 0ull,
       "第一钩 cave = 0x%llX（整页对齐）", (unsigned long long)p1.relay_va);
    RC((uint8_t*)p1.relay_va != NULL &&
       ((const uint8_t*)(uintptr_t)p1.relay_va)[0] == 0xFF &&
       ((const uint8_t*)(uintptr_t)p1.relay_va)[1] == 0x25,
       "cave 页首 = FF 25（jmp qword ptr [rip+0]）");
    {
        uint64_t tgt = 0;
        memcpy(&tgt, (const void*)(uintptr_t)(p1.relay_va + 6), 8);
        RC(tgt == far1, "cave +6 的 imm64 = 0x%llX == 第一钩 detour",
           (unsigned long long)tgt);
    }
    RC(hook1_decode_e9_target(p1.site_patch, site1) == p1.relay_va,
       "第一钩站点 E9 反解 == 自己的 cave（0x%llX）",
       (unsigned long long)hook1_decode_e9_target(p1.site_patch, site1));
    RC(k23_rel32_decode(p1.site_patch, site1) == p1.relay_va,
       "用 k23_rel32_decode 复核同一结果（两套实现不打架）");
    RC(p1.site_patch[5] == 0x90u && p1.site_patch[6] == 0x90u,
       "站点 7 B 形态：E9 + rel32 + 2×NOP（不留残骸）");

    /* 前两页的快照（F6 的"写完第三个后前两页未变"要用） */
    memcpy(snap1, (const void*)(uintptr_t)p1.relay_va, sizeof(snap1));

    RC(k23_relay_plan(site3, far3, 7u, &sysa, &p3, why, sizeof(why)) == 1 &&
       p3.mode == K23_RELAY_MODE_RELAY, "第三钩页规划成功");
    RC(p3.relay_va != p1.relay_va,
       "第三钩 cave (0x%llX) != 第一钩 cave (0x%llX) —— 各占一页",
       (unsigned long long)p3.relay_va, (unsigned long long)p1.relay_va);

    RC(k23_relay_plan(site2, far2, 5u, &sysa, &p2, why, sizeof(why)) == 1 &&
       p2.mode == K23_RELAY_MODE_RELAY, "第二钩页规划成功（cover=5 B）");
    RC(p2.relay_va != p1.relay_va && p2.relay_va != p3.relay_va,
       "第二钩 cave (0x%llX) 与另两页都不同", (unsigned long long)p2.relay_va);

    /* --- F6：三页互不覆盖 --- */
    RC(memcmp((const void*)(uintptr_t)p1.relay_va, snap1, sizeof(snap1)) == 0,
       "写完第三个 cave 后，第一页前 64 B 逐字节未变");
    {
        uint64_t t1 = 0, t2 = 0, t3 = 0;
        memcpy(&t1, (const void*)(uintptr_t)(p1.relay_va + 6), 8);
        memcpy(&t2, (const void*)(uintptr_t)(p2.relay_va + 6), 8);
        memcpy(&t3, (const void*)(uintptr_t)(p3.relay_va + 6), 8);
        RC(t1 == far1 && t2 == far2 && t3 == far3,
           "三页各自的 imm64 仍指向自己的 detour（0x%llX / 0x%llX / 0x%llX）",
           (unsigned long long)t1, (unsigned long long)t2, (unsigned long long)t3);
    }
    RC(hook1_decode_e9_target(p2.site_patch, site2) == p2.relay_va &&
       hook1_decode_e9_target(p3.site_patch, site3) == p3.relay_va,
       "第二/三钩的 E9 反解也各自回到自己的 cave（没有搭错页）");

    /* --- 反向：直跳够得着时不该分配 cave（快路径不退化）--- */
    {
        K23RelayPlan nearp;
        uint64_t near_target = site1 + 0x10000ull;
        memset(&nearp, 0, sizeof(nearp));
        RC(k23_relay_plan(site1, near_target, 7u, &sysa, &nearp, why, sizeof(why)) == 1 &&
           nearp.mode == K23_RELAY_MODE_DIRECT && nearp.relay_va == 0ull,
           "detour 在 ±2 GB 内 ⇒ DIRECT，不分配 cave（第一钩同样保留快路径）");
        RC(nearp.site_va == site1 && nearp.detour_va == near_target,
           "规划件回填 site_va/detour_va（resume 由 hook1_plan_prologue 单独算，两件事不混）");
    }

    /* --- 负向：分配器失败 ⇒ 拒绝，且 site_patch 一个字节都没动 --- */
    {
        K23RelayPlan failp;
        K23RelayAllocator dead;
        uint8_t before[16];
        memset(&failp, 0, sizeof(failp));
        memset(&dead, 0, sizeof(dead));     /* alloc == NULL ⇒ 等价"拿不到 cave" */
        memset(before, 0x77, sizeof(before));
        RC(k23_relay_plan(site1, far1, 7u, &dead, &failp, why, sizeof(why)) == 0 &&
           failp.mode == 0 && failp.relay_va == 0ull,
           "没有可用 cave ⇒ 拒绝（mode/relay 未回填，0 字节写入）");
    }
}

static uint8_t g_old_pair_marker;
static void* m_tls_get(uint32_t block)
{

    if (block == HOOK2_TLS_D008) return (void*)&g_old_pair_marker;
    return NULL;
}

static int g_d008_sets = 0;
static void m_tls_set(uint32_t block, void* value)
{
    if (block == HOOK2_TLS_D008 && value != (void*)&g_old_pair_marker) g_d008_sets++;
}

static uint32_t m_vt1d0(void* self)      { (void)self; return 0x498u; }
static uint32_t m_798930(uint32_t id)    { (void)id; return 3u; }
static uint8_t  m_a24660(void* mgr, uint16_t sid) { (void)mgr; (void)sid; return 1u; }
static uint16_t m_h4700(const Hook2Env* e, void* s, uint32_t col)
{ (void)e; (void)s; (void)col; return 0u; }
static int      g_k2_orig_calls = 0;
static uint64_t m_k2_orig(void* self, void* rec) { (void)self; (void)rec; g_k2_orig_calls++; return 1ull; }
static void     m_noop_log(const char* m) { (void)m; }

/* 第二钩的注入件（F5 的后半段：marker-hit / tls-write） */
static uint8_t g_d018_blk[0x20];
static void*   m_alloc(size_t n) { return (n <= sizeof(g_d018_blk)) ? (void*)g_d018_blk : NULL; }

static int  g_ms_count = 0;
static char g_ms_text[200];
static void m_ms_log(const char* msg)
{
    g_ms_count++;
    if (g_ms_count == 1 && msg != NULL) {
        size_t n = strlen(msg);
        if (n > sizeof(g_ms_text) - 1) n = sizeof(g_ms_text) - 1;
        memcpy(g_ms_text, msg, n);
        g_ms_text[n] = 0;
    }
}

static void test_f5_counters(void)
{
    char line[220];

    section("F5. 计数器：calls 精确 / marker-hit 只在命中时增 / tls-write == 写 d008 次数");

    /* ---- 纯函数：两行的原文必须逐字节等于预期（日志措辞也是被压过的东西）---- */
    {
        Hook1Counters c;
        memset(&c, 0, sizeof(c));
        c.calls = 1000; c.marker_hit = 9; c.group0_skipped = 7; c.type_reject = 1;
        c.act_reject = 3;
        RC(hook1_snapshot_line(line, sizeof(line), &c) > 0 &&
           strcmp(line, "K1: SNAPSHOT first 1000 calls: calls=1000 marker-hit=9 "
                        "group0-skipped=7 type-reject=1 act-reject=3") == 0,
           "K1 快照行原文 = \"%s\"", line);
        RC(hook1_summary_field(line, sizeof(line), &c) > 0 &&
           strcmp(line, "hook1 calls=1000 marker-hit=9 group0-skipped=7 type-reject=1 "
                        "act-reject=3") == 0,
           "K1 汇总片段原文 = \"%s\"", line);
        RC(hook1_snapshot_line(line, 8, &c) == 0, "缓冲太小 ⇒ 返回 0（不写半行）");
    }

    /* ---- 里程碑只写一次：999 → 1000 写一行，1001 不再写 ---- */
    {
        Hook1Counters lc;
        Hook1Env      env;
        uint8_t       copy[0x40];
        uint8_t       rec[0x40];

        build_world();
        build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        memset(&lc, 0, sizeof(lc));
        lc.calls = HOOK1_MILESTONE_CALLS - 1;              /* 999 */
        memset(&env, 0, sizeof(env));
        env.actor_vtbl = FAKE_VTBL;
        env.log        = m_ms_log;
        env.act_read   = act_read;                 /* G1：跳组要"L1 位在场"这张票 */
        g_act_now = HOOK1_ACT_O_COMBO_HOLD;        /* L1+○ 长按：含 0x40000 ⇒ 跳组 */
        g_act_ok  = 1;
        hook1_skip_group0_set(1);                  /* 总闸开：本用例压的是跳组路径 */
        g_ms_count = 0;
        g_ms_text[0] = 0;

        (void)hook1_core(&env, &lc, g_actor, rec, copy);    /* calls -> 1000 */
        RC(g_ms_count == 1 &&
           strcmp(g_ms_text, "K1: SNAPSHOT first 1000 calls: calls=1000 marker-hit=1 "
                             "group0-skipped=1 type-reject=0 act-reject=0") == 0,
           "第 1000 次调用写一行快照：\"%s\"", g_ms_text);
        (void)hook1_core(&env, &lc, g_actor, rec, copy);    /* calls -> 1001 */
        RC(g_ms_count == 1, "第 1001 次调用不再写（仍 %d 行）", g_ms_count);
        RC((long)lc.calls == 1001 && (long)lc.marker_hit == 2 &&
           (long)lc.group0_skipped == 2 && (long)lc.act_reject == 0,
           "局部计数 calls=%ld marker-hit=%ld group0-skipped=%ld act-reject=%ld",
           (long)lc.calls, (long)lc.marker_hit, (long)lc.group0_skipped, (long)lc.act_reject);
    }

    /* ---- 第一钩：N 次私有记录 ⇒ 三个计数都精确 +N；非 marker 只增 calls ---- */
    {
        uint8_t rec[0x40];
        uint8_t plain[0x40];
        long    c0, m0, g0;
        int     i;

        build_world();
        build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        hook1_set_orig((void*)&fake_orig);
        set_env_combo();                           /* G1：L1 位在场才跳组 */

        c0 = (long)hook1_counters_ref()->calls;
        m0 = (long)hook1_counters_ref()->marker_hit;
        g0 = (long)hook1_counters_ref()->group0_skipped;
        for (i = 0; i < 7; ++i) (void)Hook1Detour((void*)g_actor, rec);
        RC((long)hook1_counters_ref()->calls - c0 == 7,
           "调 7 次 ⇒ calls 精确 +7（%ld -> %ld）",
           c0, (long)hook1_counters_ref()->calls);
        RC((long)hook1_counters_ref()->marker_hit - m0 == 7, "marker_hit 精确 +7");
        RC((long)hook1_counters_ref()->group0_skipped - g0 == 7, "group0_skipped 精确 +7");

        build_rec(plain, 0, g_sid_wl, 0x4321);
        ((uint16_t*)plain)[0] = 0x0012;
        c0 = (long)hook1_counters_ref()->calls;
        m0 = (long)hook1_counters_ref()->marker_hit;
        g0 = (long)hook1_counters_ref()->group0_skipped;
        for (i = 0; i < 5; ++i) (void)Hook1Detour((void*)g_actor, plain);
        RC((long)hook1_counters_ref()->calls - c0 == 5, "非 marker 记录：calls +5");
        RC((long)hook1_counters_ref()->marker_hit == m0,
           "marker_hit 不动（仍 %ld）—— 只有命中私有区间才增", m0);
        RC((long)hook1_counters_ref()->group0_skipped == g0,
           "group0_skipped 不动（仍 %ld）", g0);
    }

    /* ---- 第二钩：marker-hit 与 tls-write（真跑 hook2_core）---- */
    {
        static __declspec(align(16)) uint8_t rec2[0x40];
        Hook2Env      env;
        Hook2Counters cnt;
        int           i;

        build_world();
        set_cell(3, 1, SLOT_COL10, g_sid_wl);      /* (w=3,s=1) 第 10 列 = 白名单技能 */

        memset(&env, 0, sizeof(env));
        env.actor_vtbl   = FAKE_VTBL;
        env.skill_mgr    = (void*)(uintptr_t)0x5A5A0000ull;
        env.wl_bits      = hook2_wl_bits;
        env.vt_1d0       = m_vt1d0;
        env.fn_798930    = m_798930;
        env.fn_a24660    = m_a24660;
        env.fn_h4700     = m_h4700;
        env.tls_get      = m_tls_get;
        env.tls_set      = m_tls_set;
        env.alloc        = m_alloc;
        env.call_orig    = m_k2_orig;
        env.log_once     = m_noop_log;
        env.on_milestone = NULL;

        build_rec(rec2, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        memset(&cnt, 0, sizeof(cnt));
        g_d008_sets = 0;
        g_k2_orig_calls = 0;
        for (i = 0; i < 9; ++i) (void)hook2_core(&env, g_actor, rec2, &cnt);

        RC((long)cnt.calls == 9, "第二钩 calls = %ld（调 9 次）", (long)cnt.calls);
        RC((long)cnt.marker_hit == 9,
           "第二钩 marker_hit = %ld（9 次都命中 0x2FD）", (long)cnt.marker_hit);
        RC((long)cnt.tls_write == 9 && g_d008_sets == 9,
           "tls-write = %ld == 实际写 d008 次数 %d（一一对应）",
           (long)cnt.tls_write, g_d008_sets);
        RC((long)cnt.tls_write == (long)cnt.calls,
           "私有路径上每次调用都写一次 d008（tls-write == calls == %ld）",
           (long)cnt.calls);
        RC(hook2_summary_field(line, sizeof(line), &cnt) > 0 &&
           strcmp(line, "hook2 calls=9 marker-hit=9 tls-write=9 orig=9") == 0,
           "K2 汇总片段原文 = \"%s\"", line);

        {
            static __declspec(align(16)) uint8_t plain2[0x40];
            Hook2Counters c2;
            build_rec(plain2, 0, g_sid_wl, 0x1234);
            ((uint16_t*)plain2)[0] = 0x0012;
            *(uint32_t*)(plain2 + 0x2C) = 0x0000F000u;   /* 不在白名单里 */
            memset(&c2, 0, sizeof(c2));
            g_d008_sets = 0;
            (void)hook2_core(&env, g_actor, plain2, &c2);
            RC((long)c2.marker_hit == 0, "第二钩：非 marker 记录 marker_hit = %ld",
               (long)c2.marker_hit);
            RC((long)c2.tls_write == 0 && g_d008_sets == 0,
               "第二钩：白名单拒 ⇒ 一次 d008 都没写（tls-write=%ld）",
               (long)c2.tls_write);
        }
    }

    /* ---- 两个汇总片段拼起来就是卸载那一行（顺序固定）---- */
    {
        char a[128];
        char b[128];
        char both[300];
        char* p = both;
        const char* q;
        Hook2Counters c2;
        memset(&c2, 0, sizeof(c2));
        (void)hook1_summary_field(a, sizeof(a), hook1_counters_ref());
        (void)hook2_summary_field(b, sizeof(b), &c2);
        for (q = a; *q; ++q) *p++ = *q;
        *p++ = ' ';
        *p++ = '|';
        *p++ = ' ';
        for (q = b; *q; ++q) *p++ = *q;
        *p = 0;
        RC(strncmp(both, "hook1 calls=", 12) == 0 && strstr(both, " | hook2 calls=") != NULL,
           "汇总行拼接形态 = \"%s\"", both);
    }
}

static void g1_case(const char* what, uint32_t act, int ok, int skip_on, int expect_skip)
{
    uint8_t rec[0x40];
    uint8_t before[0x40];
    long    g0, a0;

    build_world();
    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
    memcpy(before, rec, sizeof(rec));
    set_env_act(act, ok);
    hook1_skip_group0_set(skip_on);
    hook1_set_orig((void*)&fake_orig);
    g_orig_calls   = 0;
    g_orig_rec_ptr = NULL;
    memset(g_orig_rec_copy, 0, sizeof(g_orig_rec_copy));
    g0 = (long)hook1_counters_ref()->group0_skipped;
    a0 = (long)hook1_counters_ref()->act_reject;

    (void)Hook1Detour((void*)g_actor, rec);

    RC(memcmp(rec, before, sizeof(rec)) == 0, "%s：原记录 64 B 逐字节未被修改", what);
    if (expect_skip) {
        RC(g_orig_rec_ptr != NULL && g_orig_rec_ptr != (void*)rec &&
           g_orig_rec_copy[0x0B] == 0xFFu,
           "%s ⇒ 跳组：原函数收到的是副本，副本 +0x0B = 0xFF", what);
        RC((long)hook1_counters_ref()->group0_skipped - g0 == 1 &&
           (long)hook1_counters_ref()->act_reject - a0 == 0,
           "%s ⇒ group0-skipped +1 / act-reject 不动", what);
    } else {
        RC(g_orig_rec_ptr == (void*)rec,
           "%s ⇒ 不跳组：原函数收到**原指针**（没造副本、没改字节）", what);
        RC((long)hook1_counters_ref()->group0_skipped - g0 == 0 &&
           (long)hook1_counters_ref()->act_reject - a0 == 1,
           "%s ⇒ group0-skipped 不动 / act-reject +1", what);
    }
}

static void test_g1_input_gate(void)
{
    section("G1. group0-skip 总闸（默认关 ⇒ 恒不跳组）+ 开关开时的输入位判据");

    /* (a0) 常量语义：新判据位 = 0x40000；旧常量必须保留且标 DEPRECATED（值不变） */
    RC(HOOK1_ACT_L1_HELD == 0x00040000u, "判据常量 HOOK1_ACT_L1_HELD = 0x00040000（L1 位）");
    RC(HOOK1_ACT_O_COMBO_DEPRECATED == 0x00200000u,
       "旧常量以 *_DEPRECATED 保留、值不变（0x00200000），其他引用处不会编译失败");
    RC(HOOK1_ACT_O_COMBO == HOOK1_ACT_O_COMBO_DEPRECATED,
       "兼容别名 HOOK1_ACT_O_COMBO 指向 DEPRECATED 常量（只许出现在断言/日志里）");

    {
        char st[96];

        RC(strcmp(HOOK1_SKIP_GROUP0_ENV, "NIOH2_K23_SKIP_GROUP0") == 0,
           "开关的环境变量名 = NIOH2_K23_SKIP_GROUP0");
        RC(hook1_skip_group0_parse(NULL) == 0, "解析 NULL ⇒ 0（未设置 = 关）");
        RC(hook1_skip_group0_parse("") == 0, "解析空串 ⇒ 0");
        RC(hook1_skip_group0_parse("0") == 0, "解析 \"0\" ⇒ 0（关）");
        RC(hook1_skip_group0_parse("1") == 1, "解析 \"1\" ⇒ 1（开）");
        RC(hook1_skip_group0_parse("ON") == 1 && hook1_skip_group0_parse("True") == 1 &&
           hook1_skip_group0_parse("yes") == 1,
           "解析 ON/True/yes ⇒ 1（大小写不敏感）");
        RC(hook1_skip_group0_parse("2") == 0 && hook1_skip_group0_parse("off") == 0 &&
           hook1_skip_group0_parse("skip") == 0,
           "解析其他任何值 ⇒ 0（安全侧 = 不改记录）");

        SetEnvironmentVariableA(HOOK1_SKIP_GROUP0_ENV, NULL);
        (void)hook1_skip_group0_reload_env();
        RC(hook1_skip_group0_get() == 0,
           "未设 %s ⇒ 总闸 = 0（OFF = 新默认）", HOOK1_SKIP_GROUP0_ENV);
        RC(hook1_act_allows_skip(0x00240000u) == 0,
           "默认（未设环境变量）：act=0x00240000（L1+○ 长按）⇒ 恒 0（不跳组 = 一直通）");
        RC(hook1_act_allows_skip(0x00200000u) == 0,
           "默认：act=0x00200000（裸 ○ / L1+○ 短按）⇒ 0");
        RC(hook1_act_allows_skip(0xFFFFFFFFu) == 0,
           "默认：全 1 的 act 也 ⇒ 0（总闸优先于判据位，关就是关）");

        SetEnvironmentVariableA(HOOK1_SKIP_GROUP0_ENV, "1");
        (void)hook1_skip_group0_reload_env();
        RC(hook1_skip_group0_get() == 1,
           "设 %s=1 ⇒ 总闸 = 1（ON = 旧行为）", HOOK1_SKIP_GROUP0_ENV);
        RC(hook1_act_allows_skip(0x00240000u) == 1,
           "设 =1：act=0x00240000 ⇒ 1（旧行为，按旧表）");
        RC(hook1_act_allows_skip(0x00200000u) == 0,
           "设 =1：act=0x00200000 ⇒ 0（旧表也不吃它）");

        /* 还原到默认，后面的用例显式置位 */
        SetEnvironmentVariableA(HOOK1_SKIP_GROUP0_ENV, NULL);
        (void)hook1_skip_group0_reload_env();
        hook1_skip_group0_set(0);
        RC(hook1_skip_group0_get() == 0, "还原：总闸回到默认 OFF（后续用例显式置位）");

        RC(hook1_skip_group0_state_text(st, (unsigned)sizeof(st)) > 0 &&
           strstr(st, "group0-skip=OFF") != NULL,
           "关：状态文本 = \"%s\"", st);
        hook1_skip_group0_set(1);
        RC(hook1_skip_group0_state_text(st, (unsigned)sizeof(st)) > 0 &&
           strstr(st, "group0-skip=ON") != NULL,
           "开：状态文本 = \"%s\"", st);
        hook1_skip_group0_set(0);
        RC(hook1_skip_group0_state_text(st, 6) == 0 || strstr(st, "group0-skip=") == NULL,
           "缓冲太短 ⇒ 不写半行状态文本");
    }

    hook1_skip_group0_set(1);
    RC(hook1_act_allows_skip(0x00200000u) == 0,
       "act=0x00200000（裸按 ○ + L1+○ **短按** 的共同实测值）⇒ 不允许跳组");
    RC(hook1_act_allows_skip(0x00240000u) == 1,
       "act=0x00240000（L1+○ **长按** / 推摇杆 实测值）⇒ 允许跳组（总闸开时）");
    RC(hook1_act_allows_skip(0x00040000u) == 1,
       "act=0x00040000（L1 单独）⇒ 允许跳组（组 1 不成立，见 (b2) 的副本字节断言）");
    RC(hook1_act_allows_skip(0x00280000u) == 0, "act=0x00280000（残心 + ○ 实测值）⇒ 不允许跳组");
    RC(hook1_act_allows_skip(0x00080000u) == 0, "act=0x00080000（○ 按下沿 实测值）⇒ 不允许跳组");
    RC(hook1_act_allows_skip(0x00000000u) == 0, "act=0 ⇒ 不跳组");
    RC(hook1_act_allows_skip(0x00100000u) == 0, "act=0x00100000（△ 单独）⇒ 不跳组");

    /* (a2) 总闸**关**：同一张表整表塌成 0（判据位在不在都不跳） */
    hook1_skip_group0_set(0);
    RC(hook1_act_allows_skip(0x00200000u) == 0 && hook1_act_allows_skip(0x00240000u) == 0 &&
       hook1_act_allows_skip(0x00040000u) == 0 && hook1_act_allows_skip(0x00280000u) == 0 &&
       hook1_act_allows_skip(0x00080000u) == 0 && hook1_act_allows_skip(0x00000000u) == 0 &&
       hook1_act_allows_skip(0x00100000u) == 0,
       "总闸关：上表七种 act 全部 ⇒ 0（恒不跳组 = 记录原样直通）");
    hook1_skip_group0_set(1);

    /* (a1) 实测表自洽：把表里的采样值按新判据位复算一遍（防止有人拿错位当门槛） */
    RC((0x00200000u & HOOK1_ACT_L1_HELD) == 0u, "表自洽：裸 ○ 0x200000 不含 L1 位");
    RC((0x00240000u & HOOK1_ACT_L1_HELD) != 0u, "表自洽：L1+○ 长按 0x240000 含 L1 位");
    RC((0x00240000u == (HOOK1_ACT_O_COMBO_DEPRECATED | HOOK1_ACT_L1_HELD)),
       "表自洽：L1+○ 长按 = 裸○ | L1（多出来的那一位就是判据）");
    RC((0x00280000u & HOOK1_ACT_L1_HELD) == 0u, "表自洽：残心+○ 0x280000 不含 L1 位");

    /* (b) 行为：七种输入走一遍真 detour（总闸**开**；每种 3 条断言：记录未改 / 跳组或直通 / 计数） */
    g1_case("act=0x200000（裸按 ○ / L1+○ 短按）", 0x00200000u, 1, 1, 0);
    g1_case("act=0x240000（L1+○ 长按，总闸开）", 0x00240000u, 1, 1, 1);
    g1_case("act=0x280000（残心 + ○）",          0x00280000u, 1, 1, 0);
    g1_case("act=0x080000（○ 按下沿）",          0x00080000u, 1, 1, 0);
    g1_case("act=0x000000（无输入位）",          0x00000000u, 1, 1, 0);
    g1_case("读不到输入（inputMgr 空/页不可读）", 0x00240000u, 0, 1, 0);

    g1_case("act=0x240000（L1+○ 长按，总闸关）", 0x00240000u, 1, 0, 0);
    g1_case("act=0x040000（L1 单独，总闸关）",   0x00040000u, 1, 0, 0);

    {
        uint8_t rec[0x40];
        uint8_t before[0x40];
        int     i, diff = 0, diff_off = -1;

        build_world();
        build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
        memcpy(before, rec, sizeof(rec));
        set_env_act(0x00040000u, 1);
        hook1_skip_group0_set(1);              /* 总闸开：本节压的是"跳组只差 1 B" */
        hook1_set_orig((void*)&fake_orig);
        g_orig_calls   = 0;
        g_orig_rec_ptr = NULL;
        memset(g_orig_rec_copy, 0, sizeof(g_orig_rec_copy));

        (void)Hook1Detour((void*)g_actor, rec);

        RC(g_orig_rec_ptr != NULL && g_orig_rec_ptr != (void*)rec &&
           g_orig_rec_copy[0x0B] == 0xFFu,
           "act=0x40000（L1 单独）⇒ 跳组：原函数收到副本，副本 +0x0B = 0xFF");
        for (i = 0; i < 0x40; ++i)
            if (g_orig_rec_copy[i] != before[i]) { diff++; diff_off = i; }
        RC(diff == 1 && diff_off == 0x0B,
           "act=0x40000（L1 单独）⇒ 副本与记录只差 1 B（+0x%X）：组 1 输入码逐字节原样 ⇒ "
           "○+点击 不成立、不产生动作（跳组收口在上层组 1 判据）", diff_off);
        RC(memcmp(rec, before, sizeof(rec)) == 0,
           "act=0x40000（L1 单独）：原记录 64 B 仍逐字节未改");
    }

    /* (c) 数据源：RVA / 步长 / 偏移 / 判空 / SEH —— 真读法自己压一遍 */
    {
        uint32_t a = 0xDEADBEEFu;

        RC(hook1_read_input_act(0u, 0u, &a) == 0 && a == 0u,
           "game_base = 0 ⇒ 读不到（*out_act 归零，绝不留脏值）");

        a = 0xDEADBEEFu;
        RC(hook1_read_input_act((uintptr_t)0x0001000000000000ull, 0u, &a) == 0,
           "基址不可读 ⇒ SEH 收敛成'读不到'（不崩、不上抛）");

        RC(hook1_read_input_act(0u, 0u, NULL) == 0, "out_act = NULL ⇒ 返回 0（不写空指针）");

        /* 造一个"假模块"：base + 0x229B900 处放 inputMgr；mgr + player*0x1D0 + 0x34 放 act */
        {
            size_t   span = (size_t)HOOK1_INPUT_MGR_RVA + 0x4000u;
            uint8_t* fake = (uint8_t*)VirtualAlloc(NULL, span, MEM_COMMIT | MEM_RESERVE,
                                                   PAGE_READWRITE);
            if (fake == NULL) {
                RC(0, "VirtualAlloc(假模块 %zu B) 失败，数据源测试无法进行", span);
            } else {
                uint8_t* mgr = fake + 0x2000;
                *(void**)(fake + HOOK1_INPUT_MGR_RVA) = mgr;
                *(uint32_t*)(mgr + 0u * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET) = 0x00240000u;
                *(uint32_t*)(mgr + 1u * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET) = 0x00080000u;

                a = 0;
                RC(hook1_read_input_act((uintptr_t)fake, 0u, &a) == 1 && a == 0x00240000u,
                   "真读：*(base+0x229B900) 取 inputMgr，player*0x1D0+0x34 读到 0x%X", a);
                a = 0;
                RC(hook1_read_input_act((uintptr_t)fake, 1u, &a) == 1 && a == 0x00080000u,
                   "player 步长 0x1D0 生效（player=1 读到另一段的 0x%X）", a);

                /* 端到端：真读法 + 判据 ⇒ 裸按 ○ 不跳组，L1+○ 跳组，L1 单独跳组 */
                {
                    Hook1Env env;
                    uint8_t  rec[0x40];
                    memset(&env, 0, sizeof(env));
                    env.actor_vtbl = FAKE_VTBL;
                    env.game_base  = (uintptr_t)fake;   /* act_read = NULL ⇒ 走真读法 */
                    env.player     = 0u;
                    hook1_set_env(&env);
                    hook1_set_orig((void*)&fake_orig);
                    hook1_skip_group0_set(1);      /* 总闸开：本节压"真读法 + 判据" */
                    build_world();
                    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);

                    g_orig_rec_ptr = NULL;
                    (void)Hook1Detour((void*)g_actor, rec);      /* act=0x240000 ⇒ 跳组 */
                    RC(g_orig_rec_ptr != NULL && g_orig_rec_ptr != (void*)rec,
                       "端到端（总闸开）：真读法读到 0x240000（L1+○ 长按）⇒ 跳组（收到副本）");

                    hook1_skip_group0_set(0);
                    g_orig_rec_ptr = NULL;
                    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
                    (void)Hook1Detour((void*)g_actor, rec);
                    RC(g_orig_rec_ptr == (void*)rec,
                       "端到端（总闸关）：真读法读到 0x240000 也 ⇒ 不跳组（原指针直通）");
                    hook1_skip_group0_set(1);

                    *(uint32_t*)(mgr + 0u * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET) = 0x00200000u;
                    g_orig_rec_ptr = NULL;
                    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
                    (void)Hook1Detour((void*)g_actor, rec);      /* act=0x200000 ⇒ 不跳组 */
                    RC(g_orig_rec_ptr == (void*)rec,
                       "端到端：真读法读到 0x200000（裸按 ○）⇒ 不跳组（收到原指针）");

                    *(uint32_t*)(mgr + 0u * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET) = 0x00280000u;
                    g_orig_rec_ptr = NULL;
                    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
                    (void)Hook1Detour((void*)g_actor, rec);      /* act=0x280000 ⇒ 不跳组 */
                    RC(g_orig_rec_ptr == (void*)rec,
                       "端到端：真读法读到 0x280000（残心+○）⇒ 不跳组（收到原指针）");

                    *(uint32_t*)(mgr + 0u * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET) = 0x00040000u;
                    g_orig_rec_ptr = NULL;
                    build_rec(rec, HOOK2_MARKER_LB_B, g_sid_wl, 0x1234);
                    (void)Hook1Detour((void*)g_actor, rec);      /* act=0x40000 ⇒ 跳组 */
                    RC(g_orig_rec_ptr != NULL && g_orig_rec_ptr != (void*)rec,
                       "端到端：真读法读到 0x40000（L1 单独）⇒ 跳组（收到副本，组 1 不成立）");
                }

                *(void**)(fake + HOOK1_INPUT_MGR_RVA) = NULL;
                a = 0xDEADBEEFu;
                RC(hook1_read_input_act((uintptr_t)fake, 0u, &a) == 0 && a == 0u,
                   "inputMgr == NULL ⇒ 读不到（= 不跳组的安全侧）");

                VirtualFree(fake, 0, MEM_RELEASE);
            }
        }
    }
    /* 收尾：总闸回到默认（关），后面的段 / 下一次 suite 都从出厂状态起跑 */
    hook1_skip_group0_set(0);
    RC(hook1_skip_group0_get() == 0 && hook1_act_allows_skip(0x00240000u) == 0,
       "收尾：总闸复位到默认 OFF（0x00240000 仍恒 0）");

    printf("   判据 = (act & 0x%X) != 0 （L1 held）AND 总闸 %s=1；旧判据 0x%X 已 DEPRECATED；"
           "数据源 = *(base+0x%X) → mgr + player*0x%X + 0x%X\n",
           HOOK1_ACT_L1_HELD, HOOK1_SKIP_GROUP0_ENV, HOOK1_ACT_O_COMBO_DEPRECATED,
           HOOK1_INPUT_MGR_RVA, HOOK1_PLAYER_STRIDE, HOOK1_ACT_OFFSET);
}

int hook1_suite_main(void)
{
    printf("\n============================================================================\n");
    printf(" K1. 第一钩 0x87BF70 —— 7 B prologue / 栈副本 group0-skip / 帧纪律 / cave / 计数\n");
    printf("============================================================================\n");

    test_f1_prologue();
    test_f2_copy_semantics();
    test_f3_frame();
    test_f4_f6_relay();
    test_f5_counters();
    test_g1_input_gate();

    printf("\n--- K1 段结果：PASS %d / FAIL %d / 共 %d ---\n", g_pass, g_fail, g_total);
    return (g_fail == 0) ? 0 : 1;
}

int hook1_suite_pass(void)  { return g_pass; }
int hook1_suite_fail(void)  { return g_fail; }
int hook1_suite_total(void) { return g_total; }
