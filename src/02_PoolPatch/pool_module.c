/* 插件入口。log=0 保留启动、切段、周期快照和退出汇总。模式映射见 pool_mode.h。 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "handler.h"
#include "inpatch.h"
#include "whitelist_data.h"      /* WL_GEN_INFO / WL_INIT / WL_ALL */
#include "wl_scope.h"            /* 作用域表（scope 档判据） */
#include "pool_mode.h"           /* 四档模式映射 */

/* 保留原日志版本标识。 */
#define POOL_VER "DEV-NI29-slot-hint"

static HANDLE             g_log = INVALID_HANDLE_VALUE;
static volatile long      g_logLines = 0;
static const long         kLogMaxLines = 20000;     /* v3b：4096 → 20000（约 1.2 MB，够两轮枚举） */
static char               g_dir[MAX_PATH];
static char               g_ini[MAX_PATH];
static char               g_logPath[MAX_PATH];
static int                g_logOn = 1;
static int                g_logVerbose = 0;          /* log=2 ⇒ 每行带武器/段位 */
static int                g_installed = 0;
static int                g_mode = POOL_MODE_OFF;
static long long          g_dumpMark = 0;            /* 上次自动汇总时的查询数 */

/* ------------------------------------------------------------------------- */
/* 日志原语（不分配堆、不加锁、不递归）                                       */
/* ------------------------------------------------------------------------- */
static void LogRaw(const char* s)
{
    DWORD n, wrote = 0;
    if (g_log == INVALID_HANDLE_VALUE || !s) return;
    n = (DWORD)lstrlenA(s);
    if (!n) return;
    WriteFile(g_log, s, n, &wrote, NULL);
    WriteFile(g_log, "\r\n", 2, &wrote, NULL);
}

static void LogFmt(const char* fmt, ...)
{
    char line[512];
    va_list ap;
    if (g_log == INVALID_HANDLE_VALUE) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    LogRaw(line);
}

static void PoolLogSink(const char* line) { LogRaw(line); }
static void PoolTextSink(const char* line) { LogRaw(line); }   /* v3b：slot / live 行 */

/* handler 的热路径日志（键 10/11 判决） */
static void HandlerLogSink(unsigned key, unsigned skillId, int verdict, int source,
                           unsigned weapon, unsigned stance)
{
    static const char* kSrcName[] = { "cmp", "wl", "wl-miss", "fallback", "rule" };
    char line[256];
    long n;

    if (g_log == INVALID_HANDLE_VALUE || !g_logOn) return;
    n = _InterlockedIncrement(&g_logLines);
    if (n > kLogMaxLines) return;                    /* 封顶 */
    if (g_logVerbose) {
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "[POOL] query key=%u sid=0x%04X src=%s -> %s w=%u s=%u",
                    key, skillId & 0xFFFFu,
                    (source >= 0 && source <= 4) ? kSrcName[source] : "?",
                    verdict ? "ACCEPT" : "REJECT", weapon, stance);
    } else {
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "[POOL] query key=%u sid=0x%04X src=%s -> %s",
                    key, skillId & 0xFFFFu,
                    (source >= 0 && source <= 4) ? kSrcName[source] : "?",
                    verdict ? "ACCEPT" : "REJECT");
    }
    LogRaw(line);
    if (n == kLogMaxLines)
        LogRaw("[POOL] query 日志封顶，后续同类记录不再落盘（计数与汇总继续）");
}

/* ------------------------------------------------------------------------- */
/* 汇总表：每 (武器,段) 的候选数（= 被 ACCEPT 的不同技能号个数）              */
/* ------------------------------------------------------------------------- */
static const char* kWeapName[11] = {
    "sword", "dual", "spear", "axe", "kusarigama",
    "odachi", "tonfa", "hatchets", "switchglaive", "splitstaff", "fists"
};
static const char* kStanceName[3] = { "high", "mid", "low" };

static void DumpMenuTable(const char* tag)
{
    int w, s, total = 0;
    const Nioh2InpStats* st = Nioh2Inp_Stats();

    if (g_log == INVALID_HANDLE_VALUE) return;
    LogFmt("[POOL] ---- menu candidates %s (mode=%s, distinct accepted sid per weapon/stance) ----",
           tag, PoolModeName(g_mode));
    LogFmt("[POOL] %-12s %-5s %s", "weapon", "stance", "candidates");
    for (w = 0; w < 11; ++w) {
        for (s = 0; s < 3; ++s) {
            int c = Nioh2Inp_AcceptCount((unsigned)w, (unsigned)(s + 2));
            total += c;
            LogFmt("[POOL] %-12s %-5s %d", kWeapName[w], kStanceName[s], c);
        }
    }
    LogFmt("[POOL] ---- total(segment-count) = %d ; key10 q=%lld a=%lld ; key11 q=%lld a=%lld ----",
           total, st->qKey10, st->aKey10, st->qKey11, st->aKey11);
}

/* ------------------------------------------------------------------------- */
/* 路径 / 配置                                                                */
/* ------------------------------------------------------------------------- */
static void BuildPaths(HMODULE hInst)
{
    char exe[MAX_PATH];
    char cand[MAX_PATH];
    char* p;
    DWORD n = GetModuleFileNameA(hInst, exe, MAX_PATH);
    if (!n) { g_dir[0] = 0; return; }
    p = strrchr(exe, '\\');
    if (p) *(p + 1) = 0;
    else   exe[0] = 0;
    lstrcpynA(g_dir, exe, MAX_PATH);

    /* ini 查找顺序：Nioh2PoolPatch_v3b.ini → _v3.ini → _v2.ini → Nioh2PoolPatch.ini（谁在就用谁） */
    _snprintf_s(cand, sizeof(cand), _TRUNCATE, "%sNioh2PoolPatch_v3b.ini", g_dir);
    if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) {
        lstrcpynA(g_ini, cand, MAX_PATH);
    } else {
        _snprintf_s(cand, sizeof(cand), _TRUNCATE, "%sNioh2PoolPatch_v3.ini", g_dir);
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) {
            lstrcpynA(g_ini, cand, MAX_PATH);
        } else {
            _snprintf_s(cand, sizeof(cand), _TRUNCATE, "%sNioh2PoolPatch_v2.ini", g_dir);
            if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) {
                lstrcpynA(g_ini, cand, MAX_PATH);
            } else {
                _snprintf_s(g_ini, sizeof(g_ini), _TRUNCATE, "%sNioh2PoolPatch.ini", g_dir);
            }
        }
    }

    /* 日志名与 v1 保持一致（上机卡按这个名读），每次加载重建 */
    _snprintf_s(g_logPath, sizeof(g_logPath), _TRUNCATE, "%sNioh2PoolPatch.log", g_dir);
}

static int IniInt(const char* key, int def)
{
    if (!g_ini[0]) return def;
    return (int)GetPrivateProfileIntA("pool", key, def, g_ini);
}

static int IniMode(void)
{
    char buf[32];
    if (!g_ini[0]) return POOL_MODE_OFF;
    GetPrivateProfileStringA("pool", "mode", "off", buf, sizeof(buf), g_ini);
    return PoolModeParse(buf);            /* 四档解析在 pool_mode.h（自检跑同一份代码） */
}

/* ------------------------------------------------------------------------- */
/* 生命周期                                                                   */
/* ------------------------------------------------------------------------- */
#include "focus.h"
int HintStart(unsigned char *);
void HintStop(void);
static void PrintHintCounts(void) {
    LogFmt("[HINT] equipped=%ld list=%ld original=%ld caller=%ld identity=%ld owner=%ld selector=%ld entry=%ld stance=%ld equipMismatch=%ld candidateMismatch=%ld stale=%ld fault=%ld",
           HintCount[H_EQUIPPED],HintCount[H_LIST],HintCount[H_NATIVE],HintCount[H_CALLER],
           HintCount[H_ID],HintCount[H_OWNER],HintCount[H_SELECTOR],HintCount[H_ENTRY],
           HintCount[H_STANCE],HintCount[H_EQUIP_MISMATCH],HintCount[H_CANDIDATE_MISMATCH],
           HintCount[H_UNSTABLE],HintCount[H_FAULT]);
}
static void Pool_OnAttach(HMODULE hInst)
{
    HMODULE hostMod;
    unsigned blobLen;
    Nioh2InpU64 kernels[3];

    BuildPaths(hInst);

    if (IniInt("log", 1) == 0) g_logOn = 0;
    g_logVerbose = (IniInt("log", 1) >= 2) ? 1 : 0;
    g_mode = IniMode();                       /* ★ 先定档，后面所有日志才打得对 */
    /* 不论明细开关如何都打开汇总日志。 */
    if (g_logPath[0])
        g_log = CreateFileA(g_logPath, FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    LogFmt("[POOL] ===== Nioh2PoolPatch %s =====", POOL_VER);
    LogFmt("[POOL] asi=%s", g_dir);
    LogFmt("[POOL] ini=%s  mode=%s  log=%d (log=0 只关逐条明细，关键行与汇总照写)",
           g_ini, PoolModeName(g_mode), IniInt("log", 1));

    blobLen = Inp_PoolBlobLen();
    LogFmt("[POOL] blob=%u B (v3：9 dq 槽 = K0/K1/K2 + 6 出口, ALIGN 8)", blobLen);

    Inp_PoolSetLog(PoolLogSink);
    Nioh2Inp_SetLogSink(HandlerLogSink);
    /* 运行期间记录切段和阶段性计数。 */
    Nioh2Inp_SetTextSink(PoolTextSink);

    if (IniInt("enabled", 1) == 0) {
        LogFmt("[POOL] ini: enabled=0 ⇒ 不装钩（原生行为 100%% 不变）");
        return;
    }

    /* ② 白名单：off 载入 WL_INIT，其余模式载入 WL_ALL */
    {
        int n;
        Nioh2Inp_PoolSetWhitelistReady(0);
        if (!PoolModeUsesStrictTable(g_mode)) {
            n = Wl_InitTable(WL_INIT, WL_INIT_COUNT);

            LogFmt("[POOL] table=WL_INIT(%u) loaded=%d  <<< off: NI28 excludes 288E/DC6E/F8AC/AB6C key10", WL_INIT_COUNT, n);
        } else {
            n = Wl_InitTable(WL_ALL, WL_ALL_COUNT);
            LogFmt("[POOL] table=WL_ALL(%u) loaded=%d  <<< %s: 严格档（交集∩K2∩WL_INIT）",
                   WL_ALL_COUNT, n, PoolModeName(g_mode));
        }
        Nioh2Inp_PoolSetWhitelistReady(n > 0 ? 1 : 0);
        if (n <= 0) {
            LogFmt("[POOL] ★ 白名单为空 ⇒ 键 10/11 全部退回原逻辑（不会因为收敛把菜单收空）");
            return;
        }
    }

    /* ③ 作用域表（scope / scope12 两档启用判据；表本身总是报一下统计，便于核对） */
    LogFmt("[POOL] scope table: count=%u nonzero=%d  %s",
           WL_SCOPE_COUNT, Wl_ScopeNonZeroCount(),
           PoolModeUsesScope(g_mode) ? "(ACTIVE)" : "(inactive)");
    Nioh2Inp_SetScopeMode(PoolModeUsesScope(g_mode));

    /* ④ 宿主 exe 基址 */
    hostMod = GetModuleHandleA(NULL);
    LogFmt("[POOL] host base=0x%p", (void*)(size_t)hostMod);
    if (!hostMod) {
        LogFmt("[POOL] 拿不到宿主模块基址，放弃");
        return;
    }

    /* ⑤ 内核选择（★ v3 的单变量改动点：由 pool_mode.h 决定，site2 在 scope 档改用 scoped） */
    {
        extern void Nioh2Pool_KernelScoped(void);
        extern void Nioh2Pool_KernelPlain(void);
        Nioh2InpU64 scoped = (Nioh2InpU64)(size_t)&Nioh2Pool_KernelScoped;
        Nioh2InpU64 plain  = (Nioh2InpU64)(size_t)&Nioh2Pool_KernelPlain;
        int map[3];

        PoolModeKernelMap(g_mode, map);
        kernels[0] = map[0] ? scoped : plain;   /* site0 0xEA8DC6 建候选列表 */
        kernels[1] = map[1] ? scoped : plain;   /* site1 0x10203DE 数候选 */
        kernels[2] = map[2] ? scoped : plain;   /* site2 0x1030B95 存在性/渲染（v3：scope 档也收） */

        LogFmt("[POOL] kernels: site0=%s site1=%s site2=%s",
               map[0] ? "scoped" : "plain",
               map[1] ? "scoped" : "plain",
               map[2] ? "scoped" : "plain");
    }

    /* ⑥ 装钩 */
    g_installed = Inp_PoolInstall9((Nioh2InpU64)(size_t)hostMod, kernels);
    LogFmt("[POOL] install => %d (installed=%d, cave=0x%p, len=%u) err='%s'",
           g_installed, Inp_PoolInstalledCount(), Inp_PoolCavePtr(),
           Inp_PoolCaveLen(), Inp_PoolLastError());

    if (g_installed && Inp_PoolInstalledCount()==3 && g_mode==POOL_MODE_SCOPE) {
        int result=HintStart((unsigned char *)hostMod);
        LogFmt("[HINT] F296BC active=%d (1=on; other=keep original)",result);
    }
    LogFmt("[POOL] gen: %s", (g_mode == POOL_MODE_OFF) ? WL_GEN_INFO : WL_ALL_GEN_INFO);
}

static void Pool_OnDetach(void)
{
    const Nioh2InpStats* st = Nioh2Inp_Stats();

    LogFmt("[POOL] ---- detach ----");
    LogFmt("[POOL] stats key10: q=%lld accept=%lld fallback=%lld | key11: q=%lld accept=%lld fallback=%lld | other q=%lld | wl queries=%lld",
           st->qKey10, st->aKey10, st->fbKey10,
           st->qKey11, st->aKey11, st->fbKey11,
           st->qOther, st->wlQueries);

    /* ★ 上机读数：每个 (武器,段) 的候选数（= 被 ACCEPT 的不同技能号个数）
     * v3b：**保留**（万一真被调用也不冲突），但已不再是唯一出口 —— 见 Pool_ExitSnapshot。 */
    Nioh2Inp_TrackFlush();
    DumpMenuTable("at detach");

    if (st->qKey10 > 0 && st->aKey10 == 0)
        LogFmt("[POOL] ★ 键 10 被问过 %lld 次但一次都没 accept ⇒ 白名单/位图对不上，先看 ini 与表",
               st->qKey10);

    if (g_installed) Inp_PoolRestore();
    LogFmt("[POOL] restored, installed=%d", Inp_PoolInstalledCount());
    LogFmt("[POOL] ===== unloaded =====");

    if (g_log != INVALID_HANDLE_VALUE) { CloseHandle(g_log); g_log = INVALID_HANDLE_VALUE; }
}

/* ------------------------------------------------------------------------- */
/* v3b 缺陷 2 的第二层保障：进程正常退出时的收尾                              */
/* ------------------------------------------------------------------------- */
/* 退出阶段只记录汇总，不执行卸载。 */
static void Pool_ExitSnapshot(void)
{
    const Nioh2InpStats* st = Nioh2Inp_Stats();

    if (g_log == INVALID_HANDLE_VALUE) return;
    LogFmt("[POOL] ---- exit snapshot (v3b: 正常退出不给 detach 机会，这里补最后一刀) ----");
    LogFmt("[POOL] stats key10: q=%lld accept=%lld | key11: q=%lld accept=%lld | other q=%lld | wl queries=%lld",
           st->qKey10, st->aKey10, st->qKey11, st->aKey11, st->qOther, st->wlQueries);
    Nioh2Inp_TrackFlush();
    DumpMenuTable("at exit");
    LogFmt("[POOL] ===== exit snapshot end =====");
    FlushFileBuffers(g_log);
}

BOOL APIENTRY DllMain(HMODULE hInst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hInst);
        Pool_OnAttach(hInst);
        break;
    case DLL_PROCESS_DETACH:
        if (!reserved) HintStop();
        PrintHintCounts();
        if (!reserved) Pool_OnDetach();      /* reserved != NULL ⇒ 进程在退出，别再动代码段 */
        else           Pool_ExitSnapshot();  /* v3b：只读收尾（不 uninstall、不 CloseHandle） */
        break;
    }
    return TRUE;
}
