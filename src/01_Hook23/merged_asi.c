/* 插件生命周期。按 K1、K3、K2 的顺序安装，共享同一组 TLS 索引。 */
#include <windows.h>
#include <stdint.h>

#include "hook1.h"
#include "hook2.h"
#include "hook3.h"
#include "k23_glue.h"
#include "k23_diag.h"

static int g_k23_ok1 = 0;
static int g_k23_ok2 = 0;
static int g_k23_ok3 = 0;

static char* k23_int(char* p, int v)
{
    char t[8];
    int  n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v != 0);
    while (n > 0) *p++ = t[--n];
    return p;
}

static char* k23_txt(char* p, const char* s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char* k23_long(char* p, long v)
{
    char t[24];
    int  n = 0;
    unsigned long u;
    if (v < 0) { *p++ = '-'; u = (unsigned long)(-(v + 1)) + 1ul; } else u = (unsigned long)v;
    do { t[n++] = (char)('0' + (u % 10ul)); u /= 10ul; } while (u != 0);
    while (n > 0) *p++ = t[--n];
    return p;
}

static void k23_log_counters(void)
{
    char  buf[512];
    char  tmp[128];
    char* p = k23_txt(buf, "K23: COUNTERS ");

    if (hook1_summary_field(tmp, (unsigned)sizeof(tmp), Hook1GetCounters()) != 0)
        p = k23_txt(p, tmp);
    else
        p = k23_txt(p, "hook1 calls=?");

    p = k23_txt(p, " | ");
    if (hook2_summary_field(tmp, (unsigned)sizeof(tmp), Hook2GetCounters()) != 0)
        p = k23_txt(p, tmp);
    else
        p = k23_txt(p, "hook2 calls=?");

    p = k23_txt(p, " | hook3 calls=");
    p = k23_long(p, (long)g_dsh_hits);
    p = k23_txt(p, " passthru=");
    p = k23_long(p, (long)g_dsh_passthru);
    p = k23_txt(p, " private=");
    p = k23_long(p, (long)g_dsh_private);
    *p = 0;
    k23_log(buf);
}

static void k23_install_all(void)
{
    HMODULE host = GetModuleHandleW(NULL);

    (void)hook1_skip_group0_load_env();

    k23_log("K23: install sequence begin: hook1 0x87BF70 first (group0-skip master switch "
            "NIOH2_K23_SKIP_GROUP0, default OFF = record untouched), "
            "then hook3 0x7D8D60 (31 slots minus col 10), then hook2 0x87BE70");

    {
        int rc = Hook1Install();
        if (rc == 0) {
            g_k23_ok1 = 1;
            k23_log("K23: HOOK1 = INSTALLED");
        } else {
            char  buf[180];
            char* p = k23_txt(buf, "K23: HOOK1 = NOT INSTALLED rc=");
            p = k23_int(p, rc);
            p = k23_txt(p, " (independent: hook3/hook2 will still be attempted)");
            *p = 0;
            k23_log(buf);
        }
    }

    if (DshInstallHook3((uint8_t*)host)) {
        g_k23_ok3 = 1;
        k23_log("K23: HOOK3 = INSTALLED");
    } else {
        k23_log("K23: HOOK3 = NOT INSTALLED (independent: hook2 will still be attempted)");
    }

    {
        int rc = Hook2Install();
        if (rc == 0) {
            g_k23_ok2 = 1;
            k23_log("K23: HOOK2 = INSTALLED");
        } else {
            char  buf[180];
            char* p = k23_txt(buf, "K23: HOOK2 = NOT INSTALLED rc=");
            p = k23_int(p, rc);
            *p = 0;
            k23_log(buf);
        }
    }

    {
        char  buf[300];
        char* p = k23_txt(buf, "K23: INSTALL SUMMARY hook1=");
        p = k23_txt(p, g_k23_ok1 ? "OK" : "FAIL");
        p = k23_txt(p, " hook3=");
        p = k23_txt(p, g_k23_ok3 ? "OK" : "FAIL");
        p = k23_txt(p, " hook2=");
        p = k23_txt(p, g_k23_ok2 ? "OK" : "FAIL");
        p = k23_txt(p, (g_k23_ok1 && g_k23_ok2 && g_k23_ok3)
                        ? " (full chain: hook1 accepts -> hook2 writes d008 -> hook3 reads it)"
                        : " (one-dead-one-alive is allowed by design; each alive hook behaves exactly as when installed alone)");
        *p = 0;
        k23_log(buf);
    }

#if !defined(K23_NO_DIAG)
    {
        char  buf[300];
        char* p = k23_txt(buf, "K23: DIAG ");
        p += k23_diag_state_text(p, (unsigned)(sizeof(buf) - (size_t)(p - buf)));
        p = k23_txt(p, " | lines: EV=per press, HB=500ms, W2=d008 write, R10=group bytes");
        *p = 0;
        k23_log(buf);
    }
#endif
}

static DWORD WINAPI k23_install_thread(LPVOID param)
{
    (void)param;
    k23_install_all();
    return 0;
}

static void k23_uninstall_all(void)
{
    k23_log("K23: uninstall sequence begin (reverse order: hook2 first, then hook3, then hook1, then shared TLS)");
    Hook2Uninstall();       /* 自身有 g_installed 守卫，未装则直接返回 */
    DshUninstallHook3();
    Hook1Uninstall();
    k23_log_counters();
    k23_diag_summary();
    dsh_tls_exit();
    k23_log("K23: uninstall done; shared TLS indices freed");
}

BOOL APIENTRY DllMain(HMODULE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        g_k23_self_module = inst;

        (void)hook1_skip_group0_load_env();

        k23_diag_init(k23_log);
        k23_banner(inst, (HMODULE)GetModuleHandleW(NULL));
        CloseHandle(CreateThread(NULL, 0, k23_install_thread, NULL, 0, NULL));
    } else if (reason == DLL_PROCESS_DETACH) {
        /* reserved != NULL ⇒ 进程正在退出，站点随进程一起消失，不做反序卸载 */
        if (reserved == NULL)
            k23_uninstall_all();
    }
    return TRUE;
}
