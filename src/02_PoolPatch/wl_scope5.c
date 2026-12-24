/* 按技能号映射到 WL_INIT 对应的作用域。先通过全局表，键 10 再合并额外段位。 */
#include "wl_scope.h"
#include "ni5_patch.h"

#include "whitelist_data.h"      /* WL_INIT / WL_INIT_COUNT */

unsigned long long Wl_ScopeBit(unsigned weapon, unsigned stance)
{
    unsigned si;

    if (weapon >= (unsigned)WL_SCOPE_WEAPONS) return 0ULL;   /* ① 未解武器号 */
    switch (stance) {
    case WL_SCOPE_STANCE_UPPER:  si = 0u; break;
    case WL_SCOPE_STANCE_MIDDLE: si = 1u; break;
    case WL_SCOPE_STANCE_LOWER:  si = 2u; break;
    default:                     return 0ULL;               /* ② COMMON/SECRET/越界 */
    }
    return 1ULL << (weapon * WL_SCOPE_STANCES + si);
}

int Wl_ScopeOfSid(uint32_t skillId, unsigned long long* out)
{
    unsigned n, lo, hi;

    if (!out) return 0;
    *out = 0ULL;
    if (skillId > WL_ID_MAX) return 0;
    if (WL_SCOPE_COUNT == 0) return 0;                      /* ③ 表未生成 */
    n = WL_INIT_COUNT;
    if (n > WL_SCOPE_COUNT) n = WL_SCOPE_COUNT;

    lo = 0; hi = n;
    while (lo < hi) {                                        /* lower_bound on WL_INIT */
        unsigned mid = lo + ((hi - lo) >> 1);
        if ((uint32_t)WL_INIT[mid].id < skillId) lo = mid + 1;
        else                                     hi = mid;
    }
    if (lo >= n || (uint32_t)WL_INIT[lo].id != skillId) return 0;
    *out = WL_SCOPE[lo];
    return 1;                                                /* 命中：掩码可能是 0 */
}

bool Wl_CanOccupyScoped(uint32_t skillId, unsigned slot, unsigned weapon, unsigned stance)
{
    unsigned long long bit, m;

    if (!Wl_CanOccupy(skillId, slot)) return false;          /* 原判据先过（与现役逐值兼容） */
    bit = Wl_ScopeBit(weapon, stance);
    if (bit == 0ULL) return true;                           /* ① ② fail-open */
    if (!Wl_ScopeOfSid(skillId, &m)) return true;           /* ③ 无作用域信息 ⇒ fail-open */
    return (m & bit) != 0ULL || (slot == WL_SLOT10 && Ni5Match(skillId, weapon, stance)); /* 仅键 10 有独立补充表。 */
}

int Wl_ScopeNonZeroCount(void)
{
    unsigned i, n, c = 0;
    n = WL_SCOPE_COUNT;
    for (i = 0; i < n; ++i) if (WL_SCOPE[i] != 0ULL) ++c;
    return (int)c;
}

int Wl_ScopeCountPerStance(unsigned weapon, unsigned stance)
{
    unsigned long long bit = Wl_ScopeBit(weapon, stance);
    unsigned i, n, c = 0;
    if (bit == 0ULL) return -1;
    n = WL_SCOPE_COUNT;
    for (i = 0; i < n; ++i) if (WL_SCOPE[i] & bit) ++c;
    return (int)c;
}
