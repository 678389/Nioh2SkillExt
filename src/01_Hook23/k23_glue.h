/* 连接 K2 和 K3 的线程槽，提供安装检查、构建标识与日志接口。 */
#ifndef K23_GLUE_H
#define K23_GLUE_H

#include <stdint.h>
#include <stddef.h>
#include <windows.h>    /* HMODULE / InterlockedIncrement（本工程只在 Windows 上构建） */

#include "hook2.h"      /* Hook2TlsD008 / HOOK2_TLS_* / Hook2Env */
#include "tls.h"        /* DshTlsPair / DshTlsAgg / dsh_tls_* / 静态断言 */

DSH_STATIC_ASSERT(sizeof(Hook2TlsD008) == 8, "d008 = 8 B（第二钩视角）");
DSH_STATIC_ASSERT(sizeof(DshTlsPair) == 8,   "d008 = 8 B（第三钩视角）");
DSH_STATIC_ASSERT(offsetof(Hook2TlsD008, col) == 0 && offsetof(Hook2TlsD008, sid) == 4,
                  "第二钩: col@+0, sid@+4");
DSH_STATIC_ASSERT(offsetof(Hook2TlsD008, col) == offsetof(DshTlsPair, col) &&
                  offsetof(Hook2TlsD008, sid) == offsetof(DshTlsPair, id),
                  "两钩的 d008 字段偏移必须逐字节重合（col@+0 / sid|id@+4）");

void* k23_tls_get(uint32_t block);
void  k23_tls_set(uint32_t block, void* value);

int k23_readable(const void* p, size_t n);

int k23_hex_str(char* out, size_t cap, uint64_t v, int digits);

/* 被拒的"重定向聚合子块"次数（D010/D018 是常数地址，不该被 set；真发生就是调用方写错） */
extern volatile long g_k23_tls_bad_block;

extern HMODULE g_k23_self_module;

void k23_log(const char* msg);              /* 追加一行（自动补 \r\n） */
void k23_log_hex(const char* prefix, uint64_t value, int digits);
void k23_log_dec(const char* prefix, int32_t value);
void k23_banner(HMODULE self_mod, HMODULE host_mod);
const char* k23_log_path(void);

#endif /* K23_GLUE_H */
