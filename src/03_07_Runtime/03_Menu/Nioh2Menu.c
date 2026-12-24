// MenuLog1. Expand a cloned menu and resolve its additional row labels.
// Startup diagnostics retain historical addresses. For v1.1.0 use the
// constants below and the sites selected by InstallHooks.
// Set detail 1 before startup to enable per-call diagnostics.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>

#include "MinHook.h"
#include "hde64.h"

// ------------------------------------------------------------------- 常量 ----
#define RVA_MENU_ENTRY    0x1021280u     // #4 菜单对象入口
// 2026-10-27 键别名（E4）：让我们的键（默认 11 = DOWN_TRIANGLE）借用某个原生键的归属
#define RVA_GATE          0x1030B10u     // 技能可用性判定 (武器, 架势类型, 键) -> bool
#define RVA_ROWVAL        0x10201F0u     // 行取值 (idx, type, key) -> u16
#define RVA_LABEL_BLOCK   0x1152330u     // #5 行标签处理入口
#define RVA_MENU_BLOCK    0x4084A0u      // 【对照】旧文档那个"伪 RVA"，只做探针与对照实验
#define RVA_MENU_BLOCK_ALT 0x4084A1u     // 【对照】它的 +1（预期 MinHook 能装 ⇒ 证明是边界问题）
#define RVA_LABEL_FUNC    0u             // 0 = 不装 A3（原先那个 0x454620 也是伪 RVA）

#define WIN_LO_DEFAULT    0xEA0000u      // 调用者区间（换 build 要重测）
#define WIN_HI_DEFAULT    0xF30000u

#define MENU_SIZE         0x470u
#define MENU_RC_OFF       0x468u
#define RC_GROUPCNT_OFF   0x04u
#define RC_TOTALROW_OFF   0x08u
#define RC_GROUPS_OFF     0x18u
#define GRP_SIZE          0x18u
#define GRP_NAME_OFF      0x00u
#define GRP_ROWS_OFF      0x08u
#define GRP_CNT_OFF       0x10u
#define ROW_SIZE          0x10u
#define MAX_WEAPON        0xEu           // >0xE 的 weaponType 直接放行（AL §1.5）

#define MAX_KEYS          3
#define KEYNAMEMAX        40
#define MAX_IDS           32
#define MAX_GROUPS        8
#define LOGBUF            2048
#define PATHBUF           512
#define CFGMAX            (64 * 1024)

// ------------------------------------------------------------------ 小工具 ----
typedef struct { char s[LOGBUF]; int n; } LB;

static HANDLE g_hLog = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_lock;
static int g_lockOk = 0;

static char  g_logPath[PATHBUF];
static char  g_cfgPath[PATHBUF];
static char  g_selfPath[PATHBUF];
static char  g_exePath[PATHBUF];

static unsigned long long g_base = 0;      // nioh2.exe 模块基址
static unsigned long long g_modSize = 0;

static void BReset(LB* b) { b->n = 0; b->s[0] = 0; }
static void BCh(LB* b, char c) { if (b->n < LOGBUF - 2) { b->s[b->n++] = c; b->s[b->n] = 0; } }
static void BStr(LB* b, const char* s) { if (!s) s = "(null)"; while (*s) BCh(b, *s++); }

static void BU64(LB* b, unsigned long long v)
{
    char t[24]; int i = 0;
    if (!v) { BCh(b, '0'); return; }
    while (v) { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (i) BCh(b, t[--i]);
}

static void BHex(LB* b, unsigned long long v)
{
    static const char* H = "0123456789ABCDEF";
    char t[20]; int i = 0;
    if (!v) { BCh(b, '0'); return; }
    while (v) { t[i++] = H[v & 0xF]; v >>= 4; }
    while (i) BCh(b, t[--i]);
}

static void BStamp(LB* b)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    BCh(b, '[');
    if (st.wHour < 10) BCh(b, '0');
    BU64(b, st.wHour); BCh(b, ':');
    if (st.wMinute < 10) BCh(b, '0');
    BU64(b, st.wMinute); BCh(b, ':');
    if (st.wSecond < 10) BCh(b, '0');
    BU64(b, st.wSecond); BStr(b, "] ");
}

static void WriteAll(HANDLE h, const char* p, int n)
{
    DWORD w = 0;
    while (n > 0)
    {
        if (!WriteFile(h, p, (DWORD)n, &w, 0) || w == 0) return;
        p += w; n -= (int)w;
    }
    FlushFileBuffers(h);
}

static void FlushLB(LB* b, HANDLE h)
{
    BStr(b, "\r\n");
    if (h == INVALID_HANDLE_VALUE) return;
    if (g_lockOk) EnterCriticalSection(&g_lock);
    WriteAll(h, b->s, b->n);
    if (g_lockOk) LeaveCriticalSection(&g_lock);
}

// 与 P1 skill_writer.c 的 LogF 同格式：%s %u %d %x %p %c %%
static void LogF(const char* fmt, ...)
{
    LB b; va_list ap; int wide;
    BReset(&b); BStamp(&b);
    va_start(ap, fmt);
    while (*fmt)
    {
        if (*fmt != '%') { BCh(&b, *fmt++); continue; }
        ++fmt; wide = 0;
        while (*fmt == 'l' || *fmt == 'z') { ++wide; ++fmt; }
        switch (*fmt)
        {
        case 's': { const char* s = va_arg(ap, const char*); BStr(&b, s ? s : "(null)"); break; }
        case 'd':
            if (wide >= 1) { long long v = va_arg(ap, long long); if (v < 0) { BCh(&b, '-'); v = -v; } BU64(&b, (unsigned long long)v); }
            else { int v = va_arg(ap, int); if (v < 0) { BCh(&b, '-'); v = -v; } BU64(&b, (unsigned long long)v); }
            break;
        case 'u':
            if (wide >= 1) BU64(&b, va_arg(ap, unsigned long long));
            else BU64(&b, (unsigned long long)va_arg(ap, unsigned int));
            break;
        case 'x':
            /* v1.0.1：不再自动加 "0x" —— 调用处本来就写成 "0x%x"，v1.0 日志因此全篇
               "0x0x1021280"。%p 仍自动带前缀（调用处一律裸写 %p）。 */
            if (wide >= 1) BHex(&b, va_arg(ap, unsigned long long));
            else BHex(&b, (unsigned long long)va_arg(ap, unsigned int));
            break;
        case 'p': BStr(&b, "0x"); BHex(&b, (unsigned long long)va_arg(ap, void*)); break;
        case 'c': BCh(&b, (char)va_arg(ap, int)); break;
        case '%': BCh(&b, '%'); break;
        case 0: --fmt; break;
        default: BCh(&b, '%'); BCh(&b, *fmt); break;
        }
        if (*fmt) ++fmt;
    }
    va_end(ap);
    FlushLB(&b, g_hLog);
}

static void CopyStr(char* d, const char* s) { while ((*d++ = *s++) != 0) { } }
static void AppendStr(char* d, const char* s) { while (*d) ++d; while ((*d++ = *s++) != 0) { } }
static void StripExt(char* p) { int i = 0, last = -1; while (p[i]) { if (p[i] == '.') last = i; ++i; } if (last >= 0) p[last] = 0; }

static int StrLen(const char* s) { int n = 0; while (s[n]) ++n; return n; }

static void MemCpy(void* d, const void* s, unsigned long long n)
{
    unsigned char* dd = (unsigned char*)d;
    const unsigned char* ss = (const unsigned char*)s;
    while (n--) *dd++ = *ss++;
}

static int MemEq(const void* a, const void* b, unsigned long long n)
{
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    unsigned long long i;
    for (i = 0; i < n; ++i) if (x[i] != y[i]) return 0;
    return 1;
}

static int IsReadable(const void* p, unsigned long long n)
{
    MEMORY_BASIC_INFORMATION mbi;
    unsigned long long cur = (unsigned long long)p;
    unsigned long long end = cur + n;
    int guard = 0;

    if (!p || !n) return 0;
    while (cur < end && guard++ < 64)
    {
        SIZE_T got = VirtualQuery((LPCVOID)cur, &mbi, sizeof(mbi));
        if (got != sizeof(mbi)) return 0;
        if (mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
        cur = (unsigned long long)mbi.BaseAddress + mbi.RegionSize;
    }
    return cur >= end;
}

// ------------------------------------------------- 指针形状闸 / 安全读（2026-10-29）
// 【为什么加这一层】实机 AV：0xc0000005 @ RVA 0x69A6 = `4C 8B 67 08`（mov r12,[rdi+8]），
// 函数 MenuLabelProbe2（.pdata 0x68F0..0x6C96）。崩溃点就在上面 IsReadable 判定**之后**
// 的那一句 mov —— 说明「VirtualQuery 判可读」≠「真读得到」。两种成因都要挡：
//   ① TOCTOU / 多线程：菜单重建时对象在 VirtualQuery 与 mov 之间被回收；
//   ② rdi 来自非菜单调用点（实机 LBL #17 起 rdi=0x1E8CC435380，+0x08=0x200000041，
//      +0x00 像 .rdata vtable ⇒ 根本不是行对象）。
// 对策三件套（本文件下面依次用到）：
//   IsCanonUserPtr  —— 规范用户态指针 + 8 字节对齐（不解引用，纯算术）
//   InGameImage     —— 值是否落在 nioh2.exe 映像内（g_base/g_modSize 已知）
//   SafeReadQword   —— IsReadable + SEH 双保险的 qword 读（真正解引用只走这里）
static int IsCanonUserPtr(unsigned long long v)
{
    return (v >= 0x10000ull) && (v < 0x0000800000000000ull) && ((v & 7ull) == 0ull);
}

// v 是否落在 nioh2.exe 映像内（.text/.rdata/.data 统吃；基址未取到的离线自检恒 0）
static int InGameImage(unsigned long long v)
{
    if (!g_base || !g_modSize) return 0;
    return (v >= g_base) && (v < (g_base + g_modSize));
}

// 读一个 qword：IsReadable 先探，SEH 再兜底（这样"判了可读却 AV"的 TOCTOU 也能收住）。
// 失败返回 0 且 *ok = 0；ok 可传 NULL。
static unsigned long long SafeReadQword(unsigned long long p, int* ok)
{
    unsigned long long v = 0;
    int good = 0;

    __try
    {
        if (IsReadable((void*)p, sizeof(unsigned long long)))
        {
            v = *(unsigned long long*)p;
            good = 1;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        v = 0;
        good = 0;
    }
    if (ok) *ok = good;
    return v;
}

// 读一个 NUL 结尾的串并与 s 比较（只读 len+1 字节，避免越过串尾读到未映射页）
static int NameIs(unsigned long long p, const char* s)
{
    int i, n = StrLen(s);
    if (!p) return 0;
    if (!IsReadable((void*)p, (unsigned long long)n + 1)) return 0;
    for (i = 0; i < n; ++i)
    {
        if (*(const char*)(p + (unsigned long long)i) != s[i]) return 0;
    }
    return *(const char*)(p + (unsigned long long)n) == 0;
}

// ---------------------------------------------------------------- 行字节 dump --
// 一个 ROW 只有 0x10 字节：{+0x00 A, +0x08 B}，两个都是字符串指针（见 dec_menu.c 里
// handler 追加行时只写这 4 个 qword）。所以 dump 必须把指针**和它指向的串**一起打，
// 否则看不出 A/B 到底是什么。
static void DumpStrAt(const char* tag, unsigned long long p)
{
    unsigned char buf[64];
    int i, n = 0, wide = 0;
    LB lb;

    if (!p) { LogF("%s = NULL", tag); return; }
    if (!IsReadable((void*)p, 8)) { LogF("%s = 0x%llx（不可读）", tag, p); return; }
    while (n < 63 && IsReadable((void*)(p + (unsigned long long)n), 1))
    {
        buf[n] = *(unsigned char*)(p + (unsigned long long)n);
        if (buf[n] == 0) break;
        ++n;
    }
    buf[n] = 0;

    BReset(&lb);
    BStr(&lb, tag); BStr(&lb, " = 0x"); BHex(&lb, p);
    BStr(&lb, "  bytes:");
    for (i = 0; i < n && i < 24; ++i) { BStr(&lb, " "); if (buf[i] < 0x10) BStr(&lb, "0"); BHex(&lb, buf[i]); }
    FlushLB(&lb, g_hLog);

    /* UTF-16LE？前两字节 b1==0 且 b0 是 ASCII 可打印 */
    if (n >= 4 && buf[1] == 0 && buf[3] == 0) wide = 1;
    BReset(&lb);
    BStr(&lb, wide ? "      utf16: \"" : "      ansi : \"");
    if (wide)
    {
        for (i = 0; i + 1 < n && i < 40; i += 2)
        {
            unsigned cp = (unsigned)buf[i] | ((unsigned)buf[i + 1] << 8);
            if (cp == 0) break;
            if (cp < 0x20 || cp == 0x7F) BCh(&lb, '.');
            else if (cp < 0x80) BCh(&lb, (char)cp);
            else BStr(&lb, "?");
        }
    }
    else
    {
        for (i = 0; i < n && i < 40; ++i)
            BCh(&lb, (buf[i] >= 0x20 && buf[i] < 0x7F) ? (char)buf[i] : '.');
    }
    BStr(&lb, "\"");
    FlushLB(&lb, g_hLog);
}

static void DumpRow(const char* tag, unsigned long long row)
{
    unsigned long long a, b;
    LB lb;

    if (!row) { LogF("%s 行=NULL", tag); return; }
    if (!IsReadable((void*)row, ROW_SIZE)) { LogF("%s 行=0x%llx（不可读）", tag, row); return; }
    a = *(unsigned long long*)(row + 0x00);
    b = *(unsigned long long*)(row + 0x08);

    BReset(&lb);
    BStr(&lb, tag); BStr(&lb, " 行=0x"); BHex(&lb, row);
    BStr(&lb, "  [+00]=0x"); BHex(&lb, a);
    BStr(&lb, "  [+08]=0x"); BHex(&lb, b);
    FlushLB(&lb, g_hLog);
    DumpStrAt("        [+00] 串", a);
    DumpStrAt("        [+08] 串", b);
}

// ================================================================== 配置 =====
static char  g_keyName[MAX_KEYS][KEYNAMEMAX];
static int   g_nKeys = 0;
static int   g_allowDup = 0;   // 2026-10-27 实验开关：1=跳过幂等闸，允许与原生行重复 key
static int   g_aliasOn = 1;    // 2026-10-27 键别名：1=让目标键借用原生键的归属（配置 alias 可改）
static int   g_aliasTarget = 11;   // 目标键：DOWN_TRIANGLE 的键索引
static int   g_aliasSource = 6;    // 借用键：LAST_TRIANGLE（原生在用的键）
static void* g_keyPtr[MAX_KEYS];

static char  g_labelUtf8[128];
static WCHAR g_labelW[128];

static unsigned g_ids[MAX_IDS];
static int      g_nIds = 0;

static unsigned g_winLo = WIN_LO_DEFAULT, g_winHi = WIN_HI_DEFAULT;
static int      g_winSet = 1;
static int      g_disabled = 0;
// Only set during LoadConfig, before publishing any hook. Do not defer the
// check to LogF: that would keep diagnostic reads, string walks and formatting.
static int      g_detail = 0;

// v2：钩点/探针全部可在配置里改（下轮想试别的 RVA 不用重编）
static unsigned g_rvaEntry   = RVA_MENU_ENTRY;   // 主钩：菜单对象相关函数入口
static unsigned g_rvaLabel   = RVA_LABEL_BLOCK;  // 0x4548CC（观察/可选接管）
static unsigned g_rvaLabelFn = RVA_LABEL_FUNC;   // 0x454620（该块所属函数入口，观察）
static int      g_sniff      = 1;                // 是否做「菜单对象内存嗅探」
static int      g_takeover   = 1;                // 标签块是否允许接管（默认 1；命中「我们的行」才真接管）
static int      g_dumpRow    = 0;
static int      g_dumpCount  = 0;
static unsigned g_lbRowId     = 0x32E139u;        // 「左列提示文本」的 edx（实机确认）；右列槽名是 0x1F8931，别搞反
static int      g_forceTake   = 0;                // 仅离线单测用：无条件接管（运行时恒 0）
static int      g_allowUnknown = 0;               // 1.0.1：prologue 不匹配也硬装（默认 0 安全拒绝）

// ---- 标签块「调用点白名单」（2026-10-29 修 AV 的治本一条）--------------------
// 只有这两个 edx 是实机上认得、确认与「行标签」有关的调用点；其余 edx 一律直接尾调
// 原生，一个字段都不读（现在 take==0 也会走完全部 dump ⇒ 白担风险）。
// 实机崩溃前 #17..#20 的 edx = 0x27FC9B / 0x34E7D4 / 0x3D0A77 / 0x34E7D4 全不在表内，
// 本该在入口就早退。
// ★ 以后要加调用点：只往下面数组里加一项 + 同步改大小断言数字，别写 if 链。
#define LB_ID_LEFT_HINT   0x32E139u    // 左列提示文本（我们接管的就是这一次）
#define LB_ID_RIGHT_SLOT  0x1F8931u    // 右列武技槽名（只观察，不接管）
static const unsigned g_labelIdWhitelist[] = { LB_ID_LEFT_HINT, LB_ID_RIGHT_SLOT };
#define LABEL_ID_WL_COUNT 2u
// 编译期大小断言：数组项数与 LABEL_ID_WL_COUNT 不一致时直接编不过（防止"加了忘改"）
typedef char g_labelIdWhitelist_size_assert[
    ((sizeof(g_labelIdWhitelist) / sizeof(g_labelIdWhitelist[0])) == LABEL_ID_WL_COUNT) ? 1 : -1];

static int IsKnownLabelId(unsigned id)
{
    unsigned i;
    for (i = 0; i < LABEL_ID_WL_COUNT; ++i)
        if (g_labelIdWhitelist[i] == id) return 1;
    if (g_lbRowId == id) return 1;   // 配置里 lbrowid 覆盖成别的值时，它也算白名单
    return 0;
}
static int      g_dumpNative  = 0;                // 1 = 接管前先调原体，把原生返回串 dump 出来（默认 0）
static int      g_nativeDumpLeft = 8;             // 只 dump 前 8 次（避免每帧都执行原体）
unsigned long long g_nativeRet = 0;   /* 汇编桩写、C 侧读（要导出符号） */                // 1 = 加行时把「原生行 / 我们的行」字节 dump 进日志
static int      g_idMode     = 0;                // 1 = 也接受按 id 白名单接管（默认 0，只认地址）

static int ParseUInt(const char* s, unsigned* out)
{
    unsigned long long v = 0;
    int base = 10, any = 0;
    if (!s || !*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    while (*s == ' ' || *s == '\t') ++s;
    while (*s)
    {
        int d;
        char c = *s++;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * (unsigned long long)base + (unsigned long long)d;
        if (v > 0xFFFFFFFFULL) v = 0xFFFFFFFFULL;
        any = 1;
    }
    if (!any) return 0;
    *out = (unsigned)v;
    return 1;
}

static int IdMapped(unsigned id)
{
    int i;
    for (i = 0; i < g_nIds; ++i) if (g_ids[i] == id) return 1;
    return 0;
}

// UTF-8（失败退回 ANSI）-> UTF-16
static void BuildLabel(void)
{
    int n;
    g_labelW[0] = 0;
    n = MultiByteToWideChar(CP_UTF8, 0, g_labelUtf8, -1, g_labelW, 120);
    if (n <= 0)
    {
        n = MultiByteToWideChar(CP_ACP, 0, g_labelUtf8, -1, g_labelW, 120);
        if (n <= 0) { g_labelW[0] = L'?'; g_labelW[1] = 0; }
    }
}

static void ConfigDefaults(void)
{
    g_nKeys = 1;
    CopyStr(g_keyName[0], "DOWN_TRIANGLE");
    g_nIds = 3;
    g_ids[0] = 0x2C1339; g_ids[1] = 0x32E138; g_ids[2] = 0x32E139;
    CopyStr(g_labelUtf8, "LB + B（防御中 B）");
    g_winLo = WIN_LO_DEFAULT; g_winHi = WIN_HI_DEFAULT; g_winSet = 1;
    g_disabled = 0;
}

static int LoadConfigRaw(char* buf, int cap)
{
    HANDLE h;
    DWORD got = 0;
    int n;
    h = CreateFileA(g_cfgPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(h, buf, (DWORD)cap - 1, &got, 0)) got = 0;
    CloseHandle(h);
    n = (int)got;
    buf[n] = 0;
    if (n >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
    {
        int i;
        for (i = 3; i <= n; ++i) buf[i - 3] = buf[i];
        n -= 3;
    }
    return n;
}

static void TrimTail(char* s)
{
    int i = 0;
    while (s[i]) ++i;
    while (i > 0 && (s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\r' || s[i - 1] == '\n')) s[--i] = 0;
}

static void LoadConfig(void)
{
    static char buf[CFGMAX];
    int n, line = 0, pos = 0;

    ConfigDefaults();
    g_detail = 0;

    n = LoadConfigRaw(buf, CFGMAX);
    if (n <= 0)
    {
        LogF("配置未找到（%s），使用内建默认值", g_cfgPath);
        BuildLabel();
        return;
    }
    LogF("读取配置 %s (%d 字节)", g_cfgPath, n);

    g_nKeys = 0; g_nIds = 0;
    while (pos < n)
    {
        char* p = buf + pos;
        char* end = p;
        char* q;
        char cmd[24];
        int cl = 0;
        ++line;

        while (end < buf + n && *end != '\n') ++end;
        *end = 0;
        pos = (int)(end - buf) + 1;

        q = p;
        while (*q == ' ' || *q == '\t') ++q;
        if (*q == 0 || *q == '#' || *q == '\r' || *q == ';') continue;

        while (*q && *q != ' ' && *q != '\t' && cl < (int)sizeof(cmd) - 1) cmd[cl++] = *q++;
        cmd[cl] = 0;
        while (*q == ' ' || *q == '\t') ++q;
        TrimTail(q);

        if (cl == 6 && MemEq(cmd, "detail", 6))
        {
            g_detail = q[0] == '1' && q[1] == 0;
            if (!g_detail && !(q[0] == '0' && q[1] == 0))
                LogF("第 %d 行 detail 仅接受 0 或 1，本次关闭", line);
        }
        else if (cmd[0] == 'k' && cmd[1] == 'e' && cmd[2] == 'y' && cmd[3] == 0)
        {
            if (g_nKeys < MAX_KEYS && *q)
            {
                int i;
                for (i = 0; i < KEYNAMEMAX - 1 && q[i]; ++i) g_keyName[g_nKeys][i] = q[i];
                g_keyName[g_nKeys][i] = 0;
                LogF("  key[%d] = %s", g_nKeys, g_keyName[g_nKeys]);
                ++g_nKeys;
            }
            else LogF("第 %d 行 key 解析失败（已满 %d 条或名字为空）", line, MAX_KEYS);
        }
        else if (cmd[0] == 'a' && cmd[1] == 'l' && cmd[2] == 'l' && cmd[3] == 'o')
        {
            // allowdup 1 = 跳过幂等闸（实验用：允许与原生行重复 key）
            g_allowDup = (*q != '0' && *q != 0);
            LogF("  allowdup = %d（1=跳过幂等闸，允许与原生行重复 key）", g_allowDup);
        }
        else if (cmd[0] == 'a' && cmd[1] == 'l' && cmd[2] == 'i' && cmd[3] == 'a')
        {
            // alias <目标键> <借用键> ：目标键借用原生键的归属（默认 11 6）
            unsigned a = 0, b = 0;
            char* q2 = q;
            if (ParseUInt(q2, &a))
            {
                while (*q2 == ' ' || *q2 == '\t') ++q2;
                while (*q2 && *q2 != ' ' && *q2 != '\t') ++q2;
                while (*q2 == ' ' || *q2 == '\t') ++q2;
                if (ParseUInt(q2, &b) && a < 33 && b < 33)
                {
                    g_aliasTarget = (int)a; g_aliasSource = (int)b; g_aliasOn = 1;
                    LogF("  alias = %u -> %u（目标键借用原生键的归属）", a, b);
                }
                else LogF("第 %d 行 alias 解析失败（需要两个 0..32 的数）", line);
            }
            else LogF("第 %d 行 alias 解析失败", line);
        }
        else if (cmd[0] == 'l' && cmd[1] == 'a' && cmd[2] == 'b' && cmd[3] == 'e' && cmd[4] == 'l' && cmd[5] == 0)
        {
            int i;
            for (i = 0; i < (int)sizeof(g_labelUtf8) - 1 && q[i]; ++i) g_labelUtf8[i] = q[i];
            g_labelUtf8[i] = 0;
            LogF("  label = %s", g_labelUtf8);
        }
        else if (cmd[0] == 'i' && cmd[1] == 'd' && cmd[2] == 0)
        {
            unsigned v;
            if (ParseUInt(q, &v) && g_nIds < MAX_IDS)
            {
                g_ids[g_nIds++] = v;
                LogF("  id[%d] = 0x%x", g_nIds - 1, v);
            }
            else LogF("第 %d 行 id 解析失败: %s", line, q);
        }
        else if (cmd[0] == 'r' && cmd[1] == 'a' && cmd[2] == 'n' && cmd[3] == 'g' && cmd[4] == 'e' && cmd[5] == 0)
        {
            if (q[0] == 'o' && q[1] == 'f' && q[2] == 'f')
            {
                g_winSet = 0;
                LogF("  range = off（关闭调用者区间闸，只靠 schema 闸保护）");
            }
            else
            {
                char* sp = q;
                unsigned lo, hi;
                while (*sp && *sp != ' ' && *sp != '\t') ++sp;
                if (*sp) { *sp++ = 0; while (*sp == ' ' || *sp == '\t') ++sp; }
                if (ParseUInt(q, &lo) && ParseUInt(sp, &hi) && lo < hi)
                {
                    g_winLo = lo; g_winHi = hi; g_winSet = 1;
                    LogF("  range = [0x%x, 0x%x)", lo, hi);
                }
                else LogF("第 %d 行 range 解析失败", line);
            }
        }
        else if (cmd[0] == 'd' && cmd[1] == 'i' && cmd[2] == 's' && cmd[3] == 'a' && cmd[4] == 'b' &&
                 cmd[5] == 'l' && cmd[6] == 'e' && cmd[7] == 0)
        {
            unsigned v = 1;
            ParseUInt(q, &v);
            g_disabled = (v != 0);
            LogF("  disable = %d", g_disabled);
        }
        else if (cmd[0] == 'l' && cmd[1] == 'b' && cmd[2] == 'r' && cmd[3] == 'o' && cmd[4] == 'w' &&
                 cmd[5] == 'i' && cmd[6] == 'd' && cmd[7] == 0)
        {
            unsigned v;
            if (ParseUInt(q, &v)) { g_lbRowId = v; LogF("  lbrowid = 0x%x（左列提示文本的 edx）", v); }
            else LogF("第 %d 行 lbrowid 解析失败: %s", line, q);
        }
        else if (cmd[0] == 'd' && cmd[1] == 'u' && cmd[2] == 'm' && cmd[3] == 'p' && cmd[4] == 'n' &&
                 cmd[5] == 'a' && cmd[6] == 't' && cmd[7] == 'i' && cmd[8] == 'v' && cmd[9] == 'e' && cmd[10] == 0)
        {
            unsigned v = 1;
            ParseUInt(q, &v);
            g_dumpNative = (v != 0);
            LogF("  dumpnative = %d（1=接管前先调原体、把原生返回串 dump 出来，只前 8 次）", g_dumpNative);
        }
        else if (cmd[0] == 'd' && cmd[1] == 'u' && cmd[2] == 'm' && cmd[3] == 'p' && cmd[4] == 'r' &&
                 cmd[5] == 'o' && cmd[6] == 'w' && cmd[7] == 0)
        {
            unsigned v = 1;
            ParseUInt(q, &v);
            g_dumpRow = (v != 0);
            LogF("  dumprow = %d（1=加行时 dump 原生行/我们行的字节与字符串）", g_dumpRow);
        }
        else if (cmd[0] == 's' && cmd[1] == 'n' && cmd[2] == 'i' && cmd[3] == 'f' && cmd[4] == 'f' && cmd[5] == 0)
        {
            unsigned v = 1;
            ParseUInt(q, &v);
            g_sniff = (v != 0);
            LogF("  sniff = %d（1=进菜单时扫内存找菜单对象）", g_sniff);
        }
        else if (cmd[0] == 't' && cmd[1] == 'a' && cmd[2] == 'k' && cmd[3] == 'e' && cmd[4] == 'o' &&
                 cmd[5] == 'v' && cmd[6] == 'e' && cmd[7] == 'r' && cmd[8] == 0)
        {
            unsigned v = 1;
            ParseUInt(q, &v);
            g_takeover = (v != 0);
            LogF("  takeover = %d（1=标签块命中我们 id 时自己 ret 返回标签，0=只观察）", g_takeover);
        }
        else if (cmd[0] == 'i' && cmd[1] == 'd' && cmd[2] == 'm' && cmd[3] == 'o' && cmd[4] == 'd' && cmd[5] == 'e' && cmd[6] == 0)
        {
            unsigned v = 0;
            ParseUInt(q, &v);
            g_idMode = (v != 0);
            LogF("  idmode = %d（1=也按 id 白名单接管；0=只认「我们的行」地址，推荐）", g_idMode);
        }
        else if (cmd[0] == 'r' && cmd[1] == 'v' && cmd[2] == 'a' && cmd[3] == 'e' &&
                 cmd[4] == 'n' && cmd[5] == 't' && cmd[6] == 'r' && cmd[7] == 'y' && cmd[8] == 0)
        {
            unsigned v;
            if (ParseUInt(q, &v) && v > 0x1000 && v < 0x3400000) { g_rvaEntry = v; LogF("  rvaentry = 0x%x", v); }
            else LogF("第 %d 行 rvaentry 解析失败: %s", line, q);
        }
        else if (cmd[0] == 'r' && cmd[1] == 'v' && cmd[2] == 'a' && cmd[3] == 'l' && cmd[4] == 'a' &&
                 cmd[5] == 'b' && cmd[6] == 'e' && cmd[7] == 'l' && cmd[8] == 0)
        {
            unsigned v;
            if (ParseUInt(q, &v) && v > 0x1000 && v < 0x3400000) { g_rvaLabel = v; LogF("  rvalabel = 0x%x", v); }
            else LogF("第 %d 行 rvalabel 解析失败: %s", line, q);
        }
        else if (cmd[0] == 'r' && cmd[1] == 'v' && cmd[2] == 'a' && cmd[3] == 'l' && cmd[4] == 'a' &&
                 cmd[5] == 'b' && cmd[6] == 'e' && cmd[7] == 'l' && cmd[8] == 'f' && cmd[9] == 'n' && cmd[10] == 0)
        {
            unsigned v;
            if (!ParseUInt(q, &v)) LogF("第 %d 行 rvalabelfn 无效: %s", line, q);
            else if (v == 0) { g_rvaLabelFn = 0; LogF("  rvalabelfn = 0（观察钩关闭）"); }
            else if (v > 0x1000 && v < 0x3400000) { g_rvaLabelFn = v; LogF("  rvalabelfn = 0x%x", v); }
            else LogF("第 %d 行 rvalabelfn 超范围（既不是 0 也不像 RVA）: %s", line, q);
        }
        else if (cmd[0] == 'a' && cmd[1] == 'l' && cmd[2] == 'l' && cmd[3] == 'o' && cmd[4] == 'w' &&
                 cmd[5] == 'u' && cmd[6] == 'n' && cmd[7] == 'k' && cmd[8] == 'n' && cmd[9] == 'o' &&
                 cmd[10] == 'w' && cmd[11] == 'n' && cmd[12] == 0)
        {
            unsigned v = 0;
            ParseUInt(q, &v);
            g_allowUnknown = (v != 0);
            LogF("  allowunknown = %d（1=prologue 不匹配也硬装，风险自负；默认 0 安全拒绝）", g_allowUnknown);
        }
        else
        {
            LogF("第 %d 行无法识别: %s", line, cmd);
        }
    }

    if (g_nKeys == 0)
    {
        g_nKeys = 1;
        CopyStr(g_keyName[0], "DOWN_TRIANGLE");
        LogF("配置里没有 key 行，回退 DOWN_TRIANGLE");
    }
    if (g_nIds == 0) LogF("配置里没有 id 行：只抓 id、不替换任何标签（最安全的跑法）");
    BuildLabel();
}

// ============================================================ PE / 模块工具 ==
static int RvaToFileOffset(unsigned rva, unsigned* outOff)
{
    HANDLE h;
    unsigned char hdr[0x400];
    DWORD got = 0;
    unsigned pe, nsec, optOff, sizeOpt, i;

    if (!outOff || !g_exePath[0]) return 0;
    h = CreateFileA(g_exePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(h, hdr, sizeof(hdr), &got, 0) || got < 0x200) { CloseHandle(h); return 0; }
    pe = *(unsigned*)(hdr + 0x3C);
    if (pe + 0x18 > got) { CloseHandle(h); return 0; }
    nsec = *(unsigned short*)(hdr + pe + 6);
    optOff = pe + 24;
    sizeOpt = *(unsigned short*)(hdr + pe + 20);
    if (optOff + sizeOpt + nsec * 40 > got) { CloseHandle(h); return 0; }
    for (i = 0; i < nsec; ++i)
    {
        unsigned char* s = hdr + optOff + sizeOpt + i * 40;
        unsigned vsz = *(unsigned*)(s + 8);
        unsigned va = *(unsigned*)(s + 12);
        unsigned rsz = *(unsigned*)(s + 16);
        unsigned roff = *(unsigned*)(s + 20);
        unsigned span = vsz > rsz ? vsz : rsz;
        if (rva >= va && rva < va + span)
        {
            *outOff = roff + (rva - va);
            CloseHandle(h);
            return 1;
        }
    }
    CloseHandle(h);
    return 0;
}

static int ReadExeBytesAtRva(unsigned rva, void* dst, unsigned n)
{
    HANDLE h;
    unsigned off = 0;
    DWORD got = 0;
    int ok = 0;

    if (!RvaToFileOffset(rva, &off)) return 0;
    h = CreateFileA(g_exePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (SetFilePointer(h, (LONG)off, 0, FILE_BEGIN) == (DWORD)off)
        if (ReadFile(h, dst, n, &got, 0) && got == n) ok = 1;
    CloseHandle(h);
    return ok;
}

// hde64 干净解码：n 字节必须刚好切成整数条指令、无非法码
static int CleanCode(const unsigned char* p, int n)
{
    int off = 0, ins = 0;
    while (off < n)
    {
        hde64s hs;
        unsigned len;
        if (!IsReadable(p + off, 2)) return 0;
        len = hde64_disasm(p + off, &hs);
        if (hs.flags & (F_ERROR | F_ERROR_OPCODE | F_ERROR_LENGTH | F_ERROR_OPERAND)) return 0;
        if (len == 0 || (int)len > n - off) return 0;
        off += (int)len;
        if (++ins > 40) return 0;
    }
    return off == n;
}

// 逐条打印某 RVA 起的 hde64 解码结果（**只读**，不装钩）。这是 v2 的核心诊断：
// 下轮日志里能直接看到「函数入口是不是干净 prologue」「0x4084A0 是不是边界」。
static int DumpDecode(unsigned rva, int maxBytes, const char* tag)
{
    unsigned char* p = (unsigned char*)(g_base + rva);
    int off = 0, ins = 0;

    if (!IsReadable(p, (unsigned long long)maxBytes)) { LogF("%s RVA 0x%x 不可读", tag, rva); return 0; }
    LogF("%s 解码 RVA 0x%x 起 %d 字节：", tag, rva, maxBytes);
    while (off < maxBytes)
    {
        hde64s hs;
        unsigned len;
        LB b;
        int i;

        len = hde64_disasm(p + off, &hs);
        if ((hs.flags & (F_ERROR | F_ERROR_OPCODE | F_ERROR_LENGTH | F_ERROR_OPERAND)) ||
            len == 0 || (int)len > maxBytes - off)
        {
            LogF("    +0x%x  [%02x] <- 非法/截断（hde64 flags=0x%x len=%u）⇒ 此处**不是**指令边界",
                 off, p[off], (unsigned)hs.flags, len);
            break;
        }
        BReset(&b);
        BStr(&b, "    +0x"); BHex(&b, (unsigned long long)off);
        BStr(&b, "  len="); BU64(&b, len); BStr(&b, "  ");
        for (i = 0; i < (int)len; ++i) { if (p[off + i] < 0x10) BStr(&b, "0"); BHex(&b, p[off + i]); BStr(&b, " "); }
        FlushLB(&b, g_hLog);
        off += (int)len;
        if (++ins >= 24) { LogF("    ...（只列前 24 条）"); break; }
    }
    return ins;
}

// ---- 菜单结构指纹（与 ExtendMenu 里的 schema 闸同一套判据，只读不写）---------
typedef struct { unsigned gc, total, sum, stances; } RCShape;

// 只校验「行容器 RC」的形状：组数 1..8、总行数 1..0xFA、恰好 3 个架势组、行数之和 == 总行数。
// 校验容器的行布局。
static int CheckRCShape(unsigned char* rc, RCShape* out)
{
    unsigned gc, total, sum = 0, stances = 0, i;

    if (!IsReadable(rc, RC_GROUPS_OFF)) return 0;
    gc = *(unsigned*)(rc + RC_GROUPCNT_OFF);
    total = *(unsigned*)(rc + RC_TOTALROW_OFF);
    if (gc < 1 || gc > MAX_GROUPS) return 0;
    if (total == 0 || total >= 0xFB) return 0;
    if (!IsReadable(rc + RC_GROUPS_OFF, (unsigned long long)gc * GRP_SIZE)) return 0;
    for (i = 0; i < gc; ++i)
    {
        unsigned char* g = rc + RC_GROUPS_OFF + (unsigned long long)i * GRP_SIZE;
        unsigned long long nameP = *(unsigned long long*)(g + GRP_NAME_OFF);
        unsigned long long rowsP = *(unsigned long long*)(g + GRP_ROWS_OFF);
        unsigned cnt = *(unsigned*)(g + GRP_CNT_OFF);
        if (!IsReadable((void*)nameP, 2)) return 0;
        if (cnt > total) return 0;
        if (cnt && !IsReadable((void*)rowsP, (unsigned long long)cnt * ROW_SIZE)) return 0;
        if (NameIs(nameP, "UPPER") || NameIs(nameP, "MIDDLE") || NameIs(nameP, "LOWER")) ++stances;
        sum += cnt;
    }
    if (sum != total) return 0;
    if (stances != 3) return 0;
    if (out) { out->gc = gc; out->total = total; out->sum = sum; out->stances = stances; }
    return 1;
}

// 打印一个「疑似 MENU」对象：先按 +0x468 取 RC 验指纹，再列出三组架势的行 key。
// 返回 1 = 形状匹配（真的是菜单对象）。
static int ProbeMenuShape(void* cand, const char* tag)
{
    unsigned char* m = (unsigned char*)cand;
    unsigned char* rc;
    RCShape sh;
    unsigned i, k;

    if (!cand || !IsReadable(m, MENU_SIZE)) return 0;
    rc = (unsigned char*)(*(unsigned long long*)(m + MENU_RC_OFF));
    if (!rc || !CheckRCShape(rc, &sh)) return 0;
    if (!g_detail) return 1;  // shape validated above, everything below is a trace

    LogF("%s 命中菜单指纹: MENU=%p RC=%p 组数=%u 总行数=%u",
         tag, (void*)m, (void*)rc, sh.gc, sh.total);

    for (i = 0; i < sh.gc && i < MAX_GROUPS; ++i)
    {
        unsigned char* g = rc + RC_GROUPS_OFF + (unsigned long long)i * GRP_SIZE;
        unsigned long long nameP = *(unsigned long long*)(g + GRP_NAME_OFF);
        unsigned long long rowsP = *(unsigned long long*)(g + GRP_ROWS_OFF);
        unsigned cnt = *(unsigned*)(g + GRP_CNT_OFF);
        LB b;
        BReset(&b);
        BStr(&b, "    组["); BU64(&b, i); BStr(&b, "] ");
        if (NameIs(nameP, "UPPER")) BStr(&b, "UPPER");
        else if (NameIs(nameP, "MIDDLE")) BStr(&b, "MIDDLE");
        else if (NameIs(nameP, "LOWER")) BStr(&b, "LOWER");
        else if (NameIs(nameP, "COMMON")) BStr(&b, "COMMON");
        else if (NameIs(nameP, "SECRET")) BStr(&b, "SECRET");
        else BStr(&b, "?");
        BStr(&b, " 行数="); BU64(&b, cnt); BStr(&b, " keys=");
        for (k = 0; k < cnt && k < 12; ++k)
        {
            unsigned long long key = *(unsigned long long*)(rowsP + (unsigned long long)k * ROW_SIZE + GRP_ROWS_OFF);
            if (IsReadable((void*)key, 2) && *(const char*)key >= 0x20 && *(const char*)key < 0x7F)
                BStr(&b, (const char*)key);
            else BStr(&b, "?");
            BStr(&b, " ");
        }
        if (cnt > 12) { BStr(&b, "...("); BU64(&b, cnt); BStr(&b, ")"); }
        FlushLB(&b, g_hLog);
    }
    return 1;
}


static void* FindImageString(const char* s)
{
    int len = StrLen(s);
    unsigned long long a, end;

    if (!g_base || len < 3) return 0;
    end = g_base + g_modSize;
    if (end < g_base + (unsigned long long)len + 2) return 0;
    a = g_base;
    while (a < end)
    {
        MEMORY_BASIC_INFORMATION mbi;
        unsigned long long rs, re, from, to;
        if (VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi)) != sizeof(mbi)) break;
        rs = (unsigned long long)mbi.BaseAddress;
        re = rs + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        {
            const unsigned char* p;
            const unsigned char* limit;
            from = a > rs ? a : rs;
            to = re < end ? re : end;
            p = (const unsigned char*)from;
            limit = (const unsigned char*)(to > (unsigned long long)len + 1 ? to - (unsigned long long)len - 1 : to);
            while (p < limit)
            {
                if (*p == (unsigned char)s[0] && MemEq(p, s, (unsigned long long)len) && p[len] == 0)
                    return (void*)p;
                ++p;
            }
        }
        a = re;
    }
    return 0;
}

static void ResolveKeys(void)
{
    int i;
    for (i = 0; i < g_nKeys; ++i)
    {
        void* p = FindImageString(g_keyName[i]);
        if (p)
        {
            g_keyPtr[i] = p;
            LogF("key[%d] %s -> 原生串 @%p（好：指针就是游戏自己那份）", i, g_keyName[i], p);
        }
        else
        {
            g_keyPtr[i] = (void*)g_keyName[i];
            LogF("key[%d] %s -> 映像里没找到，用本模块副本 @%p（风险：若原生按指针比较会认不出）",
                 i, g_keyName[i], (void*)g_keyName[i]);
        }
    }
}

// ============================================================== 菜单克隆 =====
typedef struct {
    unsigned long long namePtr;
    unsigned long long rowsPtr;
    unsigned           cnt;
    unsigned           stance;      // 0/1/2 = UPPER/MIDDLE/LOWER，0xFF = 不追加
} GrpInfo;

typedef struct {
    unsigned long long origMenu;
    unsigned long long origRC;
    unsigned long long newMenu;
    unsigned long long newRC;
    unsigned long long rcSize;      // 新行容器的精确字节数（区间判定的右边界用）
} CacheEnt;

static CacheEnt g_cache[16];

// ---------------- 「我们新插的那几行」地址登记（运行期自动记录，配置不用填）----
// 为什么不用 id 白名单：标签块每次运行收到的 id 可能是别的值、也可能与原生行撞车；
// 而「我们插进去的行」在内存里有确定地址，且 ExtendMenu 时我们就知道它，用它判最稳。
#define MAX_OUR_ROW 64
static unsigned long long g_ourRow[MAX_OUR_ROW];
static int g_nOurRow = 0;

static void OurRowAdd(unsigned long long p, int grp, int key)
{
    if (g_nOurRow < MAX_OUR_ROW)
    {
        g_ourRow[g_nOurRow++] = p;
        if (g_detail && g_nOurRow <= 12)
            LogF("登记新行 #%d: 地址=%p（组[%d]/key[%d]）", g_nOurRow, (void*)p, grp, key);
    }
}

// row 是不是**我们插进去的那一行**？
//   ① 先查精确登记表（ExtendMenu 时记的，最准最快）；
//   ② 表没覆盖到（表满/缓存体）就退回「行容器区间 + 行的 key 是我们的」双重判定——
//      只按区间会连「克隆体里原样拷过来的原生行」一起接管，那会把原生行的标签也换掉，
//      所以必须再验一次这一行的 key 指针是不是我们那个。
static int IsOurRowPtr(unsigned long long row)
{
    int i, k;
    if (!row) return 0;
    for (i = 0; i < g_nOurRow; ++i) if (g_ourRow[i] == row) return 1;

    for (i = 0; i < 16; ++i)
    {
        unsigned long long b = g_cache[i].newRC;
        unsigned long long n = g_cache[i].rcSize;
        unsigned long long key;
        if (!b || !n || row < b || row >= b + n) continue;
        if ((row - b) & 0xF) continue;                       // 行必须 16 字节对齐
        if (!IsReadable((void*)row, ROW_SIZE)) continue;
        {   // 2026-10-29：判了可读也可能 mov 时 AV（TOCTOU），解引用统一走 SafeReadQword
            int ok = 0;
            key = SafeReadQword(row + GRP_ROWS_OFF, &ok);
            if (!ok) continue;
        }
        for (k = 0; k < g_nKeys; ++k)
            if (key == (unsigned long long)g_keyPtr[k]) return 1;
        for (k = 0; k < g_nKeys; ++k)
            if (NameIs(key, g_keyName[k])) return 1;
    }
    return 0;
}

// 指针形状闸（2026-10-29，修 AV 的结构性一条）：rowVia08 到底像不像一个「行对象」？
//   ① 规范用户态 + 8 字节对齐（纯算术，不解引用）；
//   ② 我们登记/区间内认得的行 → 直接放行（不解引用，最可靠）；
//   ③ 实机（g_base 已知）：**没登记过**的指针，至少有一个字段（+0x00 或 +0x08）
//      要落在 nioh2.exe 映像内（.rdata/.data 量级），否则判 0 —— 实机那个
//      rdi=0x1E8CC435380 的 +0x08=0x200000041 就在这一步被挡住。
//   ④ 离线自检（g_base==0）：只做 ①②（合成行是 HeapAlloc 的，不可能落在映像内）。
// 不满足 ⇒ 调用方把 rowVia08 当 0，后续字段读取全部跳过。
static int IsPlausibleRowPtr(unsigned long long v)
{
    unsigned long long a, b;
    int ok = 0;

    if (!IsCanonUserPtr(v)) return 0;
    if (IsOurRowPtr(v)) return 1;
    // 离线自检/基址未取到：没有映像区间可比，退回「这一页读得到吗」（比纯算术强，仍不吞异常）
    if (!g_base || !g_modSize) return IsReadable((void*)v, ROW_SIZE) ? 1 : 0;

    a = SafeReadQword(v + 0x00, &ok); if (!ok) return 0;
    b = SafeReadQword(v + 0x08, &ok); if (!ok) return 0;
    return (a && InGameImage(a)) || (b && InGameImage(b));
}

int Nioh2Menu_TestOurRowCount(void) { return g_nOurRow; }
unsigned long long Nioh2Menu_TestOurRowAt(int i)
{
    return (i >= 0 && i < g_nOurRow) ? g_ourRow[i] : 0;
}

// 这个指针是不是我们自己 HeapAlloc 出来的克隆体？（防止对克隆体二次克隆）
static int IsOurClone(void* p)
{
    int i;
    for (i = 0; i < 16; ++i)
        if (g_cache[i].newMenu && g_cache[i].newMenu == (unsigned long long)p) return 1;
    return 0;
}

static int g_extended = 0;
static int g_rejects = 0;

static void Reject(const char* why)
{
    if (g_rejects < 6) LogF("MENU REJECTED %s; 原菜单原样返回", why);
    ++g_rejects;
}

// 幂等闸：行里已经有我们的 key 就整轮放弃
static int HasOurKeys(GrpInfo* gi, int gc)
{
    int i, k;
    // 2026-10-27 实验开关：allowdup=1 时跳过本闸，允许与原生行重复 key
    // （用来验证「有池子的键能不能多出一行」；键重复时游戏侧行为需实测）
    if (g_allowDup) return 0;
    for (i = 0; i < gc; ++i)
    {
        unsigned j;
        for (j = 0; j < gi[i].cnt; ++j)
        {
            unsigned long long row = gi[i].rowsPtr + (unsigned long long)j * ROW_SIZE;
            unsigned long long key;
            if (!IsReadable((void*)row, ROW_SIZE)) return 1;   // 读不到就当已扩展，别动
            key = *(unsigned long long*)(row + GRP_ROWS_OFF);
            for (k = 0; k < g_nKeys; ++k)
                if (NameIs(key, g_keyName[k])) return 1;
            if (NameIs(key, "DOWN_TRIANGLE") || NameIs(key, "DOWN_SQUARE")) return 1;
        }
    }
    return 0;
}

// 返回要交回游戏的菜单对象（新克隆体，或原对象表示不改）
static void* ExtendMenu(void* menuRaw, unsigned weaponType)
{
    unsigned char* m = (unsigned char*)menuRaw;
    unsigned char* rc;
    unsigned gc, total, newTotal, i, k;
    unsigned sum = 0, stanceGroups = 0;
    GrpInfo gi[MAX_GROUPS];
    unsigned char* newMenu;
    unsigned char* newRC;
    unsigned long long cursor, rowsEnd, rowsStart;
    unsigned long long need;

    if (IsOurClone(menuRaw)) return menuRaw;                      // 已经是我们的克隆体
    if (weaponType > MAX_WEAPON) weaponType = 15;                 // weaponType 未知 -> 15 号缓存槽
    if (!IsReadable(m, MENU_SIZE)) { Reject("菜单对象不可读(0x470)"); return menuRaw; }

    rc = (unsigned char*)(*(unsigned long long*)(m + MENU_RC_OFF));
    if (!rc || !IsReadable(rc, RC_GROUPS_OFF)) { Reject("行容器指针不可读"); return menuRaw; }

    // 缓存命中：同一对 (origMenu, origRC) 直接给上次的克隆体
    if (g_cache[weaponType].newMenu &&
        g_cache[weaponType].origMenu == (unsigned long long)m &&
        g_cache[weaponType].origRC == (unsigned long long)rc)
        return (void*)g_cache[weaponType].newMenu;

    gc = *(unsigned*)(rc + RC_GROUPCNT_OFF);
    total = *(unsigned*)(rc + RC_TOTALROW_OFF);

    if (gc < 1 || gc > MAX_GROUPS) { Reject("组数不在 1..8"); return menuRaw; }
    if (total == 0 || total >= 0xFB) { Reject("总行数不在 1..0xFA"); return menuRaw; }
    newTotal = total + 3 * (unsigned)g_nKeys;
    if (newTotal >= 0x101) { Reject("加行后总行数 >= 0x101"); return menuRaw; }
    if (!IsReadable(rc + RC_GROUPS_OFF, (unsigned long long)gc * GRP_SIZE))
    { Reject("组表不可读"); return menuRaw; }

    for (i = 0; i < gc; ++i)
    {
        unsigned char* g = rc + RC_GROUPS_OFF + (unsigned long long)i * GRP_SIZE;
        unsigned long long nameP = *(unsigned long long*)(g + GRP_NAME_OFF);
        unsigned long long rowsP = *(unsigned long long*)(g + GRP_ROWS_OFF);
        unsigned cnt = *(unsigned*)(g + GRP_CNT_OFF);

        if (!IsReadable((void*)nameP, 2)) { Reject("组名指针不可读"); return menuRaw; }
        if (cnt > total) { Reject("组行数 > 总行数"); return menuRaw; }
        if (cnt && !IsReadable((void*)rowsP, (unsigned long long)cnt * ROW_SIZE))
        { Reject("组行数组不可读"); return menuRaw; }

        gi[i].namePtr = nameP;
        gi[i].rowsPtr = rowsP;
        gi[i].cnt = cnt;
        gi[i].stance = 0xFF;
        if (NameIs(nameP, "UPPER")) gi[i].stance = 0;
        else if (NameIs(nameP, "MIDDLE")) gi[i].stance = 1;
        else if (NameIs(nameP, "LOWER")) gi[i].stance = 2;
        if (gi[i].stance != 0xFF) ++stanceGroups;
        sum += cnt;

        // dump：原生行长什么样（只在我们真要追加的架势组上打，且总量受限）
        if (g_dumpRow && gi[i].stance != 0xFF && cnt > 0 && g_dumpCount < 24)
        {
            ++g_dumpCount;
            LogF("DUMP 组[%u] %s 原生行数=%u（本轮每组再 +%d 行）", i,
                 (gi[i].stance == 0) ? "UPPER" : (gi[i].stance == 1) ? "MIDDLE" : "LOWER", cnt, g_nKeys);
            DumpRow("    DUMP 原生首行", rowsP);
            if (cnt > 1) DumpRow("    DUMP 原生末行", rowsP + (unsigned long long)(cnt - 1) * ROW_SIZE);
        }
    }

    if (stanceGroups != 3) { Reject("UPPER/MIDDLE/LOWER 没有恰好命中 3 个"); return menuRaw; }
    if (sum != total) { Reject("各组行数之和 != 总行数"); return menuRaw; }
    if (HasOurKeys(gi, (int)gc)) { Reject("已存在我们的 key 行（幂等闸）"); return menuRaw; }

    // ---- 分配 + 重建（原对象一个字节不改）----
    need = (unsigned long long)(RC_GROUPS_OFF + gc * GRP_SIZE) + (unsigned long long)newTotal * ROW_SIZE;
    newMenu = (unsigned char*)HeapAlloc(GetProcessHeap(), 0, MENU_SIZE);
    newRC = (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, need);
    if (!newMenu || !newRC)
    {
        if (newMenu) HeapFree(GetProcessHeap(), 0, newMenu);
        if (newRC) HeapFree(GetProcessHeap(), 0, newRC);
        Reject("HeapAlloc 失败");
        return menuRaw;
    }

    MemCpy(newMenu, m, MENU_SIZE);                                            // 整头克隆
    MemCpy(newRC, rc, (unsigned long long)(RC_GROUPS_OFF + gc * GRP_SIZE));    // 头 + 组表克隆
    *(unsigned*)(newRC + RC_TOTALROW_OFF) = newTotal;                          // 【改动 1】

    rowsStart = (unsigned long long)(newRC + RC_GROUPS_OFF + gc * GRP_SIZE);
    cursor = rowsStart;
    for (i = 0; i < gc; ++i)
    {
        unsigned char* g = newRC + RC_GROUPS_OFF + (unsigned long long)i * GRP_SIZE;
        unsigned cnt = gi[i].cnt;

        if (cnt) MemCpy((void*)cursor, (void*)gi[i].rowsPtr, (unsigned long long)cnt * ROW_SIZE);
        *(unsigned long long*)(g + GRP_ROWS_OFF) = cursor;                // 【改动 2】行数组重指
        cursor += (unsigned long long)cnt * ROW_SIZE;

        if (gi[i].stance != 0xFF)
        {
            for (k = 0; k < (unsigned)g_nKeys; ++k)
            {
                *(unsigned long long*)(cursor + 0x00) = gi[i].namePtr;     // context = 组名
                *(unsigned long long*)(cursor + 0x08) = (unsigned long long)g_keyPtr[k];
                if (g_dumpRow && g_dumpCount < 24) { ++g_dumpCount; DumpRow("    DUMP 我们新行", cursor); }
                OurRowAdd(cursor, (int)i, (int)k);                        // ← 记下「这行是我们的」
                cursor += ROW_SIZE;
            }
            *(unsigned*)(g + GRP_CNT_OFF) = cnt + (unsigned)g_nKeys;       // 【改动 4】
        }
    }
    rowsEnd = rowsStart + (unsigned long long)newTotal * ROW_SIZE;
    if (cursor != rowsEnd)
    {
        HeapFree(GetProcessHeap(), 0, newMenu);
        HeapFree(GetProcessHeap(), 0, newRC);
        Reject("行区游标与预期不符（内部自检）");
        return menuRaw;
    }

    *(unsigned long long*)(newMenu + MENU_RC_OFF) = (unsigned long long)newRC; // 【改动 5】

    g_cache[weaponType].origMenu = (unsigned long long)m;
    g_cache[weaponType].origRC = (unsigned long long)rc;
    g_cache[weaponType].newMenu = (unsigned long long)newMenu;
    g_cache[weaponType].newRC = (unsigned long long)newRC;
    g_cache[weaponType].rcSize = need;

    if (g_detail && g_extended < 8)
    {
        LogF("MENU 加行成功: weapon=%u 组数=%u 总行数 %u -> %u 每架势组 +%d 行 新菜单=%p 新行容器=%p 原菜单=%p(未改)",
             weaponType, gc, total, newTotal, g_nKeys, (void*)newMenu, (void*)newRC, (void*)m);
        for (i = 0; i < gc && i < MAX_GROUPS; ++i)
            LogF("    组[%u] %s 行数 %u -> %u", i,
                 (gi[i].stance == 0) ? "UPPER" : (gi[i].stance == 1) ? "MIDDLE" :
                 (gi[i].stance == 2) ? "LOWER" : "OTHER(不动)",
                 gi[i].cnt, gi[i].cnt + ((gi[i].stance != 0xFF) ? (unsigned)g_nKeys : 0u));
    }
    ++g_extended;
    return newMenu;
}

// ============================================ 菜单对象内存嗅探（v2 新增）=====
// 不依赖任何硬编码函数地址：进菜单后扫一遍进程内存，用「行容器 RC」的形状指纹
// （组数 1..8 / 总行数 1..0xFA / 恰好 3 个 UPPER+MIDDLE+LOWER / 行数之和 == 总行数）
// 找到真正的菜单对象，再把「谁指向它」也找出来。
// 只读，不写任何内存；扫不到也完全无害。
static volatile LONG g_sniffRequest = 0;
static volatile LONG g_sniffDone = 0;

#define SNIFF_MAXRC 8
static unsigned long long g_sniffRC[SNIFF_MAXRC];
static int g_nSniffRC = 0;

static int IsReadableArea(const MEMORY_BASIC_INFORMATION* m)
{
    if (m->State != MEM_COMMIT) return 0;
    if (m->Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    if (m->Protect == 0) return 0;
    return 1;
}

static void DumpRcBrief(unsigned char* rc, const char* tag)
{
    RCShape sh;
    unsigned i;
    if (!CheckRCShape(rc, &sh)) return;
    LogF("%s RC=%p 组数=%u 总行数=%u", tag, (void*)rc, sh.gc, sh.total);
    for (i = 0; i < sh.gc && i < MAX_GROUPS; ++i)
    {
        unsigned char* g = rc + RC_GROUPS_OFF + (unsigned long long)i * GRP_SIZE;
        unsigned long long nameP = *(unsigned long long*)(g + GRP_NAME_OFF);
        unsigned cnt = *(unsigned*)(g + GRP_CNT_OFF);
        LogF("     组[%u] %s 行数=%u", i,
             NameIs(nameP, "UPPER") ? "UPPER" : NameIs(nameP, "MIDDLE") ? "MIDDLE" :
             NameIs(nameP, "LOWER") ? "LOWER" : NameIs(nameP, "COMMON") ? "COMMON" :
             NameIs(nameP, "SECRET") ? "SECRET" : "?", cnt);
    }
}

// pass 1：找 RC 指纹
static void SniffPassRc(void)
{
    unsigned long long a = 0x10000ULL;
    unsigned long long budget = 768ULL << 20;      /* 最多扫 768 MB，防止卡游戏 */
    MEMORY_BASIC_INFORMATION mbi;

    while (budget && VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi)) == sizeof(mbi))
    {
        unsigned long long rs = (unsigned long long)mbi.BaseAddress;
        unsigned long long re = rs + mbi.RegionSize;
        if (re <= a) break;
        if (mbi.RegionSize < budget) budget -= mbi.RegionSize; else budget = 0;
        if (IsReadableArea(&mbi) && (mbi.Type == MEM_PRIVATE || mbi.Type == MEM_IMAGE))
        {
            unsigned long long p = (rs + 7) & ~(unsigned long long)7;
            unsigned long long lim = re > 16 ? re - 8 : rs;
            __try
            {
                for (; p < lim && g_nSniffRC < SNIFF_MAXRC; p += 8)
                {
                    unsigned char* q = (unsigned char*)p;
                    unsigned gc = *(unsigned*)(q + RC_GROUPCNT_OFF);
                    unsigned total;
                    if (gc < 3 || gc > MAX_GROUPS) continue;
                    total = *(unsigned*)(q + RC_TOTALROW_OFF);
                    if (total < 3 || total >= 0xFB) continue;
                    if (!CheckRCShape(q, 0)) continue;
                    g_sniffRC[g_nSniffRC++] = p;
                    DumpRcBrief(q, "SNIFF 命中 RC 指纹");
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        a = re;
    }
}

// pass 2：对每个 RC，在可写内存里找「哪个 qword 指向它」→ 那个位置 - 0x468 就是 MENU
static void SniffPassMenu(void)
{
    int i;
    for (i = 0; i < g_nSniffRC; ++i)
    {
        unsigned long long rc = g_sniffRC[i];
        unsigned long long a = 0x10000ULL;
        unsigned long long budget = 512ULL << 20;  /* 每个 RC 最多再扫 512 MB */
        MEMORY_BASIC_INFORMATION mbi;
        int hits = 0;

        while (hits < 3 && budget && VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            unsigned long long rs = (unsigned long long)mbi.BaseAddress;
            unsigned long long re = rs + mbi.RegionSize;
            if (re <= a) break;
            if (mbi.RegionSize < budget) budget -= mbi.RegionSize; else budget = 0;
            if (IsReadableArea(&mbi) && (mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE)))
            {
                unsigned long long p = (rs + 7) & ~(unsigned long long)7;
                unsigned long long lim = re > 16 ? re - 8 : rs;
                __try
                {
                    for (; p < lim && hits < 3; p += 8)
                    {
                        if (*(unsigned long long*)p != rc) continue;
                        if (p < MENU_RC_OFF) continue;
                        {
                            unsigned char* menu = (unsigned char*)(p - MENU_RC_OFF);
                            if (IsReadable(menu, MENU_SIZE) &&
                                *(unsigned long long*)(menu + MENU_RC_OFF) == rc)
                            {
                                ++hits;
                                LogF("SNIFF 指向者 @%p -> MENU=%p", (void*)p, (void*)menu);
                                ProbeMenuShape(menu, "SNIFF 菜单");
                            }
                        }
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER) { }
            }
            a = re;
        }
        if (!hits) LogF("SNIFF RC=%p 没有找到指向它的指针（可能是临时对象）", (void*)rc);
    }
}

static void SniffMenu(const char* why)
{
    LONG prev = InterlockedCompareExchange(&g_sniffDone, 1, 0);
    if (prev != 0) return;
    LogF("SNIFF 开始（触发: %s）：扫进程内存找菜单对象（只读，不影响游戏逻辑）", why);
    __try { SniffPassRc(); } __except (EXCEPTION_EXECUTE_HANDLER) { LogF("SNIFF pass1 异常，已停止"); }
    LogF("SNIFF pass1 结束：命中 %d 个 RC 指纹", g_nSniffRC);
    if (g_nSniffRC) { __try { SniffPassMenu(); } __except (EXCEPTION_EXECUTE_HANDLER) { LogF("SNIFF pass2 异常，已停止"); } }
    LogF("SNIFF 结束");
}

static DWORD WINAPI SniffThread(LPVOID param)
{
    DWORD waited = 0;                  // 已等待秒数
    (void)param;
    // 2026-10-27 改：不再 15 分钟超时。只要游戏开着就一直等，直到菜单钩子真的被调用。
    // 理由：真实使用中"第二次开游戏 15 分钟内没开菜单"是常态，超时会让 sniff 永远失效。
    for (;;)
    {
        if (g_sniffRequest)
        {
            Sleep(2000);               // 等菜单构建完再扫
            SniffMenu("菜单钩子已被调用");
            return 0;
        }
        Sleep(1000);
        if (++waited % 300 == 0)       // 每 5 分钟一行心跳：看日志就知道他到底开没开菜单
            LogF("SNIFF 仍在等待菜单钩子（已等 %lu 分钟）", waited / 60);
    }
}

// ================================================== #A1 菜单对象 detour ======
// 钩的是 .pdata 给出的**函数入口** 0x408423（不是 0x4084A0 —— 那是函数 +0x7D，
// 落在一条指令中间，MinHook 必然 status 8）。
// 该函数的返回值约定未知（可能返回 MENU*，也可能用 out 参数写 [rsi]），所以 detour
// 对「返回值 / a1* / a2* / a3*」四个候选都做一次菜单指纹校验，哪个命中就克隆哪个
// （返回值候选直接 return 克隆体；out 参数候选把克隆体写回槽里）。
typedef void* (*MenuEntryFn)(void* a1, void* a2, void* a3);
static MenuEntryFn g_origMenuEntry = 0;
static volatile LONG g_menuCalls = 0;
static volatile LONG g_menuApplied = 0;

static int InWindow(unsigned rva)
{
    if (!g_winSet) return 1;
    return rva >= g_winLo && rva < g_winHi;
}

// 从三个参数里挑「像 weaponType」的小整数（0..0xE）；都不是就返回 0xFFFFFFFF
static unsigned PickWeapon(void* a1, void* a2, void* a3)
{
    unsigned long long v[3]; int i;
    v[0] = (unsigned long long)a1; v[1] = (unsigned long long)a2; v[2] = (unsigned long long)a3;
    for (i = 0; i < 3; ++i) if (v[i] <= (unsigned long long)MAX_WEAPON) return (unsigned)v[i];
    return 0xFFFFFFFFu;
}

// out 参数候选：槽里那个指针若真是菜单对象，就换成克隆体（写回槽）
static void* TryExtendSlot(void** slot, unsigned wt)
{
    void* orig;
    void* ext;
    if (!slot || !IsReadable(slot, sizeof(void*))) return 0;
    orig = *slot;
    if (!orig || !ProbeMenuShape(orig, "ENTRY out 参数")) return 0;
    if (IsOurClone(orig)) return orig;
    ext = ExtendMenu(orig, wt);
    if (ext && ext != orig) { *slot = ext; return ext; }
    return 0;
}

static void* WINAPI MenuEntryDetour(void* a1, void* a2, void* a3)
{
    void* ret;
    unsigned rva, wt;
    LONG n;

    ret = g_origMenuEntry(a1, a2, a3);          // 永远先调原体
    if (g_sniff && !g_sniffRequest) InterlockedExchange(&g_sniffRequest, 1);
    n = InterlockedIncrement(&g_menuCalls);
    rva = (unsigned)((unsigned long long)_ReturnAddress() - g_base);
    wt = PickWeapon(a1, a2, a3);

    if (g_detail && n <= 40)
        LogF("ENTRY 调用 #%d: a1=%p a2=%p a3=%p 返回=%p weapon=%s 调用者RVA=0x%x %s",
             (int)n, a1, a2, a3, ret,
             (wt == 0xFFFFFFFFu) ? "未知" : "小整数",
             rva, InWindow(rva) ? "(窗口内)" : "(窗口外)");

    if (!InWindow(rva)) return ret;

    __try
    {
        // 候选 A：返回值就是菜单对象
        if (ret && !IsOurClone(ret) && ProbeMenuShape(ret, "ENTRY 返回值"))
        {
            void* ext = ExtendMenu(ret, wt);
            if (ext && ext != ret) { InterlockedIncrement(&g_menuApplied); return ext; }
            return ret;
        }
        // 候选 B/C/D：某个参数是 MENU**（out 参数风格）
        if (TryExtendSlot((void**)a1, wt)) { InterlockedIncrement(&g_menuApplied); return ret; }
        if (TryExtendSlot((void**)a2, wt)) { InterlockedIncrement(&g_menuApplied); return ret; }
        if (TryExtendSlot((void**)a3, wt)) { InterlockedIncrement(&g_menuApplied); return ret; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LogF("ENTRY 异常 0x%x（候选探测）-> 原样返回", (unsigned)GetExceptionCode());
    }
    return ret;
}

// ================================================== #A2 标签/寄存器观察 ======
// 汇编桩 src\label_stub.asm 把**进入时的 8 个寄存器 + 进入时的 [rsp]** 抄进 g_labelCtx，
// 再 call MenuLabelProbe2()。这样即使「edx 就是行 id」这个假设是错的，日志里也有
// 全部寄存器 + [rdi+0x78]/[rdi+0x80]/[rdi+0x84]（0x4548CC 那两条 mov 显式写这三个
// 偏移，所以真正被传进去的值肯定是 esi 而不是 edx）可供下一轮判读。
//
// 默认 takeover=0：**只观察、永不接管**（未命中路径原样 jmp 回 trampoline）。
// 只有配置里写 `takeover 1` 才会在 id 命中时设 rax=我们的标签并 ret。
extern void Nioh2Menu_LabelDetour(void);
unsigned long long g_origLabel = 0;          // 汇编桩读它做未命中回跳
unsigned long long g_labelCtx[10];           // 汇编桩填：rax/rbx/rcx/rdx/rsi/rdi/r8/r9/entryRsp

static volatile LONG g_labelCalls = 0;
static volatile LONG g_labelTaken = 0;

static void DumpLabelCtx(void)
{
    unsigned long long rax = g_labelCtx[0], rbx = g_labelCtx[1], rcx = g_labelCtx[2];
    unsigned long long rdx = g_labelCtx[3], rsi = g_labelCtx[4], rdi = g_labelCtx[5];
    unsigned long long r8 = g_labelCtx[6], r9 = g_labelCtx[7], esp = g_labelCtx[8];
    LONG n = g_labelCalls;

    LogF("BLK #%d: edx=0x%x esi=0x%x rcx=0x%llx r8=0x%llx r9=0x%llx rax=0x%llx rdi=%p rsi=%p 进入rsp=%p",
         (int)n, (unsigned)rdx, (unsigned)rsi, rcx, r8, r9, rax, (void*)rdi, (void*)rsi, (void*)esp);

    // 2026-10-29：这串字段读取原先只有 IsReadable 一道闸（实机就是在这类地方 AV 的），
    // 现在整体进 SEH —— 正好就是「把 try 级提到能覆盖 DumpLabelCtx」的那一层。
    __try
    {
        if (IsReadable((void*)rdi, 0x90))
        {
            LogF("        [rdi+0x78]=0x%llx [rdi+0x80]=0x%llx [rdi+0x84]=0x%llx [rdi+0x00]=0x%llx [rdi+0x08]=0x%llx",
                 *(unsigned long long*)(rdi + 0x78), *(unsigned long long*)(rdi + 0x80),
                 (unsigned long long)*(unsigned char*)(rdi + 0x84),
                 *(unsigned long long*)(rdi), *(unsigned long long*)(rdi + 8));
        }
        else LogF("        rdi=%p 不可读，读不到 [rdi+0x78]", (void*)rdi);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LogF("        rdi=%p 字段读取异常 0x%x，已跳过（不影响调用方返回）",
             (void*)rdi, (unsigned)GetExceptionCode());
    }
}

// ---- 预调原体：只为把「原生返回串」dump 出来（看图标是怎么编码的）------------
// 汇编桩在「填完 g_labelCtx」和「调 MenuLabelProbe2」之间会问一次本函数；
// 返回 1 才去调 trampoline（= 执行原块）并把 rax 存进 g_nativeRet，然后调 MenuLabelPost。
// 只对「我们的行 + edx==lbrowid」做，且全生命周期最多 8 次（默认），避免每帧都执行原体。
int MenuLabelPre(void)
{
    unsigned long long rdi, row;
    int ok = 0;

    if (!g_dumpNative || g_nativeDumpLeft <= 0) return 0;
    rdi = g_labelCtx[5];
    if (!IsCanonUserPtr(rdi)) return 0;                    // 2026-10-29 形状闸（先判形状再读）
    if ((unsigned)g_labelCtx[3] != g_lbRowId) return 0;     // 只对左列提示文本那一次（g_lbRowId 必在
                                                           // 白名单内，见 IsKnownLabelId）
    row = SafeReadQword(rdi + 0x08, &ok);                  // 2026-10-29 SEH 包住解引用
    if (!ok || !IsPlausibleRowPtr(row)) return 0;
    if (!IsOurRowPtr(row)) return 0;
    --g_nativeDumpLeft;
    return 1;
}

static void DumpHexText(const char* tag, unsigned long long p)
{
    unsigned char buf[64];
    int i, n = 0, wide;
    LB lb;

    if (!IsReadable((void*)p, 1)) { LogF("%s %p 不可读", tag, (void*)p); return; }
    for (n = 0; n < 64; ++n)
    {
        if (!IsReadable((void*)(p + (unsigned long long)n), 1)) break;
        buf[n] = *(unsigned char*)(p + (unsigned long long)n);
        if (buf[n] == 0) break;
    }
    if (n == 64) n = 64;
    LogF("%s %p 前 %d 字节:", tag, (void*)p, n);
    for (i = 0; i < n; i += 16)
    {
        LB h; int k;
        BReset(&h);
        BStr(&h, "        +"); BHex(&h, (unsigned long long)i); BStr(&h, ": ");
        for (k = i; k < i + 16 && k < n; ++k) { if (buf[k] < 0x10) BStr(&h, "0"); BHex(&h, buf[k]); BStr(&h, " "); }
        FlushLB(&h, g_hLog);
    }
    wide = (n >= 4 && buf[1] == 0 && buf[3] == 0);
    BReset(&lb);
    BStr(&lb, wide ? "        utf16: \"" : "        ansi : \"");
    if (wide)
    {
        for (i = 0; i + 1 < n && i < 48; i += 2)
        {
            unsigned cp = (unsigned)buf[i] | ((unsigned)buf[i + 1] << 8);
            if (!cp) break;
            if (cp >= 0x20 && cp < 0x7F) BCh(&lb, (char)cp);
            else if (cp < 0x20) BCh(&lb, '.');
            else BStr(&lb, "?");
        }
    }
    else
    {
        for (i = 0; i < n && i < 48; ++i) BCh(&lb, (buf[i] >= 0x20 && buf[i] < 0x7F) ? (char)buf[i] : '.');
    }
    BStr(&lb, "\"");
    FlushLB(&lb, g_hLog);
}

void MenuLabelPost(void)
{
    unsigned long long r = g_nativeRet;
    LogF("LBL 原生返回值(我们的行): ptr=%p", (void*)r);
    if (r) DumpHexText("    原生串", r);
}

// 无参版本（汇编桩调它）；返回非 0 = 接管返回值
//
// v4 判定改成「行指针归属」：只有**我们插进去的那几行**才接管，其余一律尾调原体。
// 依据：实机日志 2109 次调用里，[rdi+0x08] 是一个指向 ROW(0x10B) 的指针，而且
//       BLK #600 那个值正好落在新行容器 0x25ED395C070 的 +0xF0 处 —— 说明「行指针」
//       就是这个结构里传进来的。新行的地址是 ExtendMenu 时我们自己记下的
//       （g_ourRow / g_cache[].newRC + rcSize），运行期自动维护，配置里不用填。
// 默认 takeover=1：允许接管；但只有命中「我们的行」才真的返回标签。
// 仅 idmode=1 时按 ID 白名单接管。默认关闭，避免误改原生行。
void* MenuLabelProbe2(void)
{
    LONG n = InterlockedIncrement(&g_labelCalls);
    unsigned long long rdi = g_labelCtx[5];
    unsigned long long rowVia08 = 0;
    unsigned long long hitAddr = 0;
    unsigned edx = (unsigned)g_labelCtx[3];
    unsigned esi = (unsigned)g_labelCtx[4];
    int rdiOk = 0, hitRow = 0, hitId = 0, take = 0;

    // ── ③ 调用点白名单（治本）：不是我们认得的 edx ⇒ 直接尾调原生，一个字段都不读。
    //    g_forceTake 只在离线单测置 1，运行时恒 0（所以不影响实机判定）。
    //    实机 #17..#20 的 edx（0x27FC9B/0x34E7D4/0x3D0A77/0x34E7D4）本该在这里就结束。
    if (!g_forceTake && !IsKnownLabelId(edx))
    {
        if (g_detail && (n <= 20 || (n % 500) == 0))
            LogF("LBL #%d: edx=0x%x esi=0x%x 非白名单调用点 -> 直接尾调原生（不读任何字段）",
                 (int)n, edx, esi);
        return 0;
    }

    // ── ① SEH（函数级）：从这里到函数结束的所有字段读取都在 __try 里
    //    （实机 AV 的 0x69A6 = `mov r12,[rdi+8]` 就在下面 SafeReadQword 内联展开的位置）
    __try
    {
        // ── ② 指针形状闸：先判 rdi 是不是规范用户态指针，再解引用
        rdiOk = IsCanonUserPtr(rdi);
        if (rdiOk) rowVia08 = SafeReadQword(rdi + 0x08, 0);
        if (!IsPlausibleRowPtr(rowVia08)) rowVia08 = 0;   // 不像行对象 ⇒ 当 0，后续字段全跳过

        hitRow = IsOurRowPtr(rowVia08) || (rdiOk && IsOurRowPtr(rdi));
        if (g_detail && hitRow) hitAddr = IsOurRowPtr(rowVia08) ? rowVia08 : rdi;
        hitId = g_idMode && (IdMapped(edx) || IdMapped(esi));

        if (g_detail && (n <= 20 || (n % 500) == 0 || hitRow))
            LogF("LBL #%d: rdi=%p [rdi+0x08]=%p edx=0x%x esi=0x%x => %s%s",
                 (int)n, (void*)rdi, (void*)rowVia08, edx, esi,
                 hitRow ? "我们的行" : "原生行",
                 hitId ? "（id 命中）" : "");

        // 同一行每次渲染会被调用两次：edx=lbrowid(0x32E139) 是左列提示文本，edx=0x1F8931 是右列武技槽名。
        // 只接管左列那一次，右列原样尾调原体（这样右列会显示原生的「无」）。
        take = g_takeover && ((hitRow && (edx == g_lbRowId || hitId)) || (g_forceTake && IdMapped(edx)));
        if (take)
        {
            InterlockedIncrement(&g_labelTaken);
            if (g_detail)
                LogF("LBL 接管: 行指针=%p → %s", (void*)(hitRow ? hitAddr : (rowVia08 ? rowVia08 : rdi)), g_labelUtf8);
            return (void*)g_labelW;
        }

        if (g_detail && n <= 20) DumpLabelCtx();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        // 走到这里 = SEH 真的收住了（实机 0x69A6 那一类）。什么都不改，尾调原生。
        LogF("LBL #%d: 字段读取异常 0x%x（rdi=%p rdiOk=%d），本次尾调原生",
             (int)n, (unsigned)GetExceptionCode(), (void*)rdi, rdiOk);
    }
    return 0;
}

// 兼容旧接口（离线测试直接调）
void* MenuLabelProbe(unsigned id)
{
    LONG n = InterlockedIncrement(&g_labelCalls);
    if (n <= 20) LogF("LABEL 直接调用 #%d: id=0x%x", (int)n, id);
    if (g_takeover && IdMapped(id)) return (void*)g_labelW;
    return 0;
}

// ==================================================== 装钩 / 就绪闸 =========
/* Compare the two short build identifiers in memory before installation. */
#define PROLOGUE_ENTRY_LEN  10u
#define PROLOGUE_LABEL_LEN  9u
static const unsigned char PROLOGUE_ENTRY[PROLOGUE_ENTRY_LEN] =
    { 0x4C,0x8B,0x01,0x49,0x8B,0xC0,0x49,0x8B,0x48,0x08 };
static const unsigned char PROLOGUE_LABEL[PROLOGUE_LABEL_LEN] =
    { 0x44,0x8B,0xC2,0x8B,0x91,0x98,0x0E,0x00,0x00 };

/* 返回：1 = 命中原版 prologue（可以装）  0 = 字节不符（密文/别的版本）  -1 = 不可读 */
static int SiteReady(unsigned rva, const unsigned char* expect, unsigned n)
{
    unsigned char* site = (unsigned char*)(g_base + rva);
    if (!IsReadable(site, n)) return -1;
    return MemEq(site, expect, n) ? 1 : 0;
}

static const char* ReadyName(int r)
{
    return (r == 1) ? "prologue 命中" : (r == 0) ? "字节不符" : "不可读";
}

/* 超时诊断：内存 16B / 磁盘 16B 并排打出来，下轮日志能自证是密文、是别的版本、还是读盘失败 */
static void DumpMemVsDisk(unsigned rva, const unsigned char* expect, unsigned n)
{
    unsigned char* site = (unsigned char*)(g_base + rva);
    unsigned char disk[16];
    LB b; int i, diskOk;

    BReset(&b);
    BStr(&b, "诊断 RVA 0x"); BHex(&b, rva); BStr(&b, " 内存 16B:");
    if (IsReadable(site, 16)) for (i = 0; i < 16; ++i) { BStr(&b, " "); if (site[i] < 0x10) BStr(&b, "0"); BHex(&b, site[i]); }
    else BStr(&b, " （不可读）");
    FlushLB(&b, g_hLog);

    BReset(&b);
    BStr(&b, "诊断 RVA 0x"); BHex(&b, rva); BStr(&b, " 磁盘 16B:");
    diskOk = ReadExeBytesAtRva(rva, disk, sizeof(disk));
    if (diskOk) for (i = 0; i < 16; ++i) { BStr(&b, " "); if (disk[i] < 0x10) BStr(&b, "0"); BHex(&b, disk[i]); }
    else BStr(&b, " （读盘失败：路径/权限/被独占）");
    FlushLB(&b, g_hLog);

    BReset(&b);
    BStr(&b, "诊断 RVA 0x"); BHex(&b, rva); BStr(&b, " 期望 prologue:");
    for (i = 0; (unsigned)i < n; ++i) { BStr(&b, " "); if (expect[i] < 0x10) BStr(&b, "0"); BHex(&b, expect[i]); }
    BStr(&b, diskOk ? "" : "  （无磁盘参照）");
    if (diskOk && IsReadable(site, sizeof(disk)))
        BStr(&b, MemEq(site, disk, sizeof(disk)) ? "  ⇒ 内存==磁盘（明文 exe 的正常形态）"
                                                 : "  ⇒ 内存!=磁盘（加壳/已解密）");
    FlushLB(&b, g_hLog);
}

static void DumpSite(unsigned rva)
{
    unsigned char* site = (unsigned char*)(g_base + rva);
    LB b; int i;
    if (!IsReadable(site, 32)) { LogF("站点 RVA 0x%x 不可读", rva); return; }
    BReset(&b);
    BStr(&b, "站点 RVA 0x"); BHex(&b, rva); BStr(&b, " 前 32 字节:");
    for (i = 0; i < 32; ++i) { BStr(&b, " "); if (site[i] < 0x10) BStr(&b, "0"); BHex(&b, site[i]); }
    FlushLB(&b, g_hLog);
}

static int g_hookMenuOk = 0;
static int g_hookLabelOk = 0;
static int g_hookLabelFnOk = 0;

// ---- 0x454620（0x4548CC 所属函数）入口观察钩：只打日志，绝不改返回 ----------
typedef void* (*LabelFnFn)(void* a1, void* a2, void* a3);
static LabelFnFn g_origLabelFn = 0;
static volatile LONG g_labelFnCalls = 0;

static void* WINAPI LabelFnDetour(void* a1, void* a2, void* a3)
{
    void* r = g_origLabelFn(a1, a2, a3);
    LONG n = InterlockedIncrement(&g_labelFnCalls);
    if (g_sniff && !g_sniffRequest) InterlockedExchange(&g_sniffRequest, 1);
    if (n <= 24)
        LogF("FUNC 0x454620 调用 #%d: a1=%p a2=%p a3=%p 返回=%p 调用者RVA=0x%x",
             (int)n, a1, a2, a3, r, (unsigned)((unsigned long long)_ReturnAddress() - g_base));
    return r;
}

// ------------------------------------------------------------ 对照/稳定性实验 --
// ContrastProbe：只做 MH_CreateHook（**不 Enable**）。它只读目标字节、算 trampoline，
// 不写目标页 ⇒ 零风险。目的：实机复现「0x4084A0 不可反汇编 / 0x4084A1 可以」，
// 顺带排除「.text 还没解密完」这个解释。
static void ContrastProbe(void)
{
    LPVOID tramp = 0;
    MH_STATUS st;

    st = MH_CreateHook((LPVOID)(g_base + RVA_MENU_BLOCK), (LPVOID)MenuEntryDetour, &tramp);
    LogF("对照: MH_CreateHook(0x%x) status=%d%s", RVA_MENU_BLOCK, (int)st,
         (st == MH_ERROR_UNSUPPORTED_FUNCTION) ? " = MH_ERROR_UNSUPPORTED_FUNCTION（预期）" : "");
    if (st == MH_OK) { MH_RemoveHook((LPVOID)(g_base + RVA_MENU_BLOCK)); LogF("对照: 意外成功，已移除（从未 Enable）"); }

    tramp = 0;
    st = MH_CreateHook((LPVOID)(g_base + RVA_MENU_BLOCK_ALT), (LPVOID)MenuEntryDetour, &tramp);
    LogF("对照: MH_CreateHook(0x%x) status=%d%s", RVA_MENU_BLOCK_ALT, (int)st,
         (st == MH_OK) ? " = OK ⇒ 0x4084A0 只是差 1 字节边界，不是解密时机问题" : "");
    if (st == MH_OK) { MH_RemoveHook((LPVOID)(g_base + RVA_MENU_BLOCK_ALT)); LogF("对照: 已移除（从未 Enable）"); }
}

// 双采样：相隔 250ms 读同一段 32 字节，两次不同说明 .text 还在解密（排除误判）
static void DoubleSampleCheck(unsigned rva, const char* tag)
{
    unsigned char a[32], b[32];
    if (!IsReadable((void*)(g_base + rva), 32)) { LogF("双采样 %s 0x%x 不可读", tag, rva); return; }
    MemCpy(a, (void*)(g_base + rva), 32);
    Sleep(250);
    MemCpy(b, (void*)(g_base + rva), 32);
    LogF("双采样 %s 0x%x（相隔 250ms）: %s", tag, rva,
         MemEq(a, b, 32) ? "两次一致 → .text 已稳定（不是解密时机问题）" : "两次不一致 → 仍在解密！");
}

// ================================================== #A4/#A5 键别名（2026-10-27 E4）=====
// 0x1030B10(武器, 架势类型, 键) -> bool ：技能可用性判定。原生四条件里唯一挡路的是
//          "记录里的键 == 查询键"（0x1030BD6 cmp dword [rcx+0x6C], r14d）
// 0x10201F0(idx, type, key) -> u16 ：行取值（纯读表、零判断）
// 目标：让 g_aliasTarget 键（默认 11 = DOWN_TRIANGLE，原版从未使用）借用 g_aliasSource 键
//       （默认 6 = LAST_TRIANGLE）的归属。只影响目标键，其余原样走原生逻辑。
typedef int  (__fastcall *GateFn)(int weapon, int type, int key);
typedef unsigned short (__fastcall *RowValFn)(int idx, int type, int key);
static GateFn   g_origGate   = 0;
static RowValFn g_origRowVal = 0;
static int      g_logGate    = 0;   // 诊断：已打日志的 gate 次数
static int      g_logRowVal  = 0;   // 诊断：已打日志的 rowval 次数

static int __fastcall GateDetour(int weapon, int type, int key)
{
    int r = g_origGate(weapon, type, key);
    if (!r && g_aliasOn && key == g_aliasTarget)
        r = g_origGate(weapon, type, g_aliasSource);
    if (g_detail && g_logGate < 2000)
    {
        LogF("GATE  weapon=%d type=%d key=%d -> %d%s", weapon, type, key, r,
             (key == g_aliasTarget) ? "  ★目标键" : "");
        ++g_logGate;
    }
    return r;
}

static unsigned short __fastcall RowValDetour(int idx, int type, int key)
{
    int origKey = key;
    if (g_aliasOn && key == g_aliasTarget && (type == 2 || type == 3 || type == 4))
        key = g_aliasSource;
    if (g_detail && g_logRowVal < 2000)
    {
        LogF("ROWVAL idx=%d type=%d key=%d%s -> 读 key=%d", idx, type, origKey,
             (origKey == g_aliasTarget) ? "  ★目标键" : "", key);
        ++g_logRowVal;
    }
    return g_origRowVal(idx, type, key);
}

static void InstallHooks(void)
{
    unsigned char* siteEntry = (unsigned char*)(g_base + g_rvaEntry);
    unsigned char* siteLabel = (unsigned char*)(g_base + g_rvaLabel);
    unsigned char* siteLabelFn = (unsigned char*)(g_base + g_rvaLabelFn);
    MH_STATUS st;
    st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED)
    {
        LogF("MH_Initialize 失败 status=%d，放弃", (int)st);
        return;
    }

    // 装钩前先把指令边界打出来（只读）——这是「0x4084A0 不在指令边界」的直接证据
    DoubleSampleCheck(g_rvaEntry, "主钩点");
    DumpDecode(g_rvaEntry, 64, "主钩点探针(#4 菜单对象)");
    DumpDecode(RVA_MENU_BLOCK, 48, "对照探针(旧文档伪 RVA 0x4084A0)");
    DumpDecode(g_rvaLabel, 48, "标签块探针(#5 行标签)");
    LogF("边界自检: 主钩点 0x%x 干净解码32B=%d ; 伪RVA 0x%x 干净解码32B=%d ; 伪RVA+1 0x%x 干净解码32B=%d",
         g_rvaEntry, CleanCode((unsigned char*)(g_base + g_rvaEntry), 32),
         RVA_MENU_BLOCK, CleanCode((unsigned char*)(g_base + RVA_MENU_BLOCK), 32),
         RVA_MENU_BLOCK_ALT, CleanCode((unsigned char*)(g_base + RVA_MENU_BLOCK_ALT), 32));
    ContrastProbe();

    // ---- #A1 主钩：菜单对象函数入口 ----
    st = MH_CreateHook((LPVOID)siteEntry, (LPVOID)MenuEntryDetour, (LPVOID*)&g_origMenuEntry);
    if (st == MH_OK) st = MH_EnableHook((LPVOID)siteEntry);
    if (st == MH_OK)
    {
        g_hookMenuOk = 1;
        LogF("钩子#A1 已装: 0x%x(菜单对象函数入口) detour=%p trampoline=%p",
             g_rvaEntry, (void*)MenuEntryDetour, (void*)g_origMenuEntry);
    }
    else
    {
        LogF("钩子#A1 装失败: 0x%x status=%d%s", g_rvaEntry, (int)st,
             (st == MH_ERROR_UNSUPPORTED_FUNCTION) ? "（无法反汇编/重定位）" :
             (st == MH_ERROR_MEMORY_ALLOC) ? "（trampoline 分配失败）" : "");
    }

    // ---- #A2 标签块（默认只观察）----
    st = MH_CreateHook((LPVOID)siteLabel, (LPVOID)&Nioh2Menu_LabelDetour, (LPVOID*)&g_origLabel);
    if (st == MH_OK) st = MH_EnableHook((LPVOID)siteLabel);
    if (st == MH_OK)
    {
        g_hookLabelOk = 1;
        LogF("钩子#A2 已装: 0x%x(标签/寄存器观察) detour=%p trampoline=0x%llx takeover=%d",
             g_rvaLabel, (void*)&Nioh2Menu_LabelDetour, g_origLabel, g_takeover);
    }
    else LogF("钩子#A2 装失败: 0x%x status=%d", g_rvaLabel, (int)st);

    // ---- #A3 观察（可选；默认关，因为原 0x454620 也是伪 RVA）----
    if (g_rvaLabelFn)
    {
        st = MH_CreateHook((LPVOID)siteLabelFn, (LPVOID)LabelFnDetour, (LPVOID*)&g_origLabelFn);
        if (st == MH_OK) st = MH_EnableHook((LPVOID)siteLabelFn);
        if (st == MH_OK)
        {
            g_hookLabelFnOk = 1;
            LogF("钩子#A3 已装: 0x%x(观察) detour=%p trampoline=%p", g_rvaLabelFn, (void*)LabelFnDetour, (void*)g_origLabelFn);
        }
        else LogF("钩子#A3 装失败: 0x%x status=%d", g_rvaLabelFn, (int)st);
    }

    // ---- #A4/#A5 键别名（E4：让我们的键借用原生键的归属）----
    if (g_aliasOn)
    {
        LPVOID siteGate = (LPVOID)(g_base + RVA_GATE);
        LPVOID siteRow  = (LPVOID)(g_base + RVA_ROWVAL);

        st = MH_CreateHook(siteGate, (LPVOID)GateDetour, (LPVOID*)&g_origGate);
        if (st == MH_OK) st = MH_EnableHook(siteGate);
        if (st == MH_OK) LogF("钩子#A4 已装: 0x%x(技能可用性判定) 键别名 %d -> %d trampoline=%p",
                              RVA_GATE, g_aliasTarget, g_aliasSource, (void*)g_origGate);
        else LogF("钩子#A4 装失败: 0x%x status=%d", RVA_GATE, (int)st);

        st = MH_CreateHook(siteRow, (LPVOID)RowValDetour, (LPVOID*)&g_origRowVal);
        if (st == MH_OK) st = MH_EnableHook(siteRow);
        if (st == MH_OK) LogF("钩子#A5 已装: 0x%x(行取值) 键别名 %d -> %d trampoline=%p",
                              RVA_ROWVAL, g_aliasTarget, g_aliasSource, (void*)g_origRowVal);
        else LogF("钩子#A5 装失败: 0x%x status=%d", RVA_ROWVAL, (int)st);
    }
    else LogF("键别名未启用（配置 alias 关闭）");

    if (g_hookMenuOk && g_hookLabelOk)
        LogF("MenuLog1 A1+A2 已启用，detail=%d，进菜单后可在退出汇总核对", g_detail);
    else if (g_hookMenuOk)
        LogF("只装了 A1（主钩）：可行 —— A2 只是抓标签 id 的观察点");
    else
        LogF("主钩没装上：本轮拿不到菜单对象；把 ENTRY/探针日志发我（配置里 rvaentry 可换地址）");
    LogF("真相：0x4084A0/0x4548CC 是 dec_init.c 里 Ghidra 的**缩放索引**（×4 才是真 RVA），"
         "真钩点 = 0x1021280 / 0x1152330（从 dinput8.dll 反汇编 FUN_10002620 读出）");
}

static DWORD WINAPI InitThread(LPVOID param)
{
    int sec = 0, ready = 0;

    (void)param;
    LogF("就绪闸 v1.0.1：按原版 prologue 比对（明文/加壳通用），命中即装，最多等 30 秒");

    {
        int e = -9, l = -9;
        while (sec <= 30)
        {
            e = SiteReady(g_rvaEntry, PROLOGUE_ENTRY, PROLOGUE_ENTRY_LEN);
            l = SiteReady(g_rvaLabel, PROLOGUE_LABEL, PROLOGUE_LABEL_LEN);
            if (e == 1 && l == 1) { ready = 1; break; }
            if (sec == 0 || sec == 1 || sec == 5 || sec == 10 || sec == 20 || sec == 30)
                LogF("探测（%d 秒）: 主入口 0x%x = %s ; 标签块 0x%x = %s",
                     sec, g_rvaEntry, ReadyName(e), g_rvaLabel, ReadyName(l));
            if (sec == 30) break;
            Sleep(1000);
            ++sec;
        }

        if (!ready)
        {
            LogF("等满 30 秒仍未命中原版 prologue：主入口=%s 标签块=%s", ReadyName(e), ReadyName(l));
            DumpMemVsDisk(g_rvaEntry, PROLOGUE_ENTRY, PROLOGUE_ENTRY_LEN);
            DumpMemVsDisk(g_rvaLabel, PROLOGUE_LABEL, PROLOGUE_LABEL_LEN);
            LogF("CleanCode 参考（不再当判据）: 主入口 32B=%d 标签块 32B=%d",
                 CleanCode((unsigned char*)(g_base + g_rvaEntry), 32),
                 CleanCode((unsigned char*)(g_base + g_rvaLabel), 32));
            if (!g_allowUnknown)
            {
                LogF("放弃装钩（安全失败，一个字节都不写）。排查提示：本 mod 针对 nioh2.exe 1.28.8.0；"
                     "若你的游戏确实是这个版本，请把本日志前 40 行发给作者");
                return 0;
            }
            LogF("allowunknown=1：按未知版本继续装钩（风险自负）");
        }
    }

    LogF("就绪：用时约 %d 秒（exeBase=0x%llx SizeOfImage=0x%llx）", sec, g_base, g_modSize);
    DumpSite(g_rvaEntry);
    DumpSite(RVA_MENU_BLOCK);
    DumpSite(g_rvaLabel);

    ResolveKeys();
    InstallHooks();

    if (g_sniff)
    {
        HANDLE th = CreateThread(0, 0, SniffThread, 0, 0, 0);
        if (th) { CloseHandle(th); LogF("已创建菜单嗅探线程（钩子一被调用就开始扫内存）"); }
        else LogF("嗅探线程创建失败 err=%u（不影响钩子）", GetLastError());
    }
    return 0;
}

// ================================================================= DllMain ===
BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID reserved)
{
    (void)reserved;

    if (reason == DLL_PROCESS_ATTACH)
    {
        DWORD n;
        HANDLE hExe;
        unsigned char* dos;

        n = GetModuleFileNameA(hModule, g_selfPath, PATHBUF - 1);
        if (n == 0 || n >= PATHBUF - 1) g_selfPath[0] = 0;
        else g_selfPath[n] = 0;

        CopyStr(g_logPath, g_selfPath); StripExt(g_logPath);
        CopyStr(g_cfgPath, g_logPath);
        AppendStr(g_logPath, ".log");
        AppendStr(g_cfgPath, ".txt");

        InitializeCriticalSection(&g_lock);
        g_lockOk = 1;

        g_hLog = CreateFileA(g_logPath, GENERIC_WRITE, FILE_SHARE_READ,
                             0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);

        n = GetModuleFileNameA(0, g_exePath, PATHBUF - 1);
        if (n == 0 || n >= PATHBUF - 1) g_exePath[0] = 0;
        else g_exePath[n] = 0;

        hExe = GetModuleHandleA(0);
        g_base = (unsigned long long)hExe;
        dos = hExe ? (unsigned char*)hExe : 0;
        if (dos)
        {
            unsigned nt = *(unsigned*)(dos + 0x3C);
            if (IsReadable(dos + nt, 0x18 + 0x40))
                g_modSize = *(unsigned*)(dos + nt + 0x18 + 0x38);   // OptionalHeader.SizeOfImage
        }

        LogF("========== Nioh2Menu_v2.asi (E3 菜单加行 v2 · 钩点修复) 加载 ==========");
        LogF("本模块: %s", g_selfPath);
        LogF("日志: %s", g_logPath);
        LogF("配置: %s", g_cfgPath);
        LogF("游戏 exe: %s", g_exePath);
        LogF("pid %u tid %u exeBase=0x%llx SizeOfImage=0x%llx",
             GetCurrentProcessId(), GetCurrentThreadId(), g_base, g_modSize);

        LoadConfig();

        if (g_disabled)
        {
            LogF("配置里 disable=1：只加载、不装钩（游戏完全不受影响）");
            return TRUE;
        }

        LogF("计划: 每架势组追加 %d 行, 标签=\"%s\", %d 个 id 做替换, 调用者区间闸=%s",
             g_nKeys, g_labelUtf8, g_nIds, g_winSet ? "开" : "关");
        LogF("钩点: 主入口=0x%x 标签块=0x%x 观察函数=0x%x sniff=%d takeover=%d",
             g_rvaEntry, g_rvaLabel, g_rvaLabelFn, g_sniff, g_takeover);

        {
            HANDLE th = CreateThread(0, 0, InitThread, 0, 0, 0);
            if (th) { CloseHandle(th); LogF("已创建初始化线程（等 .text 解密后装钩）"); }
            else LogF("CreateThread 失败 err=%u", GetLastError());
        }
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        LogF("========== 卸载（加行 %d 次 / 生效 %d 次 / 拒绝 %d 次 / 入口调用 %d 次 / 标签块 %d 次 / 观察函数 %d 次 / 接管 %d 次） ==========",
             g_extended, (int)g_menuApplied, g_rejects, (int)g_menuCalls,
              (int)g_labelCalls, (int)g_labelFnCalls, (int)g_labelTaken);
        if (g_hLog != INVALID_HANDLE_VALUE) { CloseHandle(g_hLog); g_hLog = INVALID_HANDLE_VALUE; }
    }
    return TRUE;
}

// ======================================================= 离线自检入口 ========
// 只在 /DNIOH2MENU_SELFTEST 编译时打开：让 test_menu.exe 能直接调菜单克隆逻辑，
// 用合成的假菜单做单元测试（不需要游戏）。
#ifdef NIOH2MENU_SELFTEST
void Nioh2Menu_TestInit(const char* logPath, const char* keyName, const char* label,
                        const unsigned* ids, int nIds)
{
    int i;
    InitializeCriticalSection(&g_lock);
    g_lockOk = 1;
    g_hLog = CreateFileA(logPath, GENERIC_WRITE, FILE_SHARE_READ,
                         0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    g_nKeys = 1;
    CopyStr(g_keyName[0], keyName);
    g_keyPtr[0] = (void*)g_keyName[0];
    g_nIds = nIds;
    for (i = 0; i < nIds && i < MAX_IDS; ++i) g_ids[i] = ids[i];
    CopyStr(g_labelUtf8, label);
    BuildLabel();
}
void* Nioh2Menu_TestExtend(void* menu, unsigned wt) { return ExtendMenu(menu, wt); }
void* Nioh2Menu_TestLabelPtr(void) { return (void*)g_labelW; }
int   Nioh2Menu_TestRejects(void) { return g_rejects; }
int   Nioh2Menu_TestExtended(void) { return g_extended; }
void  Nioh2Menu_TestSetKey(unsigned idx, void* ptr) { if (idx < MAX_KEYS) g_keyPtr[idx] = ptr; }
int   Nioh2Menu_TestShape(void* rc) { RCShape sh; return CheckRCShape((unsigned char*)rc, &sh); }
int   Nioh2Menu_TestMenuShape(void* menu) { return ProbeMenuShape(menu, "SELFTEST"); }
void  Nioh2Menu_TestSetTakeover(int v) { g_takeover = v ? 1 : 0; }
int   Nioh2Menu_TestGetTakeover(void) { return g_takeover; }
unsigned Nioh2Menu_TestPickWeapon(void* a, void* b, void* c) { return PickWeapon(a, b, c); }
int   Nioh2Menu_TestIsClone(void* p) { return IsOurClone(p); }
int   Nioh2Menu_TestIsOurRow(unsigned long long p) { return IsOurRowPtr(p); }
void  Nioh2Menu_TestSetIdMode(int v) { g_idMode = v ? 1 : 0; }
unsigned long long Nioh2Menu_TestRC(void* menu) { return *(unsigned long long*)((unsigned char*)menu + MENU_RC_OFF); }
int   Nioh2Menu_TestTaken(void) { return (int)g_labelTaken; }
int   Nioh2Menu_TestDumpRow(unsigned long long p) { DumpRow("SELFTEST", p); return 1; }
void  Nioh2Menu_TestSetCtx(unsigned long long rdi, unsigned edx, unsigned esi)
{
    g_labelCtx[5] = rdi; g_labelCtx[3] = edx; g_labelCtx[4] = esi;
}
void* Nioh2Menu_TestProbe(void) { return MenuLabelProbe2(); }
unsigned Nioh2Menu_TestLbRowId(void) { return g_lbRowId; }
void  Nioh2Menu_TestSetForceTake(int v) { g_forceTake = v ? 1 : 0; }
// ---- 2026-10-29 新增：指针形状闸 / 白名单 / SEH 的可测入口（离线自检用）--------
int   Nioh2Menu_TestCanonPtr(unsigned long long p) { return IsCanonUserPtr(p); }
int   Nioh2Menu_TestKnownLabelId(unsigned id) { return IsKnownLabelId(id); }
int   Nioh2Menu_TestPlausibleRow(unsigned long long p) { return IsPlausibleRowPtr(p); }
unsigned long long Nioh2Menu_TestSafeReadQword(unsigned long long p, int* ok) { return SafeReadQword(p, ok); }
unsigned Nioh2Menu_TestWhitelistCount(void) { return LABEL_ID_WL_COUNT; }
unsigned Nioh2Menu_TestWhitelistAt(unsigned i)
{
    return (i < LABEL_ID_WL_COUNT) ? g_labelIdWhitelist[i] : 0xFFFFFFFFu;
}
// 故意不带 IsReadable 的裸读：用来验证「这个 build 里 __try/__except 真的收得住 AV」
// （也就是修法的 ① 这一层机制本身有效，而不是靠 IsReadable 碰运气）
int   Nioh2Menu_TestSehRawRead(unsigned long long p, unsigned long long* out)
{
    unsigned long long v = 0;
    __try { v = *(unsigned long long*)p; }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (out) *out = 0; return 0; }
    if (out) *out = v;
    return 1;
}
int   Nioh2Menu_TestSetBase(unsigned long long base, unsigned long long size)
{
    g_base = base; g_modSize = size; return 1;    // 只给离线自检模拟「取到基址」的情况
}
/* v1.0.1 新增：就绪闸可离线验证。返回 1=prologue 命中 / 0=字节不符 / -1=不可读。
   自检里把一块内存当「假 exe」：写入原版 prologue 应命中；改成密文应拒绝；
   释放后应报不可读。 */
int   Nioh2Menu_TestGateEntry(void)
{
    return SiteReady(g_rvaEntry, PROLOGUE_ENTRY, PROLOGUE_ENTRY_LEN);
}
int   Nioh2Menu_TestGateLabel(void)
{
    return SiteReady(g_rvaLabel, PROLOGUE_LABEL, PROLOGUE_LABEL_LEN);
}
unsigned Nioh2Menu_TestEntryRva(void) { return g_rvaEntry; }
unsigned Nioh2Menu_TestLabelRva(void) { return g_rvaLabel; }
int   Nioh2Menu_TestPrologueCopy(unsigned char* dst, unsigned cap)
{
    unsigned i;
    if (!dst || cap < PROLOGUE_ENTRY_LEN + PROLOGUE_LABEL_LEN) return 0;
    for (i = 0; i < PROLOGUE_ENTRY_LEN; ++i) dst[i] = PROLOGUE_ENTRY[i];
    for (i = 0; i < PROLOGUE_LABEL_LEN; ++i) dst[PROLOGUE_ENTRY_LEN + i] = PROLOGUE_LABEL[i];
    return (int)(PROLOGUE_ENTRY_LEN + PROLOGUE_LABEL_LEN);
}
unsigned Nioh2Menu_TestPrologueLen(int which) { return which ? PROLOGUE_LABEL_LEN : PROLOGUE_ENTRY_LEN; }
void  Nioh2Menu_TestSetDump(int v) { g_dumpRow = v ? 1 : 0; }
int   Nioh2Menu_TestGetDump(void) { return g_dumpRow; }
#endif
