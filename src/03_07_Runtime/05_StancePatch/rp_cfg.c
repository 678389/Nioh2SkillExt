/* ============================================================================
 *  rp_cfg.c  —  环境变量 + ini 解析（只依赖 kernel32）
 * ========================================================================== */
#include <windows.h>

#include "rp_cfg.h"
#include "rp_log.h"

#define RP_ENV_NAME "NIOH2_STANCE_ALL"
#define RP_INI_NAME "Nioh2StancePatch_v2.ini"

static int rp_lower(int c) { return (c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c; }

static int rp_eq_ci(const char* a, const char* b)
{
    while (*a && *b) {
        if (rp_lower((unsigned char)*a) != rp_lower((unsigned char)*b)) return 0;
        ++a; ++b;
    }
    return (*a == 0 && *b == 0) ? 1 : 0;
}

/* "0"/"off"/"no" ⇒ 0（关）；空/缺省 ⇒ 1 */
static int rp_value_on(const char* v)
{
    char buf[16];
    unsigned n = 0;
    const char* p = v;
    if (v == NULL) return 1;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == 0) return 1;
    while (*p && n + 1u < (unsigned)sizeof(buf)) buf[n++] = *p++;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t' || buf[n - 1] == '\r' ||
                     buf[n - 1] == '\n')) buf[--n] = 0;
    if (rp_eq_ci(buf, "0") || rp_eq_ci(buf, "off") || rp_eq_ci(buf, "no")) return 0;
    return 1;
}

static long rp_value_num(const char* v, long dflt)
{
    long v2 = 0;
    int  any = 0;
    const char* p = v;
    if (v == NULL) return dflt;
    while (*p == ' ' || *p == '\t') ++p;
    while (*p >= '0' && *p <= '9') { v2 = v2 * 10 + (*p - '0'); ++p; any = 1; }
    return any ? v2 : dflt;
}

/* 就地裁掉首尾空白（返回新首指针） */
static char* rp_trim(char* s)
{
    char* e;
    while (*s == ' ' || *s == '\t') ++s;
    e = s;
    while (*e) ++e;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) --e;
    *e = 0;
    return s;
}

static void rp_parse_ini(const char* buf, unsigned len, RpCfg* c)
{
    char  sec[64];
    unsigned i = 0;
    int inStance = 0;

    sec[0] = 0;
    while (i < len) {
        char  line[256];
        unsigned n = 0;
        char* p;
        while (i < len && buf[i] != '\n' && n + 1u < (unsigned)sizeof(line)) line[n++] = buf[i++];
        line[n] = 0;
        if (i < len && buf[i] == '\n') ++i;
        p = rp_trim(line);
        if (*p == 0 || *p == ';' || *p == '#') continue;
        if (*p == '[') {
            char* q = p + 1;
            unsigned k = 0;
            while (*q && *q != ']' && k + 1u < (unsigned)sizeof(sec)) sec[k++] = *q++;
            sec[k] = 0;
            {
                char* t = rp_trim(sec);
                unsigned m = 0;
                while (t[m]) { sec[m] = t[m]; ++m; }
                sec[m] = 0;
            }
            inStance = rp_eq_ci(sec, "stance");
            continue;
        }
        if (!inStance) continue;
        {
            char* eq = p;
            char* key;
            char* val;
            while (*eq && *eq != '=') ++eq;
            if (*eq != '=') continue;
            *eq = 0;
            key = rp_trim(p);
            val = rp_trim(eq + 1);
            if (rp_eq_ci(key, "enabled")) {
                c->iniEnabledRaw = rp_value_on(val);
            } else if (rp_eq_ci(key, "log")) {
                c->logLevel = (int)rp_value_num(val, 1);
            } else if (rp_eq_ci(key, "interval_ms")) {
                long v = rp_value_num(val, 250);
                if (v < 50) v = 50;
                if (v > 60000) v = 60000;
                c->intervalMs = (unsigned)v;
            } else if (rp_eq_ci(key, "verify_hash")) {
                c->verifyHash = rp_value_on(val);
            }
        }
    }
}

void RpCfgLoad(RpCfg* c, void* selfModule)
{
    char  envBuf[32];
    DWORD n;

    if (c == NULL) return;
    c->enabled = 1;
    c->logLevel = 1;
    c->intervalMs = 250;
    c->verifyHash = 1;
    c->envForceOff = 0;
    c->iniFound = 0;
    c->iniEnabledRaw = -1;
    c->iniPath[0] = 0;

    /* ---- ini：asi 同目录（全走 W API，路径里带中文也不会错） ---- */
    {
        wchar_t wdir[MAX_PATH];
        wchar_t wpath[MAX_PATH];
        wchar_t* p;
        wchar_t* slash = wdir;
        DWORD m = GetModuleFileNameW((HMODULE)selfModule, wdir, (DWORD)(sizeof(wdir) / sizeof(wdir[0])));
        if (m != 0 && m < (DWORD)(sizeof(wdir) / sizeof(wdir[0]))) {
            for (p = wdir; *p; ++p) if (*p == L'\\' || *p == L'/') slash = p;
            if (slash != wdir) {
                unsigned k = 0;
                unsigned i;
                slash[1] = 0;
                while (wdir[k]) { wpath[k] = wdir[k]; ++k; }
                for (i = 0; RP_INI_NAME[i] && k + 1u < (unsigned)(sizeof(wpath) / sizeof(wpath[0])); ++i)
                    wpath[k++] = (wchar_t)(unsigned char)RP_INI_NAME[i];
                wpath[k] = 0;

                {
                    HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                    if (h != INVALID_HANDLE_VALUE) {
                        char  buf[8192];
                        DWORD got = 0;
                        if (ReadFile(h, buf, (DWORD)sizeof(buf), &got, NULL) && got > 0) {
                            c->iniFound = 1;
                            rp_parse_ini(buf, (unsigned)got, c);
                        }
                        CloseHandle(h);
                    }
                }
                /* 日志里显示用：UTF-8 化（与日志其它行同一编码） */
                {
                    char u8[MAX_PATH * 4];
                    int n8 = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, u8, (int)sizeof(u8), NULL, NULL);
                    if (n8 > 0) {
                        unsigned k2 = 0;
                        while (u8[k2] && k2 + 1u < (unsigned)sizeof(c->iniPath)) { c->iniPath[k2] = u8[k2]; ++k2; }
                        c->iniPath[k2] = 0;
                    }
                }
            }
        }
    }

    /* ---- 环境变量（最高优先，只能"关"） ---- */
    n = GetEnvironmentVariableA(RP_ENV_NAME, envBuf, (DWORD)sizeof(envBuf));
    if (n > 0 && n < (DWORD)sizeof(envBuf) && !rp_value_on(envBuf)) c->envForceOff = 1;

    /* ---- 合成 ---- */
    if (c->envForceOff) c->enabled = 0;
    else if (c->iniEnabledRaw == 0) c->enabled = 0;
    else c->enabled = 1;

    if (c->logLevel < 0) c->logLevel = 0;
    if (c->logLevel > 2) c->logLevel = 2;
}
