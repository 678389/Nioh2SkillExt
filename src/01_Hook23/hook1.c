/* K1 在调用原输入判定前校验角色与私有标记。只有命中规则时才使用调用帧内的记录副本。 */
#include <windows.h>
#include <string.h>

#include "hook1.h"
#include "k23_diag.h"

const uint8_t kHook1Sig32[HOOK1_SIG_LEN] = {
    0x48, 0x8B, 0xC4,
    0x48, 0x89, 0x58, 0x08,
    0x48, 0x89, 0x70, 0x10,
    0x57,
    0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00,
    0x44, 0x0F, 0x29, 0x40, 0xC8,
    0x48, 0x8B, 0xDA,
    0xF3, 0x44, 0x0F, 0x10, 0x05
};

int hook1_prologue_insn_len(const uint8_t* p)
{
    if (p == NULL) return 0;

    /* 第 1 条：48 8B C4 = mov rax,rsp（REX.W + 8B /r，modrm C4 = mod11 reg=rax rm=rsp）*/
    if (p[0] != HOOK1_INS0_0 || p[1] != HOOK1_INS0_1 || p[2] != HOOK1_INS0_2) return 0;

    if (p[3] != HOOK1_INS1_0 || p[4] != HOOK1_INS1_1 || p[5] != HOOK1_INS1_2 ||
        p[6] != HOOK1_INS1_3) return 0;

    /* 边界证据：+7 必须是下一条指令的开头（48 89 70 10 = mov [rax+0x10],rsi）。
     * 少了这条，"7" 只是个数；有了它，"7 落在指令边界上"是被字节证明的。 */
    if (p[7] != HOOK1_INS2_0 || p[8] != HOOK1_INS2_1 ||
        p[9] != HOOK1_INS2_2 || p[10] != HOOK1_INS2_3) return 0;

    return (int)HOOK1_PROLOGUE_LEN;
}

int hook1_prologue_matches(const uint8_t* live)
{
    return (live != NULL) &&
           (memcmp(live, kHook1Sig32, HOOK1_PROLOGUE_LEN) == 0);
}

int hook1_gate_prologue(Hook1GateReadFn read, Hook1GateSleepFn sleeper, void* ctx,
                        uint32_t timeout_ms, Hook1PrologueGate* out)
{
    if (read == NULL || sleeper == NULL || out == NULL) return 0;

    memset(out, 0, sizeof(*out));

    /* 第 1 次读：既是 E9 判据的取样，也是"本来就好"的快路径 */
    read(ctx, out->live);
    out->polls = 1;
    if (out->live[0] == 0xE9u) {
        out->occupied_e9 = 1;
        return 0;
    }
    if (hook1_prologue_matches(out->live)) {
        out->matched = 1;
        return 1;
    }

    while (out->waited_ms < timeout_ms) {
        sleeper(ctx, HOOK1_GATE_POLL_MS);
        out->waited_ms += HOOK1_GATE_POLL_MS;
        read(ctx, out->live);
        out->polls++;
        if (out->live[0] == 0xE9u) {     /* 等待期间别人抢了位：立刻走，不硬耗 */
            out->occupied_e9 = 1;
            return 0;
        }
        if (hook1_prologue_matches(out->live)) {
            out->matched = 1;
            return 1;
        }
    }

    out->timed_out = 1;                  /* 现场保持 out->live，供日志复述 */
    return 0;
}

static uint64_t hook1_make_e9(uint8_t dst[HOOK1_PROLOGUE_LEN],
                              uint64_t from_va, uint64_t to_va)
{
    /* E9 rel32 的位移基准 = 下一条指令 = from + 5 */
    int32_t rel = (int32_t)((int64_t)to_va - (int64_t)(from_va + 5u));
    dst[0] = 0xE9u;
    memcpy(dst + 1, &rel, 4);
    return (uint64_t)((int64_t)from_va + 5 + (int64_t)rel);
}

uint64_t hook1_decode_e9_target(const uint8_t* patch, uint64_t patch_va)
{
    int32_t rel;
    if (patch == NULL || patch[0] != 0xE9u) return 0;
    memcpy(&rel, patch + 1, 4);
    return (uint64_t)((int64_t)patch_va + 5 + (int64_t)rel);
}

int hook1_plan_prologue(uint64_t site_va, const uint8_t* live,
                        const void* target, Hook1PatchPlan* out)
{
    uint64_t tgt;

    if (live == NULL || out == NULL || target == NULL) return 0;

    if (live[0] == 0xE9u) return 0;

    /* 形态必须是"3 B + 4 B"且 +7 是下一条指令开头；32 B 必须逐字节等于站点表 #1
     * （后者要求 live 至少 32 B —— 闸每次读的就是 32 B，见 hook1.h）*/
    if (hook1_prologue_insn_len(live) != (int)HOOK1_PROLOGUE_LEN) return 0;
    if (memcmp(live, kHook1Sig32, HOOK1_SIG_LEN) != 0) return 0;

    memset(out, 0, sizeof(*out));
    memcpy(out->expect, kHook1Sig32, HOOK1_PROLOGUE_LEN);
    out->site_va   = site_va;
    out->resume_va = site_va + HOOK1_PROLOGUE_LEN;
    out->patch_len = HOOK1_PROLOGUE_LEN;
    tgt = hook1_make_e9(out->patch, site_va, (uint64_t)(uintptr_t)target);
    if (tgt != (uint64_t)(uintptr_t)target) return 0;
    out->patch[5] = 0x90u;                            /* NOP 填充到 7 B */
    out->patch[6] = 0x90u;                            /* （覆盖长度必须与搬走的一致）*/
    return 1;
}

int hook1_build_trampoline(const uint8_t* site, uint64_t resume_va,
                           uint8_t out[HOOK1_TRAMP_LEN])
{
    int i;

    if (site == NULL || out == NULL) return 0;
    if (hook1_prologue_insn_len(site) != (int)HOOK1_PROLOGUE_LEN) return 0;

    memcpy(out, site, HOOK1_PROLOGUE_LEN);

    out[7]  = 0xFFu;                    /* jmp qword ptr [rip+0] */
    out[8]  = 0x25u;
    out[9]  = 0x00u;
    out[10] = 0x00u;
    out[11] = 0x00u;
    out[12] = 0x00u;

    for (i = 0; i < 8; ++i)
        out[13 + i] = (uint8_t)((resume_va >> (8 * i)) & 0xFFu);

    return HOOK1_TRAMP_LEN;
}

volatile uint32_t g_k1_last_act = 0u;

volatile long g_k1_skip_group0        = 0;   /* 0 = 关（出厂默认）/ 1 = 开 */
static volatile long g_k1_skip_group0_loaded = 0;   /* 环境变量只读一次 */

int hook1_skip_group0_get(void) { return (g_k1_skip_group0 != 0) ? 1 : 0; }

void hook1_skip_group0_set(int on) { g_k1_skip_group0 = (on != 0) ? 1 : 0; }

int hook1_skip_group0_parse(const char* value)
{
    /* 只认"明确要开"的写法；NULL / 空串 / "0" / 乱码 ⇒ 关。
     * 关是安全侧：关 = 一个字节都不改 = 与原版逐字节等价。 */
    static const char* const kOn[] = { "1", "on", "true", "yes", "enable", "enabled" };
    int i;

    if (value == NULL || *value == 0) return 0;

    for (i = 0; i < (int)(sizeof(kOn) / sizeof(kOn[0])); ++i) {
        const char* a = value;
        const char* b = kOn[i];
        while (*a != 0 && *b != 0) {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a - 'A' + 'a') : *a;
            if (ca != *b) break;
            ++a;
            ++b;
        }
        if (*a == 0 && *b == 0) return 1;
    }
    return 0;
}

int hook1_skip_group0_load_env(void)
{
    char  v[24];
    DWORD n;

    if (InterlockedCompareExchange((volatile LONG*)&g_k1_skip_group0_loaded, 1, 0) != 0)
        return hook1_skip_group0_get();          /* 已读过：读一次就是规格 */

    v[0] = 0;
    n = GetEnvironmentVariableA(HOOK1_SKIP_GROUP0_ENV, v, (DWORD)sizeof(v));
    if (n == 0 || n >= (DWORD)sizeof(v)) v[0] = 0;   /* 未设置 / 太长 ⇒ 默认关 */

    g_k1_skip_group0 = (long)hook1_skip_group0_parse(v);
    return hook1_skip_group0_get();
}

int hook1_skip_group0_reload_env(void)
{
    g_k1_skip_group0_loaded = 0;
    return hook1_skip_group0_load_env();
}

unsigned hook1_skip_group0_state_text(char* out, unsigned cap)
{

    const char* s = (g_k1_skip_group0 != 0)
        ? "group0-skip=ON (NIOH2_K23_SKIP_GROUP0=1, legacy: skip when L1 held)"
        : "group0-skip=OFF (default: record passed through untouched)";
    unsigned n = 0;

    if (out == NULL || cap == 0) return 0;
    while (s[n] != 0 && n + 1u < cap) { out[n] = s[n]; ++n; }
    out[n] = 0;
    return n;
}

_Static_assert(HOOK1_ACT_L1_HELD == 0x00040000u, "gate bit must be the L1 bit 0x40000");
_Static_assert((HOOK1_ACT_O_COMBO_HOLD & HOOK1_ACT_L1_HELD) != 0u,
               "L1+O (0x240000) must carry the gate bit");
_Static_assert((HOOK1_ACT_O_COMBO_DEPRECATED & HOOK1_ACT_L1_HELD) == 0u,
               "bare O (0x200000) must NOT carry the gate bit");
_Static_assert((0x00280000u & HOOK1_ACT_L1_HELD) == 0u,
               "zanshin+O (0x280000) must NOT carry the gate bit");

int hook1_act_allows_skip(uint32_t act)
{

    if (!hook1_skip_group0_get())
        return 0;
    return ((act & HOOK1_ACT_L1_HELD) != 0u) ? 1 : 0;
}

int hook1_read_input_act(uintptr_t module_base, uint32_t player, uint32_t* out_act)
{
    if (out_act == NULL) return 0;
    *out_act = 0u;
    if (module_base == 0) return 0;          /* 基址未知 ⇒ 读不到（安全侧） */

    /* ── SEH：inputMgr 的槽 / 目标页都可能不可读（装载期、切场景、空指针）。
     *    任何异常都收敛成"读不到"，绝不让钩子在 5900 次/秒的热路径上崩游戏。 */
    __try {
        void* mgr = *(void**)(module_base + HOOK1_INPUT_MGR_RVA);
        if (mgr == NULL) return 0;
        uint32_t act = 0u;
        memcpy(&act, (uint8_t*)mgr + (size_t)player * HOOK1_PLAYER_STRIDE + HOOK1_ACT_OFFSET,
               sizeof act);
        *out_act = act;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_act = 0u;
        return 0;
    }
}

static char* k1_str(char* p, const char* s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char* k1_dec(char* p, long v)
{
    char     tmp[24];
    int      n = 0;
    uint64_t u;
    if (v < 0) { *p++ = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else u = (uint64_t)v;
    do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u != 0);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

unsigned hook1_snapshot_line(char* out, unsigned cap, const Hook1Counters* c)
{
    char* p;
    unsigned n;

    if (out == NULL || cap < 120u || c == NULL) return 0;
    p = k1_str(out, "K1: SNAPSHOT first 1000 calls: calls=");
    p = k1_dec(p, (long)c->calls);
    p = k1_str(p, " marker-hit=");
    p = k1_dec(p, (long)c->marker_hit);
    p = k1_str(p, " group0-skipped=");
    p = k1_dec(p, (long)c->group0_skipped);
    p = k1_str(p, " type-reject=");
    p = k1_dec(p, (long)c->type_reject);
    p = k1_str(p, " act-reject=");
    p = k1_dec(p, (long)c->act_reject);
    *p = 0;
    n = (unsigned)(p - out);
    return (n + 1u <= cap) ? n : 0;
}

unsigned hook1_summary_field(char* out, unsigned cap, const Hook1Counters* c)
{
    char* p;
    unsigned n;

    if (out == NULL || cap < 120u || c == NULL) return 0;
    p = k1_str(out, "hook1 calls=");
    p = k1_dec(p, (long)c->calls);
    p = k1_str(p, " marker-hit=");
    p = k1_dec(p, (long)c->marker_hit);
    p = k1_str(p, " group0-skipped=");
    p = k1_dec(p, (long)c->group0_skipped);
    p = k1_str(p, " type-reject=");
    p = k1_dec(p, (long)c->type_reject);
    p = k1_str(p, " act-reject=");
    p = k1_dec(p, (long)c->act_reject);
    *p = 0;
    n = (unsigned)(p - out);
    return (n + 1u <= cap) ? n : 0;
}

#define K1_INC(p) InterlockedIncrement((volatile LONG*)(p))

static void* k1_leave(const Hook1Env* env, Hook1Counters* cnt, long c, void* result)
{
    if (c == HOOK1_MILESTONE_CALLS && env != NULL && env->log != NULL) {
        char line[160];
        if (hook1_snapshot_line(line, (unsigned)sizeof(line), cnt) != 0)
            env->log(line);
    }
    return result;
}

void* hook1_core(const Hook1Env* env, Hook1Counters* cnt,
                 void* self, const void* rec, uint8_t* copy64)
{
    long        c;
    uint32_t    marker;
    int         found, i;
    const uint16_t* cond;

    if (cnt != NULL) c = K1_INC(&cnt->calls); else c = 0;

    if (env != NULL && env->act_read == NULL && env->game_base != 0 &&
        k23_diag_act_need()) {
        uint32_t dact = 0u;
        if (hook1_read_input_act(env->game_base, env->player, &dact))
            k23_diag_h1_act(dact, 1);          /* 只读：act 值原样上报        */
        else
            k23_diag_h1_act(0u, 0);            /* 读不到 ⇒ 计数 actfail，不改判据 */
    }
    k23_diag_h1_call();
    k23_diag_tick();

    if (rec == NULL || copy64 == NULL) {
        /* 没有记录或没有副本缓冲：只能原样直通（绝不造真）*/
        return k1_leave(env, cnt, c, (void*)rec);
    }

    if (self == NULL || env == NULL ||
        *(const uintptr_t*)self != env->actor_vtbl) {
        if (cnt != NULL) K1_INC(&cnt->type_reject);
        return k1_leave(env, cnt, c, (void*)rec);
    }

    cond   = (const uint16_t*)rec;
    marker = 0u;
    found  = 0;
    for (i = 0; i < 5; ++i) {
        uint16_t v = cond[i];
        if (hook2_in_private_marker(v)) { marker = (uint32_t)v; found = 1; break; }
    }
    if (!found) return k1_leave(env, cnt, c, (void*)rec);   /* 原版记录：原指针直通 */
    if (cnt != NULL) K1_INC(&cnt->marker_hit);

    k23_diag_h1_key10(marker, (const uint8_t*)rec);

    /* 私有区间里只有 0x2FD 做"组 0 跳过"（K-6）；其余 marker 逐字节原样直通 */
    if (marker != (uint32_t)HOOK2_MARKER_LB_B)
        return k1_leave(env, cnt, c, (void*)rec);

    {
        uint32_t act = 0u;
        int      got = 0;

        if (env->act_read != NULL)          got = env->act_read(env->act_ctx, &act);
        else                                got = hook1_read_input_act(env->game_base, env->player, &act);

        g_k1_last_act = act;
        if (!got || !hook1_act_allows_skip(act)) {
            if (cnt != NULL) K1_INC(&cnt->act_reject);
            return k1_leave(env, cnt, c, (void*)rec);   /* 原指针直通：不改副本、不跳组 */
        }
    }

    memcpy(copy64, rec, HOOK1_FRAME_COPY_LEN);

    copy64[REC_OFF_GRP0_IN] = 0xFFu;

    if (cnt != NULL) K1_INC(&cnt->group0_skipped);
    k23_diag_h1_skipped();
    return k1_leave(env, cnt, c, (void*)copy64);
}

/* ---- 汇编薄壳 call 进来的入口 ---- */
static Hook1Counters g_cnt1;
static Hook1Env      g_env1;
void*                g_hook1_orig = NULL;

void hook1_set_orig(void* tramp)
{
    g_hook1_orig = tramp;
}

void* __fastcall hook1_decide(void* self, void* rec, uint8_t* copy64)
{
    return hook1_core(&g_env1, &g_cnt1, self, rec, copy64);
}

const Hook1Counters* hook1_counters_ref(void)
{
    return &g_cnt1;
}

void hook1_set_env(const Hook1Env* env)
{
    if (env != NULL) g_env1 = *env;
    else             memset(&g_env1, 0, sizeof(g_env1));
}

#ifdef DSH_BUILD_INSTALL

#include "k23_glue.h"
#include "k23_relay.h"

static uint8_t*      g_site1     = NULL;
static uint8_t*      g_tramp1    = NULL;
static uint8_t       g_orig7[HOOK1_PROLOGUE_LEN];
static int           g_installed1 = 0;
static uint8_t*      g_relay1    = NULL;      /* 本钩独占一页；DIRECT 路径恒为 NULL */
static K23RelayPlan  g_plan1;

#define K1_ERR_NO_BASE      20
#define K1_ERR_SITE_PATCHED 21
#define K1_ERR_PROLOGUE     22
#define K1_ERR_TRAMP        23
#define K1_ERR_RELAY        24
#define K1_ERR_PROTECT      25
#define K1_ERR_COMMIT       26

static void k1_read_site(void* ctx, uint8_t dst[HOOK1_SIG_LEN])
{
    uintptr_t va = *(const uintptr_t*)ctx;
    if (!k23_readable((const void*)va, HOOK1_SIG_LEN)) {
        memset(dst, 0, HOOK1_SIG_LEN);
        return;
    }
    memcpy(dst, (const void*)va, HOOK1_SIG_LEN);
}

static void k1_gate_sleep(void* ctx, uint32_t ms)
{
    (void)ctx;
    Sleep((DWORD)ms);
}

static char* k1_hex(char* p, uint64_t v, int digits)
{
    static const char H[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; --i) p[i] = H[(v >> (4 * (digits - 1 - i))) & 0xFu];
    return p + digits;
}

int Hook1Install(void)
{
    uintptr_t        site_arg;
    Hook1PrologueGate gate;
    char             buf[512];
    char*            p;

    if (g_installed1) {
        k23_log("K1: already installed -> no-op");
        return 0;
    }

    (void)hook1_skip_group0_load_env();

    g_site1  = (uint8_t*)(uintptr_t)GetModuleHandleW(NULL);
    if (g_site1 == NULL) {
        k23_log("K1: GetModuleHandle(NULL) == NULL -> refuse (no writes)");
        return K1_ERR_NO_BASE;
    }
    g_site1 += HOOK1_SITE_RVA;
    site_arg = (uintptr_t)g_site1;

    /* ---- 步 1：轮询闸（7 B）。E9 判在轮询之前 ⇒ 零 sleep 即拒 ---- */
    if (!hook1_gate_prologue(k1_read_site, k1_gate_sleep, &site_arg,
                             HOOK1_GATE_TIMEOUT_MS, &gate)) {
        if (gate.occupied_e9) {
            p = k1_str(buf, "K1: site 0x87BF70 first byte is E9 (another hook owns it) -> refusing to double-hook, polls=");
            p = k1_dec(p, (long)gate.polls);
            p = k1_str(p, " waited=");
            p = k1_dec(p, (long)gate.waited_ms);
            p = k1_str(p, " ms, 0 bytes written");
        } else {
            p = k1_str(buf, "K1: prologue gate timeout: waited ");
            p = k1_dec(p, (long)gate.waited_ms);
            p = k1_str(p, " ms / ");
            p = k1_dec(p, (long)gate.polls);
            p = k1_str(p, " polls, still ");
            for (int i = 0; i < (int)HOOK1_PROLOGUE_LEN; ++i) {
                p = k1_hex(p, gate.live[i], 2);
                *p++ = ' ';
            }
            p = k1_str(p, "(expect 48 8B C4 48 89 58 08) -> refusing, 0 bytes written");
        }
        *p = 0;
        k23_log(buf);
        return K1_ERR_PROLOGUE;
    }

    /* ---- 步 2：形态 + 32 B 签名闸（两道一起，任何一条不符都不落笔）---- */
    if (hook1_prologue_insn_len(gate.live) != (int)HOOK1_PROLOGUE_LEN ||
        memcmp(gate.live, kHook1Sig32, HOOK1_SIG_LEN) != 0) {
        p = k1_str(buf, "K1: prologue/signature mismatch at 0x87BF70: ");
        for (int i = 0; i < (int)HOOK1_PROLOGUE_LEN; ++i) {
            p = k1_hex(p, gate.live[i], 2);
            *p++ = ' ';
        }
        p = k1_str(p, "(expect 48 8B C4 48 89 58 08, +7 must be 48 89 70 10) -> refusing, 0 bytes written");
        *p = 0;
        k23_log(buf);
        return K1_ERR_PROLOGUE;
    }

    p = k1_str(buf, "K1: prologue gate ready: waited ");
    p = k1_dec(p, (long)gate.waited_ms);
    p = k1_str(p, " ms / ");
    p = k1_dec(p, (long)gate.polls);
    p = k1_str(p, " polls (48 8B C4 48 89 58 08, resume=0x87BF77)");
    *p = 0;
    k23_log(buf);

    /* ---- 步 3：trampoline（7 B 原字节 + FF 25 + imm64(0x87BF77) = 21 B）---- */
    g_tramp1 = (uint8_t*)VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_EXECUTE_READWRITE);
    if (g_tramp1 == NULL) {
        k23_log("K1: VirtualAlloc(trampoline) failed -> refuse (no writes)");
        return K1_ERR_TRAMP;
    }
    if (hook1_build_trampoline(gate.live,
                               (uint64_t)(uintptr_t)(g_site1 + HOOK1_PROLOGUE_LEN),
                               g_tramp1) != HOOK1_TRAMP_LEN) {
        k23_log("K1: trampoline build refused (prologue is not exactly 7 B) -> 0 bytes written");
        VirtualFree(g_tramp1, 0, MEM_RELEASE);
        g_tramp1 = NULL;
        return K1_ERR_TRAMP;
    }
    FlushInstructionCache(GetCurrentProcess(), g_tramp1, HOOK1_TRAMP_LEN);

    hook1_set_orig((void*)g_tramp1);

    /* ---- 步 4：跳转落点（直跳够得着就直跳；否则 host 附近的 relay cave）---- */
    {
        K23RelayAllocator near_alloc = k23_relay_sys_allocator;
        char why[160];

        near_alloc.ctx = (void*)(uintptr_t)GetModuleHandleW(NULL);

        if (!k23_relay_plan((uint64_t)(uintptr_t)g_site1,
                            (uint64_t)(uintptr_t)&Hook1Detour,
                            HOOK1_PROLOGUE_LEN, &near_alloc,
                            &g_plan1, why, (unsigned)sizeof(why))) {
            p = k1_str(buf, "K1: relay unavailable (");
            p = k1_str(p, why);
            p = k1_str(p, ") -> detour 0x");
            p = k1_hex(p, (uint64_t)(uintptr_t)&Hook1Detour, 16);
            p = k1_str(p, " unreachable from 0x87BF70 and no cave within +/-2GB -> refuse, 0 bytes written");
            *p = 0;
            k23_log(buf);
            hook1_set_orig(NULL);
            VirtualFree(g_tramp1, 0, MEM_RELEASE);
            g_tramp1 = NULL;
            return K1_ERR_RELAY;
        }

        if (g_plan1.mode == K23_RELAY_MODE_RELAY) {
            p = k1_str(buf, "K1: prologue OK but direct E9 out of range (dist=0x");
            p = k1_hex(p, (uint64_t)g_plan1.direct_dist, 16);
            p = k1_str(p, ", limit=0x7FFF0000) -> will use relay cave");
            *p = 0;
            k23_log(buf);

            g_relay1 = (uint8_t*)(uintptr_t)g_plan1.relay_va;
            p = k1_str(buf, "K1: relay cave=0x");
            p = k1_hex(p, g_plan1.relay_va, 16);
            p = k1_str(p, " (FF 25 00 00 00 00 + imm64 detour=0x");
            p = k1_hex(p, (uint64_t)(uintptr_t)&Hook1Detour, 16);
            p = k1_str(p, ", site dist=0x");
            p = k1_hex(p, (uint64_t)g_plan1.site_dist, 16);
            p = k1_str(p, ")");
            *p = 0;
            k23_log(buf);
        } else {
            k23_log("K1: direct E9 in range (no relay cave needed)");
        }
    }

    /* ---- 步 5：唯一的写站点路径（E9 rel32 + 2×NOP = 7 B）---- */
    {
        uint8_t patch[16];
        DWORD   old_prot = 0;
        DWORD   tmp      = 0;

        g_env1.actor_vtbl = (uintptr_t)g_site1 - HOOK1_SITE_RVA + HOOK2_ACTOR_VTBL_RVA;
        g_env1.log        = k23_log;
        g_env1.game_base  = (uintptr_t)g_site1 - HOOK1_SITE_RVA;   /* = GetModuleHandleW(NULL) */
        g_env1.player     = 0u;                                    /* 已知简化：单机战役单角色 */
        g_env1.act_read   = NULL;                                  /* 空 ⇒ 走 hook1_read_input_act */

        if (!k23_relay_commit(patch, HOOK1_PROLOGUE_LEN, &g_plan1)) {
            k23_log("K1: relay commit refused (plan/cover mismatch) -> refuse, 0 bytes written");
            if (g_relay1 != NULL) { VirtualFree(g_relay1, 0, MEM_RELEASE); g_relay1 = NULL; }
            hook1_set_orig(NULL);
            VirtualFree(g_tramp1, 0, MEM_RELEASE);
            g_tramp1 = NULL;
            return K1_ERR_COMMIT;
        }
        if (!VirtualProtect(g_site1, HOOK1_PROLOGUE_LEN, PAGE_EXECUTE_READWRITE, &old_prot)) {
            k23_log("K1: VirtualProtect(site) failed -> refuse (no writes)");
            if (g_relay1 != NULL) { VirtualFree(g_relay1, 0, MEM_RELEASE); g_relay1 = NULL; }
            hook1_set_orig(NULL);
            VirtualFree(g_tramp1, 0, MEM_RELEASE);
            g_tramp1 = NULL;
            return K1_ERR_PROTECT;
        }

        /* 闸已确认现场 = 原版 7 B ⇒ 此刻的 7 字节就是卸载时要写回的原字节 */
        memcpy(g_orig7, g_site1, HOOK1_PROLOGUE_LEN);
        memcpy(g_site1, patch, HOOK1_PROLOGUE_LEN);
        VirtualProtect(g_site1, HOOK1_PROLOGUE_LEN, old_prot, &tmp);
        FlushInstructionCache(GetCurrentProcess(), g_site1, HOOK1_PROLOGUE_LEN);
    }

    g_installed1 = 1;
    p = k1_str(buf, "K1: hook 0x87BF70 installed (prologue 7B, resume=0x");
    p = k1_hex(p, (uint64_t)(uintptr_t)(g_site1 + HOOK1_PROLOGUE_LEN), 16);
    p = k1_str(p, ", tramp=0x");
    p = k1_hex(p, (uint64_t)(uintptr_t)g_tramp1, 16);
    p = k1_str(p, ", detour=0x");
    p = k1_hex(p, (uint64_t)(uintptr_t)&Hook1Detour, 16);
    p = k1_str(p, ", relay=0x");
    p = k1_hex(p, g_plan1.relay_va, 16);        /* DIRECT 路径恒为 0 */
    p = k1_str(p, ", ");
    p += hook1_skip_group0_state_text(p, (unsigned)(sizeof(buf) - (size_t)(p - buf)));
    p = k1_str(p, ", scope = marker 0x2FD (only when act & 0x40000, i.e. L1 held)");
    *p = 0;
    k23_log(buf);

    p = k1_str(buf, "K1: input gate armed: inputMgr=*(base+0x229B900), act=(mgr+player*0x1D0+0x34), "
                    "skip only if (act & 0x40000) = L1 held");
    if (!hook1_skip_group0_get())
        p = k1_str(p, " AND the master switch is ON (it is OFF: nothing is rewritten)");
    else
        p = k1_str(p, " AND NIOH2_K23_SKIP_GROUP0=1 (it is ON: legacy behaviour)");
    p = k1_str(p, "; player=");
    p = k1_dec(p, (long)g_env1.player);
    p = k1_str(p, " (known simplification: single-player campaign)");
    *p = 0;
    k23_log(buf);
    return 0;
}

void Hook1Uninstall(void)
{
    DWORD old_prot = 0;
    DWORD tmp      = 0;

    if (!g_installed1 || g_site1 == NULL) return;

    /* 顺序：先还原站点（让 E9 不再指着 detour），再拆 trampoline / cave。
     * 反过来会有一个"站点还跳向已释放页"的窗口。 */
    if (VirtualProtect(g_site1, HOOK1_PROLOGUE_LEN, PAGE_EXECUTE_READWRITE, &old_prot)) {
        memcpy(g_site1, g_orig7, HOOK1_PROLOGUE_LEN);
        VirtualProtect(g_site1, HOOK1_PROLOGUE_LEN, old_prot, &tmp);
        FlushInstructionCache(GetCurrentProcess(), g_site1, HOOK1_PROLOGUE_LEN);
    }
    hook1_set_orig(NULL);
    if (g_tramp1 != NULL) { VirtualFree(g_tramp1, 0, MEM_RELEASE); g_tramp1 = NULL; }
    if (g_relay1 != NULL) { VirtualFree(g_relay1, 0, MEM_RELEASE); g_relay1 = NULL; }
    memset(&g_plan1, 0, sizeof(g_plan1));
    g_installed1 = 0;
    k23_log("K1: hook 0x87BF70 removed (7 original bytes restored, trampoline + relay cave freed)");
}

int Hook1IsInstalled(void) { return g_installed1; }

const Hook1Counters* Hook1GetCounters(void) { return &g_cnt1; }

#endif /* DSH_BUILD_INSTALL */
