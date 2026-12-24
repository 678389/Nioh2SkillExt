/* Default pack identifier for paths, configuration, logs and fixtures. */
#ifndef RD_PACK_H
#define RD_PACK_H

#ifndef RD_PACK_NAME
#define RD_PACK_NAME "Nioh2SkillExt"     /* ★ 包名：只改这一行 */
#endif

#define RD_WIDEN2_(x) L##x
#define RD_WIDEN_(x)  RD_WIDEN2_(x)
/* 宽字符版，可直接与 L"Redirect.log" 这类字面量相邻拼接 */
#define RD_PACK_NAME_W RD_WIDEN_(RD_PACK_NAME)

#endif /* RD_PACK_H */
