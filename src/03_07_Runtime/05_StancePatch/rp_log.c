/* ============================================================================
 *  rp_log.c  —  拼串器 + 追加日志（只依赖 kernel32）
 * ========================================================================== */
#include <windows.h>
#include <string.h>

#include "rp_log.h"

/* ------------------------------------------------------------------ 拼串 --- */
void RpSbInit(RpSb* b, char* buf, unsigned cap)
{
    b->p = buf;
    b->end = buf + (cap ? (cap - 1) : 0);
    b->ovf = 0;
    if (cap) buf[0] = 0;
}

static void rp_put(RpSb* b, char c)
{
    if (b->p < b->end) *b->p++ = c; else b->ovf = 1;
    *b->p = 0;
}

void RpTxt(RpSb* b, const char* s)
{
    if (s == NULL) return;
    while (*s) rp_put(b, *s++);
}

void RpHexRaw(RpSb* b, uint64_t v, int nibbles)
{
    static const char D[] = "0123456789ABCDEF";
    int i;
    for (i = nibbles - 1; i >= 0; --i) rp_put(b, D[(v >> (i * 4)) & 0xFu]);
}

void RpHex(RpSb* b, uint64_t v, int nibbles)
{
    RpTxt(b, "0x");
    RpHexRaw(b, v, nibbles);
}

void RpDec(RpSb* b, long long v)
{
    char t[24];
    int n = 0;
    unsigned long long u;
    if (v < 0) { rp_put(b, '-'); u = (unsigned long long)(-(v + 1)) + 1ull; }
    else       { u = (unsigned long long)v; }
    do { t[n++] = (char)('0' + (u % 10ull)); u /= 10ull; } while (u != 0);
    while (n > 0) rp_put(b, t[--n]);
}

void RpBytes(RpSb* b, const uint8_t* p, unsigned n)
{
    static const char D[] = "0123456789ABCDEF";
    unsigned i;
    for (i = 0; i < n; ++i) {
        rp_put(b, D[p[i] >> 4]);
        rp_put(b, D[p[i] & 0xFu]);
        rp_put(b, ' ');
    }
}

/* ------------------------------------------------------------------ 日志 --- */
static HANDLE g_h = INVALID_HANDLE_VALUE;

int RpLogIsOpen(void) { return g_h != INVALID_HANDLE_VALUE; }

int RpLogOpen(void* selfModule, const char* fileName)
{
    wchar_t wpath[MAX_PATH];
    wchar_t* slash = wpath;
    wchar_t* p;
    DWORD n;
    unsigned k;

    n = GetModuleFileNameW((HMODULE)selfModule, wpath, (DWORD)(sizeof(wpath) / sizeof(wpath[0])));
    if (n == 0 || n >= (DWORD)(sizeof(wpath) / sizeof(wpath[0]))) { g_h = INVALID_HANDLE_VALUE; return 0; }
    for (p = wpath; *p; ++p) if (*p == L'\\' || *p == L'/') slash = p;
    if (slash == wpath) { g_h = INVALID_HANDLE_VALUE; return 0; }
    slash[1] = 0;
    p = wpath;
    while (*p) ++p;
    for (k = 0; fileName[k] && (p - wpath) + k + 1u < (unsigned)(sizeof(wpath) / sizeof(wpath[0])); ++k)
        p[k] = (wchar_t)(unsigned char)fileName[k];
    p[k] = 0;                                   /* 日志名是 ASCII，逐个升宽即可 */

    g_h = CreateFileW(wpath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    return (g_h != INVALID_HANDLE_VALUE) ? 1 : 0;
}

void RpLogClose(void)
{
    if (g_h != INVALID_HANDLE_VALUE) { CloseHandle(g_h); g_h = INVALID_HANDLE_VALUE; }
}

void RpLog(const char* msg)
{
    char line[1024];
    RpSb b;
    SYSTEMTIME st;
    DWORD wr = 0;

    GetLocalTime(&st);
    RpSbInit(&b, line, (unsigned)sizeof(line));
    rp_put(&b, '[');
    if (st.wHour < 10) rp_put(&b, '0');
    RpDec(&b, st.wHour); rp_put(&b, ':');
    if (st.wMinute < 10) rp_put(&b, '0');
    RpDec(&b, st.wMinute); rp_put(&b, ':');
    if (st.wSecond < 10) rp_put(&b, '0');
    RpDec(&b, st.wSecond); rp_put(&b, '.');
    if (st.wMilliseconds < 100) rp_put(&b, '0');
    if (st.wMilliseconds < 10) rp_put(&b, '0');
    RpDec(&b, st.wMilliseconds);
    RpTxt(&b, "] ");
    RpTxt(&b, msg);
    rp_put(&b, '\r'); rp_put(&b, '\n');

    if (g_h != INVALID_HANDLE_VALUE) WriteFile(g_h, line, (DWORD)(b.p - line), &wr, NULL);
    OutputDebugStringA(line);
}
