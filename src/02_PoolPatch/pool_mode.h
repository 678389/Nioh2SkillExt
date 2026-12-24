/* off 与 list 使用全局表，scope12 只限制列表和计数，scope 还限制存在性。禁用插件使用 enabled=0。 */
#ifndef POOL_MODE_H
#define POOL_MODE_H

#define POOL_MODE_OFF      0
#define POOL_MODE_LIST     1
#define POOL_MODE_SCOPE    2
#define POOL_MODE_SCOPE12  3

/* 三站点内核选择：out[i] = 1 ⇒ 该站点用 scoped 内核（4 参），0 ⇒ plain 内核（2 参）
 * 站点序号与 inpatch 的 g_InpSites 一致：0 = 0xEA8DC6 / 1 = 0x10203DE / 2 = 0x1030B95 */
static __inline void PoolModeKernelMap(int mode, int out[3])
{
    switch (mode) {
    case POOL_MODE_SCOPE:                 /* v3 主体：三站点全收 */
        out[0] = 1; out[1] = 1; out[2] = 1;
        break;
    case POOL_MODE_SCOPE12:               /* = v2 的 scope：只收枚举面 */
        out[0] = 1; out[1] = 1; out[2] = 0;
        break;
    default:                              /* off / list：全 plain */
        out[0] = 0; out[1] = 0; out[2] = 0;
        break;
    }
}

/* 该档是否启用作用域判据（scoped 内核内部的 g_scopeMode 开关） */
static __inline int PoolModeUsesScope(int mode)
{
    return (mode == POOL_MODE_SCOPE || mode == POOL_MODE_SCOPE12) ? 1 : 0;
}

/* 该档是否装严格档表（WL_ALL）；off 装 WL_INIT 270 */
static __inline int PoolModeUsesStrictTable(int mode)
{
    return (mode == POOL_MODE_OFF) ? 0 : 1;
}

static __inline const char* PoolModeName(int m)
{
    switch (m) {
    case POOL_MODE_OFF:     return "off";
    case POOL_MODE_LIST:    return "list";
    case POOL_MODE_SCOPE:   return "scope";
    case POOL_MODE_SCOPE12: return "scope12";
    default:                return "?";
    }
}

/* 大小写无关的整串比较（不引 <string.h>，保持 header 无依赖） */
static __inline int PoolModeStrEqNoCase(const char* a, const char* b)
{
    int i;
    for (i = 0; ; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
        if (!x) return 1;
    }
}

/* ini 里的 mode 字符串 → 档位。**必须先比 "scope12" 再比 "scope"**：
 * 用前缀比的话 scope12 会被判成 scope，整档静默退化 —— 这是本函数存在的唯一理由。
 * 认不出来的值 ⇒ off（仍会安装）。 */
static __inline int PoolModeParse(const char* s)
{
    if (!s) return POOL_MODE_OFF;
    if (PoolModeStrEqNoCase(s, "scope12")) return POOL_MODE_SCOPE12;
    if (PoolModeStrEqNoCase(s, "scope"))   return POOL_MODE_SCOPE;
    if (PoolModeStrEqNoCase(s, "list"))    return POOL_MODE_LIST;
    if (PoolModeStrEqNoCase(s, "off"))     return POOL_MODE_OFF;
    return POOL_MODE_OFF;
}

#endif /* POOL_MODE_H */
