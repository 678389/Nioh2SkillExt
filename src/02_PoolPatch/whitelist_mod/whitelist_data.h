/* 宽表、参考表和生成记录的声明。 */
#ifndef WHITELIST_DATA_H
#define WHITELIST_DATA_H

#include "wl.h"

/* 计数（编译期常量，定义在 whitelist_data.c） */
extern const unsigned WL_INIT_COUNT;    /* 与构建参数 WL_INIT_LEN 一致。 */
extern const unsigned WL_REF105_COUNT;  /* 早期声明，当前没有定义或使用。 */

extern const WlEntry  WL_INIT[];
extern const WlEntry  WL_REF105[];
extern const char     WL_GEN_INFO[];

#endif /* WHITELIST_DATA_H */
