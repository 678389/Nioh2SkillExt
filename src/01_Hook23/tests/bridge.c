/* Test binary only. Reuse the static production detour and TLS / original call adapters.
   Never call Hook2Install or DllMain. */
#include "hook2.c"
void configure_probe(const Hook2Env* fixture,Hook2OrigFn target){
    g_env=*fixture;
    g_env.tls_get=real_tls_get;
    g_env.tls_set=real_tls_set;
    g_env.call_orig=real_call_orig;
    g_orig=target;
}
uint64_t __declspec(noinline) probe_detour(void *actor,void *record){
    return Hook2Detour(actor,record);
}
