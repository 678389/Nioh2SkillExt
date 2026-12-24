/* 作用域掩码按武器号 × 3 + 段位值 − 2 编号。武器为 0–10，段位值为 2–4。 */
#ifndef WL_SCOPE_H
#define WL_SCOPE_H
#include "wl.h"
#ifdef __cplusplus
extern "C" {
#endif

#define WL_SCOPE_WEAPONS   11
#define WL_SCOPE_STANCES   3
#define WL_SCOPE_BITS      (WL_SCOPE_WEAPONS * WL_SCOPE_STANCES)   /* 33 */

#define WL_SCOPE_STANCE_COMMON 0u
#define WL_SCOPE_STANCE_SECRET 1u
#define WL_SCOPE_STANCE_UPPER  2u
#define WL_SCOPE_STANCE_MIDDLE 3u
#define WL_SCOPE_STANCE_LOWER  4u

extern const unsigned long long WL_SCOPE[];     /* 与 WL_INIT 同序 */
extern const unsigned WL_SCOPE_COUNT;

/* 上下文 → 位；非法上下文（weapon>10 / stance∉{2,3,4}）返回 0 ⇒ 调用方必须 fail-open */
unsigned long long Wl_ScopeBit(unsigned weapon, unsigned stance);

/* 作用域记录存在时允许掩码为零。没有记录时保留全局判定。 */
int  Wl_ScopeOfSid(uint32_t skillId, unsigned long long* out);

/* 原判据 ∧ 作用域位；上下文非法 / 表未同步 ⇒ 退回原判据（fail-open） */
bool Wl_CanOccupyScoped(uint32_t skillId, unsigned slot, unsigned weapon, unsigned stance);

/* 诊断：作用域表统计（自检/日志用） */
int  Wl_ScopeNonZeroCount(void);
int  Wl_ScopeCountPerStance(unsigned weapon, unsigned stance);   /* 该 (武器,段) 的候选数 */

#ifdef __cplusplus
}
#endif
#endif /* WL_SCOPE_H */
