/* 三站安装和恢复。产品入口 Inp_PoolInstall9 使用 pool_stub.asm 的 9 个地址槽。
   三处站点共用同一块代码，分别绑定各自的判定函数及两条返回路径。 */
#include "inpatch.h"

#include <windows.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <limits.h>

#ifdef NIOH2_INP_WITH_MINHOOK
#include "MinHook.h"
#endif

/* pool_stub.asm 导出的符号 */
extern unsigned char PoolBlobBase, PoolBlobEnd;
extern unsigned char PoolStub0, PoolStub1, PoolStub2;
extern unsigned char PoolSlotK0, PoolSlotK1, PoolSlotK2,
                     PoolSlotA0, PoolSlotR0, PoolSlotA1, PoolSlotR1,
                     PoolSlotA2, PoolSlotR2;

/* ------------------------------------------------------------------------- */
/* 站点表 / 期望签名                                */
/* ------------------------------------------------------------------------- */
const Nioh2InpSiteInfo g_InpSites[NIOH2_INP_SITE_COUNT] = {
    /* mode, siteRva,   acceptRva,  rejectRva,  coverLen, residLen(=cover-5) */
    { 0, 0xEA8DC6u, 0xEA8DD1u, 0xEA8ED4u, 11u, 6u },
    { 1, 0x10203DEu, 0x10203E4u, 0x102044Du, 6u, 1u },
    { 2, 0x1030B95u, 0x1030BDCu, 0x1030BECu, 6u, 1u }
};

/* 各站的版本签名。生产安装还需通过完整范围校验。 */
const unsigned char g_InpExpect[NIOH2_INP_SITE_COUNT][NIOH2_INP_SIG_LEN] = {
    { 0x42,0x39,0x7C,0x2B,0x6C,0x0F,0x85,0x03,0x01,0x00,0x00,0x33,0xD2,0x41,0x8B,0xCF,
      0x66,0x89,0x54,0x24,0x20,0x0F,0xB7,0xFA,0x45,0x85,0xFF,0x74,0x4A,0x83,0xE9,0x01 },
    { 0x44,0x39,0x7F,0x6C,0x75,0x69,0x8B,0xCE,0x85,0xF6,0x74,0x4F,0x83,0xE9,0x01,0x74,
      0x39,0x83,0xE9,0x01,0x74,0x26,0x83,0xE9,0x01,0x74,0x13,0x83,0xF9,0x01,0x75,0x4F },
    { 0x8B,0xC6,0x85,0xF6,0x74,0x29,0x83,0xE8,0x01,0x74,0x1B,0x83,0xE8,0x01,0x74,0x10,0x83,0xE8,0x01,0x74,0x05,0x83,0xE8,0x01,0xEB,0x1F,0x80,0x79,0x71,0x00,0xEB,0x1F }
};

/* ========================================================================= */
/* 共用小工具                                                                 */
/* ========================================================================= */
static void Inp_WrN(unsigned char* b, unsigned off, unsigned n, Nioh2InpU64 v,
                    unsigned char* covered)
{
    unsigned i;
    for (i = 0; i < n; ++i) {
        b[off + i] = (unsigned char)((v >> (8u * i)) & 0xFFu);
        if (covered) covered[off + i] = 1;
    }
}

/* 读目标进程内（= 我们自己的进程）某段字节；不可读返回 0。
 * ⚠ 只读**本进程**的游戏代码段，从不 OpenProcess/ReadProcessMemory 别的进程。 */
static int Inp_ReadBytes(void* p, unsigned char* out, unsigned n)
{
    __try {
        memcpy(out, p, n);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

/* E9 rel32 的位移是否落在 int32 内（MinHook 的判断口径，留 64 KiB 余量） */
static int Inp_Rel32Fits(Nioh2InpU64 site, Nioh2InpU64 target)
{
    long long d = (long long)(target - (site + 5ULL));
    const long long LIM = 0x7FFF0000LL;
    return (d >= -LIM && d <= LIM) ? 1 : 0;
}

/* ========================================================================= */
/* 三站共享的代码区                                                   */
/* ========================================================================= */

unsigned Inp_PoolBlobLen(void)
{
    return (unsigned)((unsigned char*)&PoolBlobEnd - (unsigned char*)&PoolBlobBase);
}

void Inp_PoolBlobCopy(unsigned char* out)
{
    unsigned n = Inp_PoolBlobLen();
    if (!out) return;
    memcpy(out, &PoolBlobBase, n);
}

/* 7 个槽的偏移：K, A0, R0, A1, R1, A2, R2（v1 兼容：K ← PoolSlotK0） */
void Inp_PoolSlotOffsets(unsigned* offs, unsigned n)
{
    if (!offs || n == 0) return;
    if (n > 0) offs[0] = (unsigned)((unsigned char*)&PoolSlotK0 - (unsigned char*)&PoolBlobBase);
    if (n > 1) offs[1] = (unsigned)((unsigned char*)&PoolSlotA0 - (unsigned char*)&PoolBlobBase);
    if (n > 2) offs[2] = (unsigned)((unsigned char*)&PoolSlotR0 - (unsigned char*)&PoolBlobBase);
    if (n > 3) offs[3] = (unsigned)((unsigned char*)&PoolSlotA1 - (unsigned char*)&PoolBlobBase);
    if (n > 4) offs[4] = (unsigned)((unsigned char*)&PoolSlotR1 - (unsigned char*)&PoolBlobBase);
    if (n > 5) offs[5] = (unsigned)((unsigned char*)&PoolSlotA2 - (unsigned char*)&PoolBlobBase);
    if (n > 6) offs[6] = (unsigned)((unsigned char*)&PoolSlotR2 - (unsigned char*)&PoolBlobBase);
}

/* v2：9 个槽的偏移 {K0, K1, K2, A0, R0, A1, R1, A2, R2} */
void Inp_PoolSlotOffsets9(unsigned* offs, unsigned n)
{
    if (!offs || n == 0) return;
    if (n > 0) offs[0] = (unsigned)((unsigned char*)&PoolSlotK0 - (unsigned char*)&PoolBlobBase);
    if (n > 1) offs[1] = (unsigned)((unsigned char*)&PoolSlotK1 - (unsigned char*)&PoolBlobBase);
    if (n > 2) offs[2] = (unsigned)((unsigned char*)&PoolSlotK2 - (unsigned char*)&PoolBlobBase);
    if (n > 3) offs[3] = (unsigned)((unsigned char*)&PoolSlotA0 - (unsigned char*)&PoolBlobBase);
    if (n > 4) offs[4] = (unsigned)((unsigned char*)&PoolSlotR0 - (unsigned char*)&PoolBlobBase);
    if (n > 5) offs[5] = (unsigned)((unsigned char*)&PoolSlotA1 - (unsigned char*)&PoolBlobBase);
    if (n > 6) offs[6] = (unsigned)((unsigned char*)&PoolSlotR1 - (unsigned char*)&PoolBlobBase);
    if (n > 7) offs[7] = (unsigned)((unsigned char*)&PoolSlotA2 - (unsigned char*)&PoolBlobBase);
    if (n > 8) offs[8] = (unsigned)((unsigned char*)&PoolSlotR2 - (unsigned char*)&PoolBlobBase);
}

void Inp_PoolStubOffsets(unsigned* offs, unsigned n)
{
    if (!offs || n == 0) return;
    if (n > 0) offs[0] = (unsigned)((unsigned char*)&PoolStub0 - (unsigned char*)&PoolBlobBase);
    if (n > 1) offs[1] = (unsigned)((unsigned char*)&PoolStub1 - (unsigned char*)&PoolBlobBase);
    if (n > 2) offs[2] = (unsigned)((unsigned char*)&PoolStub2 - (unsigned char*)&PoolBlobBase);
}

unsigned Inp_PoolBuildCave(unsigned char* out, unsigned cap,
                           Nioh2InpU64 base, Nioh2InpU64 kernelAbs)
{
    Nioh2InpU64 k[3];
    k[0] = kernelAbs; k[1] = kernelAbs; k[2] = kernelAbs;
    return Inp_PoolBuildCave9(out, cap, base, k);
}

/* v2 主路径：9 槽（K0/K1/K2 可各不同）+ 6 个出口 */
unsigned Inp_PoolBuildCave9(unsigned char* out, unsigned cap,
                            Nioh2InpU64 base, const Nioh2InpU64 kernelsAbs[3])
{
    unsigned blobLen = Inp_PoolBlobLen();
    unsigned offs[NIOH2_POOL_SLOT_COUNT];

    if (!out || !kernelsAbs) return 0;

    /* ① 拷 blob（逐字节，代码本身一个字都不改） */
    if (cap < blobLen) return 0;
    Inp_PoolBlobCopy(out);

    /* ② 写 9 个 dq 槽：三个内核 + 六个出口 */
    Inp_PoolSlotOffsets9(offs, NIOH2_POOL_SLOT_COUNT);
    Inp_WrN(out, offs[0], 8, kernelsAbs[0], NULL);                                   /* K0 */
    Inp_WrN(out, offs[1], 8, kernelsAbs[1], NULL);                                   /* K1 */
    Inp_WrN(out, offs[2], 8, kernelsAbs[2], NULL);                                   /* K2 */
    Inp_WrN(out, offs[3], 8, base + (Nioh2InpU64)g_InpSites[0].acceptRva, NULL);     /* A0 */
    Inp_WrN(out, offs[4], 8, base + (Nioh2InpU64)g_InpSites[0].rejectRva, NULL);     /* R0 */
    Inp_WrN(out, offs[5], 8, base + (Nioh2InpU64)g_InpSites[1].acceptRva, NULL);     /* A1 */
    Inp_WrN(out, offs[6], 8, base + (Nioh2InpU64)g_InpSites[1].rejectRva, NULL);     /* R1 */
    Inp_WrN(out, offs[7], 8, base + (Nioh2InpU64)g_InpSites[2].acceptRva, NULL);     /* A2 */
    Inp_WrN(out, offs[8], 8, base + (Nioh2InpU64)g_InpSites[2].rejectRva, NULL);     /* R2 */

    return blobLen;
}

/* 站点签名闸（顺序即语义）：
 *   ① 首字节 == E9 ⇒ 拒绝（别人占了 / 重复装），**不许硬装**
 *   ② 前 coverLen 字节必须与 g_InpExpect 逐字节一致
 *   ③ 不可读 / 字节不足 ⇒ 拒绝 */
int Inp_PoolGateCheck(const unsigned char* siteBytes, unsigned avail, int mode,
                      char* why, unsigned whyCap)
{
    const Nioh2InpSiteInfo* s;
    unsigned i;
    char local[160];

    if (!why) { why = local; whyCap = sizeof(local); }
    if (whyCap) why[0] = 0;
    if (mode < 0 || mode >= NIOH2_POOL_SITE_COUNT) {
        strncpy_s(why, whyCap, "bad-mode", _TRUNCATE);
        return 0;
    }
    s = &g_InpSites[mode];

    if (!siteBytes || avail < s->coverLen) {
        strncpy_s(why, whyCap, "unreadable", _TRUNCATE);
        return 0;
    }
    /* ① 首字节 E9：这里已经是"别人的补丁"，写下去就是双跳/踩别人的钩 */
    if (siteBytes[0] == NIOH2_POOL_E9_FIRST) {
        _snprintf_s(why, whyCap, _TRUNCATE,
                    "occupied-E9 (first byte E9, another patch owns site%d)", mode);
        return 0;
    }
    /* ② 逐字节比对 */
    for (i = 0; i < s->coverLen; ++i) {
        if (siteBytes[i] != g_InpExpect[mode][i]) {
            _snprintf_s(why, whyCap, _TRUNCATE,
                        "mismatch (byte +%u: got %02X want %02X)",
                        i, siteBytes[i], g_InpExpect[mode][i]);
            return 0;
        }
    }
    return 1;
}

int Inp_PoolPlanSite(const unsigned char* siteBytes, unsigned avail, int mode,
                     Nioh2InpU64 base, unsigned long long caveAbs,
                     Nioh2PoolSitePlan* out, char* why, unsigned whyCap)
{
    const Nioh2InpSiteInfo* s;
    unsigned offs[3];
    unsigned i;

    if (!out) return 0;
    if (!Inp_PoolGateCheck(siteBytes, avail, mode, why, whyCap)) return 0;

    s = &g_InpSites[mode];
    Inp_PoolStubOffsets(offs, 3);

    memset(out, 0, sizeof(*out));
    out->mode      = mode;
    out->siteRva   = s->siteRva;
    out->acceptRva = s->acceptRva;
    out->rejectRva = s->rejectRva;
    out->coverLen  = s->coverLen;
    out->gateLen   = s->coverLen;
    for (i = 0; i < s->coverLen && i < NIOH2_POOL_GATE_LEN_MAX; ++i)
        out->gate[i] = g_InpExpect[mode][i];
    out->entryOff  = offs[mode];
    out->site      = base + (Nioh2InpU64)s->siteRva;
    out->detour    = (caveAbs ? caveAbs + (unsigned long long)out->entryOff : 0ULL);

    /* 计划写入的 5 B：E9 rel32（仅用于离线核对；真正写字节的是 MinHook） */
    out->e9[0] = NIOH2_POOL_E9_FIRST;
    if (caveAbs) {
        long long d = (long long)(caveAbs + (unsigned long long)offs[mode]) -
                      (long long)(out->site + 5ULL);
        if (d < (long long)INT_MIN || d > (long long)INT_MAX) {
            strncpy_s(why, whyCap, "rel32-out-of-range", _TRUNCATE);
            return 0;
        }
        for (i = 0; i < 4; ++i)
            out->e9[1 + i] = (unsigned char)(((unsigned int)(int)d >> (8 * i)) & 0xFFu);
    }
    return 1;
}

/* ========================================================================= */
/* 运行期：分配 / 装钩 / 回滚                                      */
/* ========================================================================= */
static void*             g_poolCave = NULL;
static unsigned          g_poolCaveLen = 0;
static int               g_poolInstalled = 0;
static char              g_poolErr[512];
static Nioh2PoolLogFn    g_poolLog = NULL;

typedef struct InpPoolSlot {
    int           state;        /* 0 idle / 1 hook created / 2 enabled */
    void*         site;
    void*         entry;
    unsigned      origLen;
    unsigned char orig[16];
} InpPoolSlot;

static InpPoolSlot g_poolSlot[NIOH2_POOL_SITE_COUNT];

const char* Inp_PoolLastError(void) { return g_poolErr; }
void*    Inp_PoolCavePtr(void)      { return g_poolCave; }
unsigned Inp_PoolCaveLen(void)      { return g_poolCaveLen; }
int      Inp_PoolInstalledCount(void) { return g_poolInstalled; }

void Inp_PoolSetLog(Nioh2PoolLogFn fn) { g_poolLog = fn; }

static void Pool_Log(const char* fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    if (g_poolLog) g_poolLog(line);
    else           OutputDebugStringA(line);
}

static void Pool_SetErr(const char* s)
{
    strncpy_s(g_poolErr, sizeof(g_poolErr), s ? s : "", _TRUNCATE);
}

int Inp_PoolGetBackup(int mode, unsigned char* out16)
{
    if (mode < 0 || mode >= NIOH2_POOL_SITE_COUNT || !out16) return 0;
    memcpy(out16, g_poolSlot[mode].orig, g_poolSlot[mode].origLen);
    return (int)g_poolSlot[mode].origLen;
}

int Inp_PoolInstall(Nioh2InpU64 base, Nioh2InpU64 kernelAbs)
{
    Nioh2InpU64 k[3];
    k[0] = kernelAbs; k[1] = kernelAbs; k[2] = kernelAbs;
    return Inp_PoolInstall9(base, k);
}

#include "sites.h"
int Inp_PoolInstall9(Nioh2InpU64 base, const Nioh2InpU64 kernelsAbs[3])
{
    unsigned char blob[NIOH2_POOL_BLOB_MAX];
    unsigned blobLen;
    unsigned offs[3];
    int i;
    DWORD oldProt = 0;
    HANDLE hProc = GetCurrentProcess();

    Pool_SetErr("");
    if (!base || !kernelsAbs || !kernelsAbs[0] || !kernelsAbs[1] || !kernelsAbs[2]) {
        Pool_SetErr("base/kernels 为空");
        return 0;
    }
    if (g_poolCave)          { Pool_SetErr("已经装过了（先 Restore）"); return 0; }

    /* A rejected retry must preserve the live restore records. */
    g_poolInstalled = 0;
    memset(g_poolSlot, 0, sizeof(g_poolSlot));

    /* ① 拼 cave（纯函数，先拼到栈上；核对长度与 9 个槽都在范围内） */
    blobLen = Inp_PoolBlobLen();
    if (blobLen == 0 || blobLen > sizeof(blob)) { Pool_SetErr("blob 长度异常"); return 0; }
    if (Inp_PoolBuildCave9(blob, (unsigned)sizeof(blob), base, kernelsAbs) != blobLen) {
        Pool_SetErr("Inp_PoolBuildCave9 失败");
        return 0;
    }
    Inp_PoolStubOffsets(offs, 3);

    /* 在站点附近分配可执行区域，使相对地址可达。 */
    g_poolCaveLen = blobLen + NIOH2_POOL_CAVE_PAD;
    g_poolCave = Inp_AllocNear((void*)(size_t)(base + (Nioh2InpU64)g_InpSites[0].siteRva),
                               g_poolCaveLen);
    if (!g_poolCave) {
        Pool_SetErr("cave 分配失败（±2 GB 内找不到可执行页）");
        Pool_Log("[POOL] cave 分配失败，跳过（原生行为不变）");
        g_poolCaveLen = 0;
        return 0;
    }
    memcpy(g_poolCave, blob, blobLen);
    if (!VirtualProtect(g_poolCave, g_poolCaveLen, PAGE_EXECUTE_READ, &oldProt)) {
        Pool_SetErr("VirtualProtect(cave) 失败");
        VirtualFree(g_poolCave, 0, MEM_RELEASE);
        g_poolCave = NULL; g_poolCaveLen = 0;
        return 0;
    }
    FlushInstructionCache(hProc, g_poolCave, blobLen);
    Pool_Log("[POOL] cave=0x%p blob=%u B (cave alloc %u B)",
             g_poolCave, blobLen, g_poolCaveLen);

    /* ③ 站点闸：三站全过才动手；任何一个不过 ⇒ 整包放弃（一个字节都不写） */
    for (i = 0; i < NIOH2_POOL_SITE_COUNT; ++i) {
        const Nioh2InpSiteInfo* s = &g_InpSites[i];
        void* site = (void*)(size_t)(base + (Nioh2InpU64)s->siteRva);
        unsigned char now[16];
        char why[160];

        g_poolSlot[i].site  = site;
        g_poolSlot[i].entry = (unsigned char*)g_poolCave + offs[i];

        if (!MatchMenuRange(site, i)) {
            Pool_Log("[POOL] NI28 rejected menu span %d at %X", i, s->siteRva);
            Pool_SetErr("NI28 menu span mismatch");
            Inp_PoolRestore();
            return 0;
        }
        if (!Inp_ReadBytes(site, now, 16)) {
            Pool_Log("[POOL] site%d rva=0x%X 不可读，整包放弃", i, s->siteRva);
            Pool_SetErr("站点不可读，整包放弃");
            Inp_PoolRestore();
            return 0;
        }
        if (!Inp_PoolGateCheck(now, 16u, i, why, sizeof(why))) {
            Pool_Log("[POOL] site%d rva=0x%X 闸拒绝: %s —— 整包放弃（不写任何字节）",
                     i, s->siteRva, why);
            Pool_SetErr(why);
            Inp_PoolRestore();
            return 0;
        }
        if (!Inp_Rel32Fits((Nioh2InpU64)(size_t)site, (Nioh2InpU64)(size_t)g_poolSlot[i].entry)) {
            Pool_Log("[POOL] site%d E9 rel32 超出 ±2 GB，整包放弃", i);
            Pool_SetErr("rel32 超界，整包放弃");
            Inp_PoolRestore();
            return 0;
        }
        g_poolSlot[i].origLen = s->coverLen;
        memcpy(g_poolSlot[i].orig, now, s->coverLen);
        Pool_Log("[POOL] site%d rva=0x%X gate=OK first=%02X %02X %02X %02X %02X -> cave+0x%X",
                 i, s->siteRva, now[0], now[1], now[2], now[3], now[4], offs[i]);
    }

#ifdef NIOH2_INP_WITH_MINHOOK
    {
        MH_STATUS st = MH_Initialize();
        if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
            Pool_SetErr("MH_Initialize 失败");
            Pool_Log("[POOL] MH_Initialize 失败 status=%d，整包放弃", (int)st);
            Inp_PoolRestore();
            return 0;
        }
    }

    /* ④ 逐站点装钩（第 3 参 NULL：桩自己接管跳转，永不回 trampoline） */
    for (i = 0; i < NIOH2_POOL_SITE_COUNT; ++i) {
        MH_STATUS st = MH_CreateHook(g_poolSlot[i].site, g_poolSlot[i].entry, NULL);
        if (st != MH_OK) {
            Pool_Log("[POOL] site%d MH_CreateHook 失败 status=%d，整包放弃", i, (int)st);
            Pool_SetErr("MH_CreateHook 失败");
            Inp_PoolRestore();
            return 0;
        }
        g_poolSlot[i].state = 1;
        st = MH_EnableHook(g_poolSlot[i].site);   /* 这里才写 5 B E9 rel32（无 nop 填充） */
        if (st != MH_OK) {
            Pool_Log("[POOL] site%d MH_EnableHook 失败 status=%d，整包放弃", i, (int)st);
            Pool_SetErr("MH_EnableHook 失败");
            Inp_PoolRestore();
            return 0;
        }
        g_poolSlot[i].state = 2;
        Pool_Log("[POOL] site%d 已装: rva=0x%X -> cave+0x%X", i,
                 g_InpSites[i].siteRva, offs[i]);
    }
    g_poolInstalled = NIOH2_POOL_SITE_COUNT;
    Pool_Log("[POOL] installed=%d cave=0x%p", g_poolInstalled, g_poolCave);
    return 1;
#else
    Pool_SetErr("未定义 NIOH2_INP_WITH_MINHOOK：拒绝装钩");
    Pool_Log("[POOL] 未编译 MinHook，拒绝装钩（不手写 5 B）");
    Inp_PoolRestore();
    return 0;
#endif
}

void Inp_PoolRestore(void)
{
    int i;
    HANDLE hProc = GetCurrentProcess();
    DWORD oldProt = 0;

    for (i = NIOH2_POOL_SITE_COUNT - 1; i >= 0; --i) {
        InpPoolSlot* sl = &g_poolSlot[i];

#ifdef NIOH2_INP_WITH_MINHOOK
        if (sl->state >= 2) MH_DisableHook(sl->site);   /* MinHook 用它自己存的原字节复原 */
        if (sl->state >= 1) MH_RemoveHook(sl->site);
#endif
        /* 校验：站点前 coverLen 字节必须回到装钩前（MinHook 若被别的插件抢过就兜底） */
        if (sl->site && sl->origLen) {
            unsigned char now[16];
            if (Inp_ReadBytes(sl->site, now, sl->origLen) &&
                memcmp(now, sl->orig, sl->origLen) != 0) {
                if (VirtualProtect(sl->site, sl->origLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    memcpy(sl->site, sl->orig, sl->origLen);
                    VirtualProtect(sl->site, sl->origLen, oldProt, &oldProt);
                    FlushInstructionCache(hProc, sl->site, sl->origLen);
                    Pool_Log("[POOL] site%d 手写兜底还原 %u B", i, sl->origLen);
                } else {
                    Pool_Log("[POOL] site%d 回滚失败：站点不可写（残留 5 B E9）", i);
                    Pool_SetErr("回滚失败：站点不可写");
                }
            }
        }
        sl->state = 0; sl->site = NULL; sl->entry = NULL; sl->origLen = 0;
    }

    if (g_poolCave) {
        VirtualFree(g_poolCave, 0, MEM_RELEASE);
        g_poolCave = NULL;
    }
    g_poolCaveLen = 0;
    g_poolInstalled = 0;
}

void* Inp_AllocNear(void* hint, unsigned len)
{
    unsigned long long base = (unsigned long long)(size_t)hint;
    unsigned long long d;
    const unsigned long long GRAN = 0x10000ULL;
    const unsigned long long LIMIT = 0x70000000ULL;   /* < 2 GB，留余量 */

    for (d = GRAN; d < LIMIT; d += GRAN) {
        void* p;
        if (base > d) {
            p = VirtualAlloc((void*)(size_t)(base - d), len,
                             MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
        p = VirtualAlloc((void*)(size_t)(base + d), len,
                         MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
