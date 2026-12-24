/* K2 和 K3 共用线程局部存储。D008 保存临时指针，其他状态在首次使用时分配并清零。 */
#include "tls.h"

#include <windows.h>
#include <string.h>

uint32_t g_dsh_tls_d008 = TLS_OUT_OF_INDEXES;
uint32_t g_dsh_tls_agg  = TLS_OUT_OF_INDEXES;

uint32_t g_dsh_put_oob_count = 0;

static void* dsh_default_alloc(size_t bytes_zeroed)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes_zeroed);
}

DshAllocFn g_dsh_alloc = dsh_default_alloc;

bool dsh_tls_init(void)
{
    if (g_dsh_tls_d008 != TLS_OUT_OF_INDEXES && g_dsh_tls_agg != TLS_OUT_OF_INDEXES)
        return true;

    uint32_t a = TlsAlloc();
    if (a == TLS_OUT_OF_INDEXES)
        return false;

    uint32_t b = TlsAlloc();
    if (b == TLS_OUT_OF_INDEXES) {
        TlsFree(a);
        return false;
    }

    g_dsh_tls_d008 = a;
    g_dsh_tls_agg  = b;
    return true;
}

void dsh_tls_exit(void)
{

    if (g_dsh_tls_d008 != TLS_OUT_OF_INDEXES) { TlsFree(g_dsh_tls_d008); g_dsh_tls_d008 = TLS_OUT_OF_INDEXES; }
    if (g_dsh_tls_agg  != TLS_OUT_OF_INDEXES) { TlsFree(g_dsh_tls_agg);  g_dsh_tls_agg  = TLS_OUT_OF_INDEXES; }
}

DshTlsPair* dsh_tls_get_pair(void)
{
    if (g_dsh_tls_d008 == TLS_OUT_OF_INDEXES)
        return NULL;
    return (DshTlsPair*)TlsGetValue(g_dsh_tls_d008);
}

void dsh_tls_set_pair(DshTlsPair* p)
{
    if (g_dsh_tls_d008 == TLS_OUT_OF_INDEXES)
        return;

    TlsSetValue(g_dsh_tls_d008, (LPVOID)p);
}

DshTlsAgg* dsh_tls_get_agg(void)
{
    if (g_dsh_tls_agg == TLS_OUT_OF_INDEXES)
        return NULL;

    DshTlsAgg* p = (DshTlsAgg*)TlsGetValue(g_dsh_tls_agg);
    if (p != NULL)
        return p;

    p = (DshTlsAgg*)g_dsh_alloc(sizeof(DshTlsAgg));
    if (p == NULL)
        return NULL;

    TlsSetValue(g_dsh_tls_agg, (LPVOID)p);
    return p;
}

DshPutResult dsh_put_u32(void* blk, size_t cap, size_t off, uint32_t value)
{
    if (blk == NULL || off > cap || cap - off < sizeof(uint32_t)) {
        ++g_dsh_put_oob_count;
        return DSH_PUT_OOB;
    }
    memcpy((uint8_t*)blk + off, &value, sizeof value);
    return DSH_PUT_OK;
}

DshPutResult dsh_put_ptr(void* blk, size_t cap, size_t off, void* value)
{
    if (blk == NULL || off > cap || cap - off < sizeof(void*)) {
        ++g_dsh_put_oob_count;
        return DSH_PUT_OOB;
    }
    memcpy((uint8_t*)blk + off, &value, sizeof value);
    return DSH_PUT_OK;
}

DshPutResult dsh_put_f32(void* blk, size_t cap, size_t off, float value)
{
    if (blk == NULL || off > cap || cap - off < sizeof(float)) {
        ++g_dsh_put_oob_count;
        return DSH_PUT_OOB;
    }
    memcpy((uint8_t*)blk + off, &value, sizeof value);
    return DSH_PUT_OK;
}

DshPutResult dsh_follow_set_skill(DshTlsFollow* f, uint32_t skill)
{
    /* 偏移只来自 offsetof ⇒ 不可能是 +0x18 */
    return dsh_put_u32(f, sizeof *f, offsetof(DshTlsFollow, skill), skill);
}

DshPutResult dsh_follow_set_armed(DshTlsFollow* f, uint32_t armed)
{
    return dsh_put_u32(f, sizeof *f, offsetof(DshTlsFollow, armed), armed);
}
