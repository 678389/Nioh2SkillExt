/* 连接 K2 和 K3 的线程槽，提供安装检查、构建标识与日志接口。 */
#include "k23_glue.h"
#include "hook1.h"      /* hook1_skip_group0_state_text：横幅要打印 group0-skip 总闸状态 */
#include "k23_diag.h"

#include <string.h>

#if __has_include("k23_build.h")
#  include "k23_build.h"
#else
#  define K23_BUILD_STAMP "unstamped"
#  define K23_BUILD_ASI   "Nioh2Hook23.asi"
#endif

volatile long g_k23_tls_bad_block = 0;

#ifdef K23_NEGATIVE_CONTROL

static void* g_neg_d008 = NULL;
#endif

/* ---- 十六进制格式化（所有构建都编译，自检直接压）---- */
static char* k23_hex(char* p, uint64_t v, int digits)
{
    k23_hex_str(p, (size_t)digits + 1u, v, digits);
    return p + digits;
}

int k23_hex_str(char* out, size_t cap, uint64_t v, int digits)
{
    static const char H[] = "0123456789ABCDEF";
    int i;

    if (out == NULL || cap == 0)
        return 0;
    if (digits < 1)
        digits = 1;
    if (digits > 16)
        digits = 16;
    if ((size_t)digits + 1u > cap)
        return 0;

    for (i = 0; i < digits; ++i)
        out[i] = H[(v >> (4 * (digits - 1 - i))) & 0xFu];
    out[digits] = 0;
    return digits;
}

#if defined(HOOK2_WITH_MINHOOK) || defined(DSH_BUILD_INSTALL) || defined(K23_LOG_ENABLED)
HMODULE g_k23_self_module = NULL;
#endif

int k23_readable(const void* p, size_t n)
{
    uintptr_t a = (uintptr_t)p;
    uintptr_t end;

    if (p == NULL || n == 0)
        return 0;
    end = a + n;
    if (end < a)
        return 0;

    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery((LPCVOID)a, &mbi, sizeof mbi) == 0)
            return 0;
        if (mbi.State != MEM_COMMIT)
            return 0;
        if (mbi.Protect == 0 || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
            return 0;
        a = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    }
    return 1;
}

void* k23_tls_get(uint32_t block)
{
    if (block == HOOK2_TLS_D008) {
#ifdef K23_NEGATIVE_CONTROL
        return g_neg_d008;
#else
        return dsh_tls_get_pair();
#endif
    }

    {
        DshTlsAgg* agg = dsh_tls_get_agg(); /* 首用零初始化；失败返回 NULL */
        if (agg == NULL)
            return NULL;
        if (block == HOOK2_TLS_D010)
            return (void*)&agg->follow;     /* +0x38，0x18 B */
        if (block == HOOK2_TLS_D018)
            return (void*)&agg->release;    /* +0x00，0x20 B */
    }
    InterlockedIncrement(&g_k23_tls_bad_block);
    return NULL;
}

void k23_tls_set(uint32_t block, void* value)
{
    if (block == HOOK2_TLS_D008) {
#ifdef K23_NEGATIVE_CONTROL
        g_neg_d008 = value;
        return;
#else
        dsh_tls_set_pair((DshTlsPair*)value);   /* 契约 C3：存指针，不拷贝结构体 */
        return;
#endif
    }
    /* d010/d018 落在聚合块内的固定偏移，没有"换块"语义：真被调用就是调用方写错，
     * 计数并不改任何字节（比静默忽略更容易在自检/日志里被抓到）。 */
    InterlockedIncrement(&g_k23_tls_bad_block);
}

#if defined(HOOK2_WITH_MINHOOK) || defined(DSH_BUILD_INSTALL) || defined(K23_LOG_ENABLED)

static char g_k23_logpath[MAX_PATH];
static int  g_k23_logpath_ready = 0;

static void k23_resolve_path(void)
{
    char mod[MAX_PATH];
    DWORD n;
    DWORD i;

    if (g_k23_logpath_ready)
        return;

    n = GetModuleFileNameA(g_k23_self_module, mod, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        lstrcpyA(g_k23_logpath, "Nioh2Hook23.log");
        g_k23_logpath_ready = 1;
        return;
    }
    i = n;
    while (i > 0 && mod[i - 1] != '\\' && mod[i - 1] != '/')
        --i;
    mod[i] = 0;
    if (i + 24 >= MAX_PATH) {
        lstrcpyA(g_k23_logpath, "Nioh2Hook23.log");
        g_k23_logpath_ready = 1;
        return;
    }
    lstrcpyA(mod + i, "Nioh2Hook23.log");
    lstrcpyA(g_k23_logpath, mod);
    g_k23_logpath_ready = 1;
}

const char* k23_log_path(void)
{
    k23_resolve_path();
    return g_k23_logpath;
}

void k23_log(const char* msg)
{
    HANDLE h;
    DWORD wrote = 0;

    if (msg == NULL)
        return;
    k23_resolve_path();

    h = CreateFileA(g_k23_logpath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(h, 0, NULL, FILE_END);
    WriteFile(h, msg, (DWORD)lstrlenA(msg), &wrote, NULL);
    WriteFile(h, "\r\n", 2, &wrote, NULL);
    CloseHandle(h);
}

static char* k23_str(char* p, const char* s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static char* k23_dec(char* p, int64_t v)
{
    char     tmp[24];
    int      n = 0;
    uint64_t u;
    if (v < 0) { *p++ = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else u = (uint64_t)v;
    do { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u != 0);
    while (n > 0)
        *p++ = tmp[--n];
    return p;
}

void k23_log_hex(const char* prefix, uint64_t value, int digits)
{
    char  buf[256];
    char* p = k23_str(buf, prefix);
    p = k23_hex(p, value, digits);
    *p = 0;
    k23_log(buf);
}

void k23_log_dec(const char* prefix, int32_t value)
{
    char  buf[256];
    char* p = k23_str(buf, prefix);
    p = k23_dec(p, (int64_t)value);
    *p = 0;
    k23_log(buf);
}

void k23_banner(HMODULE self_mod, HMODULE host_mod)
{
    char        buf[1024];
    char        mod[MAX_PATH];
    const char* base;
    char*       p;
    DWORD       n;
    HANDLE      h;
    DWORD       wrote = 0;

    g_k23_self_module = self_mod;
    g_k23_logpath_ready = 0;
    k23_resolve_path();

    base = "Nioh2Hook23.asi";
    n = GetModuleFileNameA(self_mod, mod, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        DWORD i = n;
        while (i > 0 && mod[i - 1] != '\\' && mod[i - 1] != '/')
            --i;
        if (mod[i] != 0)
            base = mod + i;
    }

    p = k23_str(buf, "K23 BANNER | asi=");
    p = k23_str(p, base);
    p = k23_str(p, " | build=");
    p = k23_str(p, K23_BUILD_STAMP);
    p = k23_str(p, " | input=88ADDCA2714C routes=50CC1FE9F687");
    p = k23_str(p, " | self_mod=0x");
    p = k23_hex(p, (uint64_t)(uintptr_t)self_mod, 16);
    p = k23_str(p, " | host_mod=0x");
    p = k23_hex(p, (uint64_t)(uintptr_t)host_mod, 16);
    p = k23_str(p, " | pid=");
    p = k23_dec(p, (int64_t)GetCurrentProcessId());

    p = k23_str(p, " | ");
    p += hook1_skip_group0_state_text(p, (unsigned)(sizeof(buf) - (size_t)(p - buf)));

#if !defined(K23_NO_DIAG)
    p = k23_str(p, " | ");
    p += k23_diag_state_text(p, (unsigned)(sizeof(buf) - (size_t)(p - buf)));
#endif
    p = k23_str(p, " | log=");
    p = k23_str(p, "Nioh2Hook23.log");
    *p = 0;

    /* CREATE_ALWAYS ⇒ 横幅一定落在最前面（若同一目录被两个进程加载，
     * 后加载者的横幅会覆盖先加载者的 —— 这是刻意的：日志只描述"这一次加载"）。 */
    h = CreateFileA(g_k23_logpath, GENERIC_WRITE, FILE_SHARE_READ,
                    NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    WriteFile(h, buf, (DWORD)lstrlenA(buf), &wrote, NULL);
    WriteFile(h, "\r\n", 2, &wrote, NULL);
    CloseHandle(h);
}

#endif /* 日志构建 */
