// ============================================================================
//  test_hook.c  --  离线验证「#A2 标签钩子」这条最容易出事的链路（不需要游戏）
//
//  分四段做，出问题能立刻定位在哪一段：
//    S0  裸调假块                     -> 证明假块本身对
//    S1  MinHook + 纯 C 直通 detour    -> 证明 trampoline（含 RIP 相对重定位）能用
//    S2  MinHook + 只保存/恢复的诊断桩  -> 证明「push/pop + jmp trampoline」栈操作对
//    S3  MinHook + 我们的汇编桩         -> 证明「命中 set rax ret / 未命中透明回跳」
//                                          + rcx/r8 哨兵不被破坏
//
//  假原生块契约：
//    edx = 行 id；rcx / r8 必须原样保留；用 ret 返回；首指令是 RIP 相对寻址。
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>

#include "MinHook.h"
#include "hde64.h"

extern void FakeNativeBlock(void);
extern void FakeJccBlock(void);
extern void FakeDetour_NoCall(void);
extern void Nioh2Menu_LabelDetour(void);

unsigned long long g_sentinel_rcx = 0;
unsigned long long g_sentinel_r8 = 0;
unsigned long long g_corrupt = 0;
unsigned long long g_nativeHits = 0;
unsigned long long g_origLabel2 = 0;
unsigned long long g_jccOut = 0;   /* FakeJccBlock 的输出指针 */                 /* 诊断桩用的 trampoline */
WCHAR g_nativeLabel[16] = { L'n', L'a', L't', L'i', L'v', L'e', 0 };
extern unsigned long long g_origLabel;               /* 定义在 Nioh2Menu.c，被汇编桩读 */

extern void  Nioh2Menu_TestInit(const char* logPath, const char* keyName, const char* label,
                                const unsigned* ids, int nIds);
extern void  Nioh2Menu_TestSetTakeover(int v);
extern void  Nioh2Menu_TestSetIdMode(int v);
extern void  Nioh2Menu_TestSetForceTake(int v);
extern void* Nioh2Menu_TestLabelPtr(void);

static int g_pass = 0, g_fail = 0;
static void Check(int cond, const char* what)
{
    if (cond) { ++g_pass; printf("  PASS  %s\n", what); }
    else      { ++g_fail; printf("  FAIL  %s\n", what); }
}

typedef void* (*Fn)(void* a1, unsigned id, void* a3);

static void* g_fn_tramp = 0;          /* 当前 trampoline，供纯 C 直通 detour 用 */

static void* WINAPI PlainDetour(void* a1, unsigned id, void* a3)
{
    return ((Fn)g_fn_tramp)(a1, id, a3);
}

static void DumpBytes(const char* tag, const void* p, int n)
{
    const unsigned char* b = (const unsigned char*)p;
    int i;
    printf("     %s @%p:", tag, p);
    for (i = 0; i < n; ++i) printf(" %02X", b[i]);
    printf("\n");
}

static LONG WINAPI Veh(EXCEPTION_POINTERS* ep)
{
    printf("     VEH: code=0x%08X addr=%p rsp=%p\n",
           (unsigned)ep->ExceptionRecord->ExceptionCode,
           ep->ExceptionRecord->ExceptionAddress,
           (void*)ep->ContextRecord->Rsp);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG ExFilter(EXCEPTION_POINTERS* ep)
{
    printf("     !! 异常 0x%08X @ %p\n", (unsigned)ep->ExceptionRecord->ExceptionCode,
           ep->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void* SafeCall(Fn f, void* a1, unsigned id, void* a3)
{
    __try { return f(a1, id, a3); }
    __except (ExFilter(GetExceptionInformation())) { return (void*)0xDEAD; }
}


/* ---------------------------------------------------------------------------
 *  S4 jcc rel8 重定位：证明 MinHook 能把 rel8 条件跳转搬到 trampoline
 * ------------------------------------------------------------------------- */
static void TestJccReloc(void)
{
    unsigned long long out = 0;
    void* r;
    MH_STATUS st;
    Fn fn = (Fn)(void*)&FakeJccBlock;

    printf("== S4 jcc rel8 重定位==\n");
    DumpBytes("假 jcc 块入口", (const void*)&FakeJccBlock, 16);
    g_jccOut = (unsigned long long)&out;

    out = 0xAAAAAAAAAAAAAAAAULL;
    r = SafeCall(fn, (void*)0, 0, 0);
    Check((unsigned long long)r == 0 && out == 0, "裸调 cond=0 -> *out=0 且返回 0");

    out = 0xAAAAAAAAAAAAAAAAULL;
    r = SafeCall(fn, (void*)1, 0, 0);
    Check((unsigned long long)r == 0xFFFFFFFCULL && out == 0xAAAAAAAAAAAAAAAAULL,
          "裸调 cond=1 -> 返回 -4 且 out 不变（jcc 走另一支）");

    st = MH_CreateHook((LPVOID)&FakeJccBlock, (LPVOID)PlainDetour, (LPVOID*)&g_fn_tramp);
    printf("     MH_CreateHook status=%d\n", (int)st);
    Check(st == MH_OK && g_fn_tramp != 0, "jcc 在 head 内时 MH_CreateHook 成功（jcc rel8 可重定位）");
    if (st != MH_OK) return;
    st = MH_EnableHook((LPVOID)&FakeJccBlock);
    Check(st == MH_OK, "MH_EnableHook 成功");
    DumpBytes("trampoline 前 16 字节", g_fn_tramp, 16);

    out = 0xAAAAAAAAAAAAAAAAULL;
    r = SafeCall(fn, (void*)0, 0, 0);
    Check((unsigned long long)r == 0 && out == 0, "经 trampoline cond=0 -> *out=0 且返回 0");

    out = 0xAAAAAAAAAAAAAAAAULL;
    r = SafeCall(fn, (void*)1, 0, 0);
    Check((unsigned long long)r == 0xFFFFFFFCULL && out == 0xAAAAAAAAAAAAAAAAULL,
          "经 trampoline cond=1 -> 返回 -4（jcc 重定位语义正确）");

    MH_DisableHook((LPVOID)&FakeJccBlock);
    MH_RemoveHook((LPVOID)&FakeJccBlock);
}

static void Unhook(void)
{
    MH_DisableHook((LPVOID)&FakeNativeBlock);
    MH_RemoveHook((LPVOID)&FakeNativeBlock);
}

int main(void)
{
    unsigned ids[1] = { 0x2C1339 };
    MH_STATUS st;
    Fn fn;
    void* r;
    void* ourLabel;
    unsigned long long hits0;

    AddVectoredExceptionHandler(1, Veh);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    Nioh2Menu_TestInit("test_hook.log", "DOWN_TRIANGLE", "TEST-LB+B", ids, 1);
    Nioh2Menu_TestSetTakeover(1);   /* 测试里要验证「命中就接管」这条路径 */
    Nioh2Menu_TestSetIdMode(1);     /* S3 走的是 id 白名单路径（地址判定在 test_menu T7/T9 覆盖） */
    Nioh2Menu_TestSetForceTake(1);  /* S3 要验证桩的接管路径（真实判定条件在 T9 覆盖） */
    ourLabel = Nioh2Menu_TestLabelPtr();

    g_sentinel_rcx = 0x1111222233334444ULL;
    g_sentinel_r8  = 0x5555666677778888ULL;

    fn = (Fn)(void*)&FakeNativeBlock;
    DumpBytes("假原生块入口", (const void*)&FakeNativeBlock, 16);



    printf("== S0 裸调假原生块（没装任何钩子）==\n");
    hits0 = g_nativeHits;
    r = fn((void*)g_sentinel_rcx, 0x1234, (void*)g_sentinel_r8);
    Check(g_corrupt == 0, "哨兵 rcx/r8 完好（假块自身逻辑对）");
    Check(g_nativeHits == hits0 + 1, "原生块被执行");
    Check(r == (void*)g_nativeLabel, "返回原生标签");

    st = MH_Initialize();
    Check(st == MH_OK || st == MH_ERROR_ALREADY_INITIALIZED, "MH_Initialize");

    printf("== S1 MinHook + 纯 C 直通 detour（只测 trampoline）==\n");
    st = MH_CreateHook((LPVOID)&FakeNativeBlock, (LPVOID)PlainDetour, (LPVOID*)&g_fn_tramp);
    printf("     MH_CreateHook status=%d\n", (int)st);
    Check(st == MH_OK && g_fn_tramp != 0, "MH_CreateHook 成功并拿到 trampoline");
    DumpBytes("trampoline 前 16 字节", g_fn_tramp, 16);
    st = MH_EnableHook((LPVOID)&FakeNativeBlock);
    Check(st == MH_OK, "MH_EnableHook 成功");
    DumpBytes("装钩后假块入口", (const void*)&FakeNativeBlock, 16);

    hits0 = g_nativeHits;
    r = SafeCall(fn, (void*)g_sentinel_rcx, 0x1234, (void*)g_sentinel_r8);
    Check(g_corrupt == 0, "直通 detour 后哨兵完好（RIP 相对重定位正确）");
    Check(g_nativeHits == hits0 + 1, "直通 detour 后原生块被执行");
    Check(r == (void*)g_nativeLabel, "直通 detour 后仍返回原生标签");
    Unhook();
    Check(1, "移除 S1 的钩子");

    printf("== S2 MinHook + 只保存/恢复的诊断桩（栈操作）==\n");
    st = MH_CreateHook((LPVOID)&FakeNativeBlock, (LPVOID)&FakeDetour_NoCall, (LPVOID*)&g_origLabel2);
    Check(st == MH_OK && g_origLabel2 != 0, "MH_CreateHook 成功");
    st = MH_EnableHook((LPVOID)&FakeNativeBlock);
    Check(st == MH_OK, "MH_EnableHook 成功");
    hits0 = g_nativeHits;
    r = SafeCall(fn, (void*)g_sentinel_rcx, 0x1234, (void*)g_sentinel_r8);
    Check(g_corrupt == 0, "哨兵 rcx/r8 经诊断桩后完好");
    Check(g_nativeHits == hits0 + 1, "原生块被执行");
    Check(r == (void*)g_nativeLabel, "返回原生标签");
    Unhook();
    Check(1, "移除 S2 的钩子");

    printf("== S3 MinHook + 我们的汇编桩（被测对象）==\n");
    g_origLabel = 0;
    st = MH_CreateHook((LPVOID)&FakeNativeBlock, (LPVOID)&Nioh2Menu_LabelDetour, (LPVOID*)&g_origLabel);
    printf("     MH_CreateHook status=%d trampoline=0x%llx\n", (int)st, g_origLabel);
    Check(st == MH_OK && g_origLabel != 0, "在汇编桩上 MH_CreateHook 成功");
    st = MH_EnableHook((LPVOID)&FakeNativeBlock);
    Check(st == MH_OK, "MH_EnableHook 成功");
    DumpBytes("汇编桩入口", (const void*)&Nioh2Menu_LabelDetour, 64);

    printf("== S3a 未命中 id（必须透明穿到原生块）==\n");
    hits0 = g_nativeHits;
    r = SafeCall(fn, (void*)g_sentinel_rcx, 0x1234, (void*)g_sentinel_r8);
    Check(g_corrupt == 0, "哨兵 rcx/r8 经汇编桩后完好（未命中路径透明）");
    Check(g_nativeHits == hits0 + 1, "原生块确实执行了");
    Check(r == (void*)g_nativeLabel, "返回原生标签");

    printf("== S3b 未命中 id（原生返回空）==\n");
    hits0 = g_nativeHits;
    r = SafeCall(fn, (void*)g_sentinel_rcx, 0x40, (void*)g_sentinel_r8);
    Check(g_corrupt == 0, "哨兵仍完好");
    Check(g_nativeHits == hits0 + 1, "原生块执行");
    Check(r == (void*)0, "原生返回空指针");

    printf("== S3c 命中 config 里的 id（返回我们的标签，不进原生块）==\n");
    hits0 = g_nativeHits;
    r = SafeCall(fn, (void*)g_sentinel_rcx, 0x2C1339, (void*)g_sentinel_r8);
    Check(r == ourLabel, "返回我们自己的 UTF-16 标签");
    Check(g_nativeHits == hits0, "没有进入原生块（走 set rax + ret）");
    if (r == ourLabel) printf("     我们标签首字符 = U+%04X\n", (unsigned)((WCHAR*)r)[0]);

    printf("== S3d 多次调用计数 ==\n");
    hits0 = g_nativeHits;
    SafeCall(fn, (void*)g_sentinel_rcx, 0x40, (void*)g_sentinel_r8);
    SafeCall(fn, (void*)g_sentinel_rcx, 0x2C1339, (void*)g_sentinel_r8);
    SafeCall(fn, (void*)g_sentinel_rcx, 0x41, (void*)g_sentinel_r8);
    Check(g_nativeHits == hits0 + 2, "3 次调用里 2 次进原生、1 次被我们接管");
    Check(g_corrupt == 0, "全程没有触发『寄存器被破坏』坏路径");

    TestJccReloc();

    printf("\n结果: PASS %d / FAIL %d\n", g_pass, g_fail);
    Unhook();
    return g_fail;
}
