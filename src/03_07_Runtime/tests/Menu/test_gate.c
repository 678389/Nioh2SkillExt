/* Active menu version gate on synthetic memory only. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int      Nioh2Menu_TestSetBase(unsigned long long base, unsigned long long size);
int      Nioh2Menu_TestGateEntry(void);
int      Nioh2Menu_TestGateLabel(void);
unsigned Nioh2Menu_TestEntryRva(void);
unsigned Nioh2Menu_TestLabelRva(void);
int      Nioh2Menu_TestPrologueCopy(unsigned char* dst, unsigned cap);
unsigned Nioh2Menu_TestPrologueLen(int which);

static int g_pass = 0, g_fail = 0;

static void RC(int ok, const char* what)
{
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) ++g_pass; else ++g_fail;
}

int main(void)
{
    unsigned entryRva = Nioh2Menu_TestEntryRva();
    unsigned labelRva = Nioh2Menu_TestLabelRva();
    unsigned entryLen = Nioh2Menu_TestPrologueLen(0);
    unsigned labelLen = Nioh2Menu_TestPrologueLen(1);
    unsigned char tab[64];
    unsigned long long span = (unsigned long long)(labelRva - entryRva) + labelLen + 0x1000ull;
    unsigned char* buf;
    unsigned char* pEntry;
    unsigned char* pLabel;
    int n, i, same;

    printf("== C0 前置：prologue 表自洽 ==\n");
    n = Nioh2Menu_TestPrologueCopy(tab, sizeof(tab));
    RC(n == (int)(entryLen + labelLen), "prologue 表可读出，长度一致");
    RC(entryLen == 10u && labelLen == 9u, "entry 10B / label 9B");
    RC(tab[0] == 0x4C && tab[1] == 0x8B && tab[2] == 0x01, "entry 首三字节 4C 8B 01（mov r8,[rcx]）");
    RC(tab[entryLen + 0] == 0x44 && tab[entryLen + 1] == 0x8B, "label 首二字节 44 8B（mov r8d,edx）");

    printf("== C1 假 exe：明文形态（原版 prologue 就在内存里）==\n");
    buf = (unsigned char*)VirtualAlloc(0, span, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) { printf("  [FATAL] VirtualAlloc 失败 %lu\n", GetLastError()); return 2; }
    pEntry = buf;
    pLabel = buf + (labelRva - entryRva);
    for (i = 0; (unsigned)i < entryLen; ++i) pEntry[i] = tab[i];
    for (i = 0; (unsigned)i < labelLen; ++i) pLabel[i] = tab[entryLen + i];

    /* 让 g_base + rva 正好落在这块假内存上 */
    Nioh2Menu_TestSetBase((unsigned long long)buf - (unsigned long long)entryRva, span + entryRva);
    RC(Nioh2Menu_TestGateEntry() == 1, "明文形态：主入口 prologue 命中 → 可以装钩（v1.0 判据在此为假）");
    RC(Nioh2Menu_TestGateLabel() == 1, "明文形态：标签块 prologue 命中 → 可以装钩");

    printf("== C2 密文形态（模拟 SteamStub 解密前 / 别的版本）==\n");
    pEntry[0] ^= 1;
    RC(Nioh2Menu_TestGateEntry() == 0, "密文形态：主入口拒绝装钩（不盲装）");
    pLabel[0] ^= 1;
    RC(Nioh2Menu_TestGateLabel() == 0, "密文形态：标签块拒绝装钩");

    printf("== C3 还原（幂等，无残留状态）==\n");
    for (i = 0; (unsigned)i < entryLen; ++i) pEntry[i] = tab[i];
    for (i = 0; (unsigned)i < labelLen; ++i) pLabel[i] = tab[entryLen + i];
    RC(Nioh2Menu_TestGateEntry() == 1, "还原后主入口重新命中");
    RC(Nioh2Menu_TestGateLabel() == 1, "还原后标签块重新命中");

    same = memcmp(pEntry,tab,entryLen)==0;
    RC(same,"restored entry bytes");
    printf("== C5 内存被释放后（TOCTOU / 基址取错）==\n");
    VirtualFree(buf, 0, MEM_RELEASE);
    RC(Nioh2Menu_TestGateEntry() == -1, "释放后主入口报「不可读」→ 拒绝装钩，不崩");

    printf("== C6 基址为 0（DllMain 早期取不到模块）==\n");
    Nioh2Menu_TestSetBase(0, 0);
    RC(Nioh2Menu_TestGateEntry() == -1, "基址为 0 时报不可读，不崩");

    printf("\n结果: PASS %d / FAIL %d\n", g_pass, g_fail);
    printf("[gate] verdict: %s\n", g_fail ? "FAILED" : "ALL PASS");
    return g_fail ? 1 : 0;
}
