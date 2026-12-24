/* K3 在 D008 指定的查询中核对单个栏位。普通扫描跳过第 10 格，以免扩展槽改变原按键的技能判断。 */
#include "hook3.h"
#include "k23_diag.h"

#include <string.h>

#ifdef DSH_BUILD_INSTALL
#  include <windows.h>
#endif

DshFn7D8D60 g_dsh_orig3 = NULL;

#ifdef DSH_BUILD_INSTALL
void k23_log(const char* msg);              /* 定义在 k23_glue.c */
static void k3_snapshot_once(void);
#endif

volatile long g_dsh_hits         = 0;
volatile long g_dsh_passthru     = 0;
volatile long g_dsh_private      = 0;
volatile long g_dsh_guard_reject = 0;
volatile long g_dsh_orig_missing = 0;

const uint8_t kDshSig3[DSH_HOOK3_SIG_LEN] = {
    0x4C, 0x8B, 0x99, 0x18, 0x02, 0x00, 0x00,
    0x4D, 0x85, 0xDB,
    0x74, 0x37,
    0x48, 0x63, 0xC2,
    0x45, 0x33, 0xD2,
    0x48, 0x8D, 0x0C, 0x40,
    0x49, 0x63, 0xC0,
    0x48, 0x03, 0xC8,
    0x48, 0x6B, 0xC1, 0x3E
};

/* K3 站点指令边界自检所用的只读常量，保留以复现发布构建。 */
const uint8_t kDshSiteBytes[DSH_HOOK3_BODY_LEN] = {
    0x4C, 0x8B, 0x99, 0x18, 0x02, 0x00, 0x00,
    0x4D, 0x85, 0xDB,
    0x74, 0x37,
    0x48, 0x63, 0xC2,
    0x45, 0x33, 0xD2,
    0x48, 0x8D, 0x0C, 0x40,
    0x49, 0x63, 0xC0,
    0x48, 0x03, 0xC8,
    0x48, 0x6B, 0xC1, 0x3E,
    0x48, 0x05, 0x58, 0x04, 0x00, 0x00,
    0x49, 0x03, 0xC3,
    0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x66, 0x44, 0x39, 0x08,
    0x74, 0x10,
    0x49, 0xFF, 0xC2,
    0x48, 0x83, 0xC0, 0x02,
    0x49, 0x83, 0xFA, 0x1F,
    0x7C, 0xED,
    0x32, 0xC0,
    0xC3,
    0xB0, 0x01,
    0xC3
};

static bool dsh_op_has_modrm(uint8_t op)
{
    switch (op) {
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x08: case 0x09: case 0x0A: case 0x0B:
    case 0x10: case 0x11: case 0x12: case 0x13:
    case 0x18: case 0x19: case 0x1A: case 0x1B:
    case 0x20: case 0x21: case 0x22: case 0x23:
    case 0x28: case 0x29: case 0x2A: case 0x2B:
    case 0x30: case 0x31: case 0x32: case 0x33:
    case 0x38: case 0x39: case 0x3A: case 0x3B:
    case 0x62: case 0x63:
    case 0x69: case 0x6B:
    case 0x80: case 0x81: case 0x82: case 0x83:
    case 0x84: case 0x85: case 0x86: case 0x87:
    case 0x88: case 0x89: case 0x8A: case 0x8B:
    case 0x8C: case 0x8D: case 0x8E: case 0x8F:
    case 0xC0: case 0xC1: case 0xC6: case 0xC7:
    case 0xD0: case 0xD1: case 0xD2: case 0xD3:
    case 0xD8: case 0xD9: case 0xDA: case 0xDB:
    case 0xDC: case 0xDD: case 0xDE: case 0xDF:
    case 0xF6: case 0xF7: case 0xFE: case 0xFF:
        return true;
    default:
        return false;
    }
}

/* p 指向 modrm；返回 modrm(+SIB)(+disp) 的总字节数；-1 = 不完整 */
static int dsh_modrm_total(const uint8_t* p, int avail)
{
    if (avail < 1)
        return -1;

    uint8_t  modrm = p[0];
    unsigned mod   = (unsigned)(modrm >> 6);
    unsigned rm    = (unsigned)(modrm & 7);
    bool     has_sib = (mod != 3u) && (rm == 4u);

    int total = 1;

    if (has_sib) {
        if (avail < 2)
            return -1;
        total += 1;
    }

    if (mod == 0u) {
        if (rm == 5u)
            total += 4;                                   /* [rip+disp32] */
        else if (has_sib && (p[1] & 7u) == 5u)
            total += 4;                                   /* SIB base=101 ⇒ disp32 */
    } else if (mod == 1u) {
        total += 1;
    } else if (mod == 2u) {
        total += 4;
    }
    /* mod == 3 ⇒ 纯寄存器，无 disp */

    if (total > avail)
        return -1;
    return total;
}

static int dsh_op_imm_len(uint8_t op, bool opsize16, uint8_t modrm)
{
    switch (op) {
    case 0x69: return opsize16 ? 2 : 4;
    case 0x6B: return 1;
    case 0x80: case 0x82: case 0x83:
    case 0xC0: case 0xC1: case 0xC6: return 1;
    case 0x81: return opsize16 ? 2 : 4;
    case 0xC7: return opsize16 ? 2 : 4;
    case 0xF6: return (((modrm >> 3) & 7u) <= 1u) ? 1 : 0;               /* /0 /1 = test */
    case 0xF7: return (((modrm >> 3) & 7u) <= 1u) ? (opsize16 ? 2 : 4) : 0;
    default:   return 0;
    }
}

static int dsh_op_imm_no_modrm(uint8_t op, bool rexw)
{
    if (op >= 0x70 && op <= 0x7F) return 1;                    /* jcc rel8 */
    if (op >= 0xB0 && op <= 0xB7) return 1;                    /* mov r8, imm8 */
    if (op >= 0xB8 && op <= 0xBF) return rexw ? 8 : 4;         /* mov r64/32, imm */
    if (op >= 0x04 && op <= 0x3D) {
        if ((op & 7) == 4) return 1;                           /* AL, imm8 */
        if ((op & 7) == 5) return 4;                           /* eAX, imm32（REX.W 下仍 imm32） */
    }
    switch (op) {
    case 0x68: return 4;
    case 0x6A: return 1;
    case 0xA8: return 1;
    case 0xA9: return 4;
    case 0xC2: case 0xCA: return 2;
    case 0xCD: return 1;
    case 0xE8: case 0xE9: return 4;
    case 0xEB: return 1;
    case 0x90: case 0x98: case 0x99: case 0x9C: case 0x9D:
    case 0xC3: case 0xC9: case 0xCC: case 0xCE: case 0xCF:
    case 0xF4: case 0xF5: case 0xF8: case 0xF9: case 0xFA: case 0xFB:
    case 0xFC: case 0xFD:
        return 0;
    default:
        return -1;                                             /* 未支持 ⇒ 拒绝 */
    }
}

int DshX64InsnLen(const uint8_t* code, int avail)
{
    if (code == NULL || avail <= 0)
        return -1;

    int  i        = 0;
    bool opsize16 = false;
    bool rexw     = false;

    /* 前缀 + REX */
    for (;;) {
        if (i >= avail)
            return -1;
        uint8_t b = code[i];
        if (b == 0x66) { opsize16 = true; ++i; continue; }
        if (b == 0x67 || b == 0xF0 || b == 0xF2 || b == 0xF3 ||
            b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65) { ++i; continue; }
        if (b >= 0x40 && b <= 0x4F) { if (b & 0x08) rexw = true; ++i; continue; }
        break;
    }

    if (i >= avail)
        return -1;
    uint8_t op = code[i++];

    /* 两字节 opcode */
    if (op == 0x0F) {
        if (i >= avail)
            return -1;
        uint8_t op2 = code[i++];
        if (op2 >= 0x80 && op2 <= 0x8F) {                        /* jcc rel32 */
            i += 4;
            return (i <= avail) ? i : -1;
        }
        int m = dsh_modrm_total(code + i, avail - i);
        if (m < 0)
            return -1;
        i += m;
        return (i <= avail) ? i : -1;
    }

    if (dsh_op_has_modrm(op)) {
        int m = dsh_modrm_total(code + i, avail - i);
        if (m < 0)
            return -1;
        uint8_t modrm = code[i];
        i += m;
        int imm = dsh_op_imm_len(op, opsize16, modrm);
        if (imm < 0)
            return -1;
        i += imm;
        return (i <= avail) ? i : -1;
    }

    int extra = dsh_op_imm_no_modrm(op, rexw);
    if (extra < 0)
        return -1;
    i += extra;
    return (i <= avail) ? i : -1;
}

bool DshX64HasRipRelative(const uint8_t* code, int len)
{
    if (code == NULL || len <= 0)
        return false;

    int i = 0;
    for (;;) {
        uint8_t b = code[i];
        if (b == 0x66 || b == 0x67 || b == 0xF0 || b == 0xF2 || b == 0xF3 ||
            b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65) { ++i; continue; }
        if (b >= 0x40 && b <= 0x4F) { ++i; continue; }
        break;
    }

    uint8_t op = code[i++];
    if (op == 0x0F) {
        op = code[i++];
        if (op >= 0x80 && op <= 0x8F)
            return false;                                        /* jcc rel32，是相对跳转不是 RIP-rel 寻址 */
    }
    if (!dsh_op_has_modrm(op))
        return false;

    uint8_t  modrm = code[i];
    unsigned mod   = (unsigned)(modrm >> 6);
    unsigned rm    = (unsigned)(modrm & 7);
    if (mod != 0u)
        return false;
    if (rm == 5u)
        return true;
    if (rm == 4u)
        return ((code[i + 1] & 7u) == 5u);
    return false;
}

bool DshSigMatches(const uint8_t* site)
{
    if (site == NULL)
        return false;

    if (site[0] == 0xE9u) {
        /* 前 5 字节被 E9 + rel32 覆盖；+5 起的原字节必须还在 */
        return memcmp(site + 5, kDshSig3 + 5, DSH_HOOK3_SIG_LEN - 5u) == 0;
    }
    return memcmp(site, kDshSig3, DSH_HOOK3_SIG_LEN) == 0;
}

bool DshPrologueMatches7(const uint8_t* live)
{
    return (live != NULL) &&
           (memcmp(live, kDshSig3, DSH_HOOK3_PROLOGUE_LEN) == 0);
}

bool DshGatePrologue7(DshGateReadFn read, DshGateSleepFn sleeper, void* ctx,
                      uint32_t timeout_ms, DshPrologueGate7* out)
{
    if (read == NULL || sleeper == NULL || out == NULL)
        return false;

    memset(out, 0, sizeof(*out));

    /* 第 1 次读：E9 判据的取样，也是"本来就好"的快路径 */
    read(ctx, out->live);
    out->polls = 1;
    if (out->live[0] == 0xE9u) {
        out->occupied_e9 = 1;
        return false;
    }
    if (DshPrologueMatches7(out->live)) {
        out->matched = 1;
        return true;
    }

    while (out->waited_ms < timeout_ms) {
        sleeper(ctx, DSH_GATE_POLL_MS);
        out->waited_ms += DSH_GATE_POLL_MS;
        read(ctx, out->live);
        out->polls++;
        if (out->live[0] == 0xE9u) {      /* 等待期间别人抢了位：立刻走 */
            out->occupied_e9 = 1;
            return false;
        }
        if (DshPrologueMatches7(out->live)) {
            out->matched = 1;
            return true;
        }
    }

    out->timed_out = 1;                   /* 现场保持 out->live，供日志复述 */
    return false;
}

int DshBuildTrampoline(const uint8_t* site, uint64_t resume_va, uint8_t out[DSH_TRAMP_LEN])
{
    if (site == NULL || out == NULL)
        return 0;

    int n = DshX64InsnLen(site, 16);
    if (n != (int)DSH_HOOK3_PROLOGUE_LEN)
        return 0;                          /* 首条指令不正好 7 B ⇒ 拒绝（不许出现残骸） */
    if (DshX64HasRipRelative(site, n))
        return 0;                          /* 有 RIP-rel 就要重定位；本钩不该有，有就是站点变了 */

    memcpy(out, site, DSH_HOOK3_PROLOGUE_LEN);

    out[7]  = 0xFF;                        /* jmp qword ptr [rip+0] */
    out[8]  = 0x25;
    out[9]  = 0x00;
    out[10] = 0x00;
    out[11] = 0x00;
    out[12] = 0x00;

    for (int k = 0; k < 8; ++k)
        out[13 + k] = (uint8_t)((resume_va >> (8 * k)) & 0xFFu);

    return DSH_TRAMP_LEN;
}

bool __fastcall DshDetour3(void* T2, uint32_t w, uint32_t s, uint32_t skill)
{
    ++g_dsh_hits;
    k23_diag_k3_call();
    k23_diag_tick();
#ifdef DSH_BUILD_INSTALL
    if (g_dsh_hits == 1000) k3_snapshot_once();   /* 首次到 1000 写一行，之后不再写 */
#endif

    const uint16_t q = (uint16_t)(skill & 0xFFFFu);

    const DshTlsPair* p = dsh_tls_get_pair();

    if (p != NULL && ((p->col & 0xFFFFFFFEu) == 10u) && (p->id == (uint32_t)q)) {
        ++g_dsh_private;
        k23_diag_k3_route(1);
        if (T2 == NULL || w >= 0xFu || s >= 3u) {
            ++g_dsh_guard_reject;
            return false;
        }
        uint8_t* tbl = *(uint8_t**)((uint8_t*)T2 + DSH_T2_TABLE_OFF);
        if (tbl == NULL) {
            ++g_dsh_guard_reject;
            return false;                  /* 与原函数 0x7D8D6A 同款：表空 ⇒ false */
        }
        uint8_t* row = tbl + ((uint64_t)w * 3u + (uint64_t)s) * DSH_SLOT_ROW_STRIDE
                           + DSH_SLOT_HEADER_OFF;
        {
            const bool r_ = (*(const uint16_t*)(row + (uint64_t)p->col * 2u) == q) ? true : false;
            k23_diag_k3_result(r_ ? 1 : 0);
            return r_;
        }
    }

    ++g_dsh_passthru;
    k23_diag_k3_route(0);
    if (T2 == NULL) {
        ++g_dsh_guard_reject;
        return false;
    }
    uint8_t* tbl = *(uint8_t**)((uint8_t*)T2 + DSH_T2_TABLE_OFF);
    if (tbl == NULL) {
        k23_diag_k3_result(0);
        return false;
    }

    {
        const int64_t idx = (int64_t)(int32_t)w * 3 + (int64_t)(int32_t)s;
        const uint8_t* row = tbl + idx * (int64_t)DSH_SLOT_ROW_STRIDE
                                 + (int64_t)DSH_SLOT_HEADER_OFF;
        for (uint32_t i = 0; i < DSH_SLOT_COL_COUNT; ++i) {
            if (i == DSH_SHADOW_COL) continue;
            if (*(const uint16_t*)(row + (uint64_t)i * 2u) == q) {
                k23_diag_k3_result(1);
                k23_diag_k3_bhit();
                return true;
            }
        }
    }
    k23_diag_k3_result(0);
    return false;
}

#ifdef DSH_BUILD_INSTALL

#include "k23_glue.h"
#include "k23_relay.h"         /* 近距中继：站点 E9 -> cave 的 FF 25 -> detour */

static uint8_t*  g_site      = NULL;
static uint8_t*  g_tramp     = NULL;
static uint8_t   g_orig7[DSH_HOOK3_PROLOGUE_LEN];   /* 卸载时原样写回 */
static int       g_installed3 = 0;
/* 本钩**自己独占**的中继页（第二钩有另一页，互不覆盖）；DIRECT 路径恒为 NULL */
static uint8_t*  g_relay3    = NULL;
/* 规划结果（装钩成功后日志/卸载都靠它） */
static K23RelayPlan g_plan3;

/* 闸的两个"真实"注入件：只读自身进程的映像页；睡 20 ms 一轮。
 * 超时预算由 DshGatePrologue7 自己累计（不用墙钟），离线自检能用假时钟跑确定结果。 */
static void k3_read_site(void* ctx, uint8_t dst[DSH_HOOK3_PROLOGUE_LEN])
{
    uintptr_t va = *(const uintptr_t*)ctx;
    if (!k23_readable((const void*)va, DSH_HOOK3_PROLOGUE_LEN)) {
        memset(dst, 0, DSH_HOOK3_PROLOGUE_LEN);
        return;
    }
    memcpy(dst, (const void*)va, DSH_HOOK3_PROLOGUE_LEN);
}

static void k3_gate_sleep(void* ctx, uint32_t ms)
{
    (void)ctx;
    Sleep((DWORD)ms);
}

/* 手写小拼接（不用 wsprintfA：那会多拉 user32.lib；DLL 只依赖 kernel32 + msvcrt） */
static char* k3_str(char* p, const char* s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char* k3_hex(char* p, uint64_t v, int digits)
{
    static const char H[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i)
        p[i] = H[(v >> (4 * (digits - 1 - i))) & 0xFu];
    return p + digits;
}

static char* k3_dec(char* p, int64_t v)
{
    char     tmp[24];
    int      n = 0;
    uint64_t u;
    if (v < 0) { *p++ = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else u = (uint64_t)v;
    do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u != 0);
    while (n > 0) *p++ = tmp[--n];
    return p;
}

/* 里程碑快照：calls 首次到 1000 时一行（此行原文也出现在说明书里，别随手改） */
static void k3_snapshot_once(void)
{
    char  buf[220];
    char* p;
    static int done = 0;

    if (done) return;
    done = 1;

    p = k3_str(buf, "K3: SNAPSHOT first 1000 calls: calls=");
    p = k3_dec(p, (int64_t)g_dsh_hits);
    p = k3_str(p, " passthru=");
    p = k3_dec(p, (int64_t)g_dsh_passthru);
    p = k3_str(p, " private=");
    p = k3_dec(p, (int64_t)g_dsh_private);
    p = k3_str(p, " guard-reject=");
    p = k3_dec(p, (int64_t)g_dsh_guard_reject);
    *p = 0;
    k23_log(buf);
}

bool DshInstallHook3(uint8_t* base){
    uintptr_t         site_arg;
    DshPrologueGate7  gate;
    char              buf[512];
    char*             p;

    if (base == NULL) {
        k23_log("K3: base == NULL -> refuse (no writes)");
        return false;
    }
    if (g_installed3) {
        k23_log("K3: already installed -> no-op");
        return true;
    }

    g_site   = base + DSH_HOOK3_RVA;
    site_arg = (uintptr_t)g_site;

    if (!DshGatePrologue7(k3_read_site, k3_gate_sleep, &site_arg, DSH_GATE_TIMEOUT_MS, &gate)) {
        if (gate.occupied_e9) {
            p = k3_str(buf, "K3: site 0x7D8D60 first byte is E9 (another hook owns it) -> refusing to double-hook, polls=");
            p = k3_dec(p, (int64_t)gate.polls);
            p = k3_str(p, " waited=");
            p = k3_dec(p, (int64_t)gate.waited_ms);
            p = k3_str(p, " ms, 0 bytes written");
            *p = 0;
        } else {
            p = k3_str(buf, "K3: prologue gate timeout: waited ");
            p = k3_dec(p, (int64_t)gate.waited_ms);
            p = k3_str(p, " ms / ");
            p = k3_dec(p, (int64_t)gate.polls);
            p = k3_str(p, " polls, still ");
            for (int i = 0; i < (int)DSH_HOOK3_PROLOGUE_LEN; ++i) {
                p = k3_hex(p, gate.live[i], 2);
                *p++ = ' ';
            }
            p = k3_str(p, "(expect 4C 8B 99 18 02 00 00) -> refusing, 0 bytes written");
            *p = 0;
        }
        k23_log(buf);
        return false;
    }

    /* 正面证据：现场是等来的还是首读就好的（分辨竞速用） */
    p = k3_str(buf, "K3: prologue gate ready: waited ");
    p = k3_dec(p, (int64_t)gate.waited_ms);
    p = k3_str(p, " ms / ");
    p = k3_dec(p, (int64_t)gate.polls);
    p = k3_str(p, " polls (4C 8B 99 18 02 00 00)");
    *p = 0;
    k23_log(buf);

    /* 步 2：签名闸（宁可整包不启，也不在半错版本上装钩） */
    if (!DshSigMatches(g_site)) {
        k23_log("K3: 32-byte signature mismatch at 0x7D8D60 -> refusing, 0 bytes written");
        return false;
    }

    if (!dsh_tls_init()) {
        k23_log("K3: dsh_tls_init() failed -> refuse (no writes)");
        return false;
    }

    (void)dsh_tls_get_agg();
    k23_log(dsh_tls_get_pair() == NULL
            ? "K3: shared TLS ready; d008 at install = EMPTY -> generic scan = 31 slots MINUS col 10 (P1 overturned 2026-10-29)"
            : "K3: shared TLS ready; d008 at install = NON-EMPTY (hook2 already writing)");

    /* 步 4：trampoline（7 B 原字节整体搬 + FF 25 跳回 0x7D8D67，共 21 B） */
    g_tramp = (uint8_t*)VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (g_tramp == NULL) {
        k23_log("K3: VirtualAlloc(trampoline) failed -> refuse (no writes)");
        return false;
    }

    int n = DshBuildTrampoline(g_site, (uint64_t)(uintptr_t)(base + DSH_HOOK3_RESUME_RVA), g_tramp);
    if (n != DSH_TRAMP_LEN) {
        p = k3_str(buf, "K3: trampoline build refused (n=");
        p = k3_dec(p, (int64_t)n);
        p = k3_str(p, ", prologue must be exactly 7 B and RIP-relative-free) -> 0 bytes written");
        *p = 0;
        k23_log(buf);
        VirtualFree(g_tramp, 0, MEM_RELEASE);
        g_tramp = NULL;
        return false;
    }

    g_dsh_orig3 = (DshFn7D8D60)(void*)g_tramp;

    {
        K23RelayAllocator near_alloc = k23_relay_sys_allocator;
        char why[160];

        near_alloc.ctx = (void*)base;      /* 宿主模块基址：cave 必须落在它附近 */

        if (!k23_relay_plan((uint64_t)(uintptr_t)g_site,
                            (uint64_t)(uintptr_t)&DshDetour3,
                            DSH_HOOK3_PROLOGUE_LEN, &near_alloc,
                            &g_plan3, why, (unsigned)sizeof(why))) {
            p = k3_str(buf, "K3: relay unavailable (");
            p = k3_str(p, why);
            p = k3_str(p, ") -> detour 0x");
            p = k3_hex(p, (uint64_t)(uintptr_t)&DshDetour3, 16);
            p = k3_str(p, " unreachable from 0x7D8D60 and no cave within +/-2GB -> refuse, 0 bytes written");
            *p = 0;
            k23_log(buf);
            VirtualFree(g_tramp, 0, MEM_RELEASE);
            g_tramp = NULL;
            g_dsh_orig3 = NULL;
            return false;
        }

        if (g_plan3.mode == K23_RELAY_MODE_RELAY) {
            /* 字节对、只是跳不到 —— 这行**不是** mismatch 的同义词，别混 */
            p = k3_str(buf, "K3: prologue OK but direct E9 out of range (dist=0x");
            p = k3_hex(p, (uint64_t)g_plan3.direct_dist, 16);
            p = k3_str(p, ", limit=0x7FFF0000) -> will use relay cave");
            *p = 0;
            k23_log(buf);

            g_relay3 = (uint8_t*)(uintptr_t)g_plan3.relay_va;
            p = k3_str(buf, "K3: relay cave=0x");
            p = k3_hex(p, g_plan3.relay_va, 16);
            p = k3_str(p, " (FF 25 00 00 00 00 + imm64 detour=0x");
            p = k3_hex(p, (uint64_t)(uintptr_t)&DshDetour3, 16);
            p = k3_str(p, ", site dist=0x");
            p = k3_hex(p, (uint64_t)g_plan3.site_dist, 16);
            p = k3_str(p, ")");
            *p = 0;
            k23_log(buf);
        } else {
            k23_log("K3: direct E9 in range (no relay cave needed)");
        }
    }

    /* 站点补丁的唯一写法：从规划结果抄（E9 rel32 + NOP 填充到 7 B）。
     * commit 拒绝 ⇒ 一个字节都不写（plan/cover 对不上属于内部不一致，宁可整包不装）。 */
    {
        uint8_t patch[16];

        if (!k23_relay_commit(patch, DSH_HOOK3_PROLOGUE_LEN, &g_plan3)) {
            k23_log("K3: relay commit refused (plan/cover mismatch) -> refuse, 0 bytes written");
            if (g_relay3 != NULL) { VirtualFree(g_relay3, 0, MEM_RELEASE); g_relay3 = NULL; }
            VirtualFree(g_tramp, 0, MEM_RELEASE);
            g_tramp = NULL;
            g_dsh_orig3 = NULL;
            return false;
        }

        DWORD old_prot = 0;
        if (!VirtualProtect(g_site, DSH_HOOK3_PROLOGUE_LEN, PAGE_EXECUTE_READWRITE, &old_prot)) {
            k23_log("K3: VirtualProtect(site) failed -> refuse (no writes)");
            if (g_relay3 != NULL) { VirtualFree(g_relay3, 0, MEM_RELEASE); g_relay3 = NULL; }
            VirtualFree(g_tramp, 0, MEM_RELEASE);
            g_tramp = NULL;
            g_dsh_orig3 = NULL;
            return false;
        }

        /* 闸已确认现场 = 原版 7 B ⇒ 此刻的 g_site 就是卸载时要写回的原字节 */
        memcpy(g_orig7, g_site, DSH_HOOK3_PROLOGUE_LEN);
        memcpy(g_site, patch, DSH_HOOK3_PROLOGUE_LEN);

        DWORD tmp = 0;
        VirtualProtect(g_site, DSH_HOOK3_PROLOGUE_LEN, old_prot, &tmp);
        FlushInstructionCache(GetCurrentProcess(), g_site, DSH_HOOK3_PROLOGUE_LEN);
    }

    g_installed3 = 1;
    p = k3_str(buf, "K3: hook 0x7D8D60 installed (prologue 7B, resume=0x");
    p = k3_hex(p, (uint64_t)(uintptr_t)(g_site + DSH_HOOK3_PROLOGUE_LEN), 16);
    p = k3_str(p, ", tramp=0x");
    p = k3_hex(p, (uint64_t)(uintptr_t)g_tramp, 16);
    p = k3_str(p, ", detour=0x");
    p = k3_hex(p, (uint64_t)(uintptr_t)&DshDetour3, 16);
    p = k3_str(p, ", relay=0x");
    p = k3_hex(p, g_plan3.relay_va, 16);            /* DIRECT 路径恒为 0 */
    p = k3_str(p, ", B-route = 31 slots minus col 10 (shadow slot hidden, dec_hook3.c:41/43)");
    *p = 0;
    k23_log(buf);
    return true;
}

/* 反序卸载的第二半（合并层先卸第二钩，再调这里；最后才 dsh_tls_exit） */
void DshUninstallHook3(void)
{
    if (!g_installed3 || g_site == NULL)
        return;

    DWORD old_prot = 0;
    if (VirtualProtect(g_site, DSH_HOOK3_PROLOGUE_LEN, PAGE_EXECUTE_READWRITE, &old_prot)) {
        memcpy(g_site, g_orig7, DSH_HOOK3_PROLOGUE_LEN);
        DWORD tmp = 0;
        VirtualProtect(g_site, DSH_HOOK3_PROLOGUE_LEN, old_prot, &tmp);
        FlushInstructionCache(GetCurrentProcess(), g_site, DSH_HOOK3_PROLOGUE_LEN);
    }
    if (g_tramp != NULL) {
        VirtualFree(g_tramp, 0, MEM_RELEASE);
        g_tramp = NULL;
    }
    /* 中继页：站点已还原成原 7 B，cave 不再被任何 E9 指着 ⇒ 整页释放。
     * 这一步必须**在**还原站点之后（反过来会有一个"E9 还指着已释放页"的窗口）。 */
    if (g_relay3 != NULL) {
        VirtualFree(g_relay3, 0, MEM_RELEASE);
        g_relay3 = NULL;
    }
    memset(&g_plan3, 0, sizeof(g_plan3));
    g_dsh_orig3 = NULL;
    g_installed3 = 0;
    k23_log("K3: hook 0x7D8D60 removed (7 original bytes restored, trampoline + relay cave freed)");
}

int DshHook3IsInstalled(void) { return g_installed3; }

#endif /* DSH_BUILD_INSTALL */
