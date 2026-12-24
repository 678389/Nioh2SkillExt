/* 检查相对跳转距离，规划近距中继。所有长度和落点均在提交站点前验证。 */
#include <windows.h>
#include <stdint.h>
#include <string.h>

#include "k23_relay.h"

static void relay_why(char* why, unsigned cap, const char* a, const char* b)
{
    char*    p = why;
    unsigned n = 0;

    if (why == NULL || cap == 0) return;
    while (a != NULL && *a != 0 && (n + 1u) < cap) { *p++ = *a++; ++n; }
    while (b != NULL && *b != 0 && (n + 1u) < cap) { *p++ = *b++; ++n; }
    *p = 0;
}

int64_t k23_rel32_dist(uint64_t site_va, uint64_t target_va)
{
    /* E9 rel32 的位移基准 = 下一条指令 = site + 5 */
    return (int64_t)(target_va - (site_va + 5ull));
}

int k23_rel32_fits(uint64_t site_va, uint64_t target_va)
{
    int64_t d = k23_rel32_dist(site_va, target_va);
    return (d >= -K23_RELAY_LIMIT_LL && d <= K23_RELAY_LIMIT_LL) ? 1 : 0;
}

int k23_rel32_encode(uint8_t dst[5], uint64_t site_va, uint64_t target_va)
{
    int64_t d;
    int32_t rel;

    if (dst == NULL) return 0;
    d = k23_rel32_dist(site_va, target_va);

    if (d < INT64_C(-2147483648) || d > INT64_C(2147483647)) return 0;

    rel = (int32_t)d;
    dst[0] = K23_RELAY_E9;
    memcpy(dst + 1, &rel, 4);
    return 1;
}

uint64_t k23_rel32_decode(const uint8_t patch[5], uint64_t site_va)
{
    int32_t rel;

    if (patch == NULL || patch[0] != K23_RELAY_E9) return 0;
    memcpy(&rel, patch + 1, 4);
    return (uint64_t)((int64_t)site_va + 5 + (int64_t)rel);
}

int k23_relay_plan(uint64_t site_va, uint64_t detour_va, unsigned cover_len,
                   const K23RelayAllocator* alloc,
                   K23RelayPlan* out, char* why, unsigned whyCap)
{
    K23RelayPlan tmp;
    char         local[192];
    unsigned     i;

    if (why == NULL) { why = local; whyCap = (unsigned)sizeof(local); }
    if (whyCap != 0) why[0] = 0;
    if (out == NULL) return 0;

    if (site_va == 0 || detour_va == 0) {
        relay_why(why, whyCap, "bad-va (site/detour is NULL)", NULL);
        return 0;
    }
    if (cover_len != 5u && cover_len != 7u) {
        relay_why(why, whyCap, "bad-cover-len (only 5 or 7 allowed)", NULL);
        return 0;
    }

    memset(&tmp, 0, sizeof(tmp));
    tmp.site_va     = site_va;
    tmp.detour_va   = detour_va;
    tmp.cover_len   = cover_len;
    tmp.direct_dist = k23_rel32_dist(site_va, detour_va);

    /* ---- 快路径：直跳够得着 ⇒ 不分配任何东西（C 段：快路径不退化） ---- */
    if (k23_rel32_fits(site_va, detour_va)) {
        tmp.mode      = K23_RELAY_MODE_DIRECT;
        tmp.target_va = detour_va;
        tmp.site_dist = tmp.direct_dist;
        if (!k23_rel32_encode(tmp.site_patch, site_va, detour_va)) {
            relay_why(why, whyCap, "direct E9 encode failed", NULL);
            return 0;
        }
        for (i = 5u; i < cover_len; ++i) tmp.site_patch[i] = K23_RELAY_NOP;
        memcpy(out, &tmp, sizeof(tmp));
        return 1;
    }

    /* ---- 慢路径：直跳够不着 ⇒ 近距 cave + FF 25 中继 ---- */
    if (alloc == NULL || alloc->alloc == NULL) {
        relay_why(why, whyCap, K23_RELAY_WHY_UNAVAILABLE, ": no allocator wired");
        return 0;
    }

    {
        uint8_t* cave = (uint8_t*)alloc->alloc(alloc->ctx, K23_RELAY_PAGE);

        if (cave == NULL) {
            /* B 段：分配失败必须"拒绝装钩"，而且 out 一个字都没动 */
            relay_why(why, whyCap, K23_RELAY_WHY_UNAVAILABLE,
                      ": cave alloc returned NULL (near range exhausted)");
            return 0;
        }

        /* cave 自己也得能被站点够到，否则等于没解决 */
        if (!k23_rel32_fits(site_va, (uint64_t)(uintptr_t)cave)) {
            if (alloc->free) alloc->free(alloc->ctx, cave);
            relay_why(why, whyCap, K23_RELAY_WHY_UNAVAILABLE, ": cave out of rel32 range");
            return 0;
        }

        /* cave 形态：FF 25 00 00 00 00 + imm64(detour) */
        cave[0] = K23_RELAY_OP_FF25;
        cave[1] = 0x25;
        cave[2] = 0x00;
        cave[3] = 0x00;
        cave[4] = 0x00;
        cave[5] = 0x00;
        memcpy(cave + 6, &detour_va, sizeof(detour_va));
        FlushInstructionCache(GetCurrentProcess(), cave, K23_RELAY_LEN);

        tmp.mode      = K23_RELAY_MODE_RELAY;
        tmp.relay_va  = (uint64_t)(uintptr_t)cave;
        tmp.target_va = tmp.relay_va;
        tmp.site_dist = k23_rel32_dist(site_va, tmp.relay_va);
        if (!k23_rel32_encode(tmp.site_patch, site_va, tmp.relay_va)) {
            if (alloc->free) alloc->free(alloc->ctx, cave);
            relay_why(why, whyCap, K23_RELAY_WHY_UNAVAILABLE, ": relay E9 encode failed");
            return 0;
        }
        for (i = 5u; i < cover_len; ++i) tmp.site_patch[i] = K23_RELAY_NOP;

        memcpy(out, &tmp, sizeof(tmp));
        return 1;
    }
}

int k23_relay_commit(uint8_t site16[16], unsigned cover_len, const K23RelayPlan* plan)
{
    if (site16 == NULL || plan == NULL) return 0;          /* 拒绝 ⇒ 一个字节不写 */
    if (plan->mode != K23_RELAY_MODE_DIRECT &&
        plan->mode != K23_RELAY_MODE_RELAY)        return 0;
    if (cover_len != plan->cover_len)              return 0;
    if (cover_len != 5u && cover_len != 7u)        return 0;

    memcpy(site16, plan->site_patch, cover_len);
    return 1;
}

void* k23_relay_alloc_near(void* ctx, unsigned len)
{
    uintptr_t host = (uintptr_t)ctx;
    uintptr_t d;
    const uintptr_t GRAN  = 0x10000u;        /* 分配粒度 */
    const uintptr_t LIMIT = 0x70000000u;     /* < 2 GB，留余量 */

    if (host == 0) return NULL;
    if (len == 0) len = K23_RELAY_PAGE;

    for (d = GRAN; d < LIMIT; d += GRAN) {
        void* p;
        if (host <= d) break;
        p = VirtualAlloc((void*)(host - d), (size_t)len,
                         MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p != NULL) return p;
    }

    /* ② 向下找不到，再向上扫 */
    for (d = GRAN; d < LIMIT; d += GRAN) {
        void* p = VirtualAlloc((void*)(host + d), (size_t)len,
                               MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p != NULL) return p;
    }

    return NULL;
}

void k23_relay_free_near(void* ctx, void* p)
{
    (void)ctx;
    if (p != NULL) VirtualFree(p, 0, MEM_RELEASE);
}

const K23RelayAllocator k23_relay_sys_allocator = {
    k23_relay_alloc_near,
    k23_relay_free_near,
    NULL            /* ctx 由调用方填 host_mod（见 hook2.c / hook3.c 的用法） */
};
