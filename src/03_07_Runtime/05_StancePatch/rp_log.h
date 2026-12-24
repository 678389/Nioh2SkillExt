/* ============================================================================
 *  rp_log.h  —  日志 + 手写拼串（不拉 CRT 格式化引擎，沿用本仓库纪律）
 * ========================================================================== */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 字符串拼装器：所有日志行都由它拼，杜绝 sprintf ---- */
typedef struct RpSb { char* p; char* end; int ovf; } RpSb;
void RpSbInit(RpSb* b, char* buf, unsigned cap);
void RpTxt(RpSb* b, const char* s);
void RpHex(RpSb* b, uint64_t v, int nibbles);   /* 带 0x 前缀 */
void RpHexRaw(RpSb* b, uint64_t v, int nibbles);/* 不带前缀 */
void RpDec(RpSb* b, long long v);
void RpBytes(RpSb* b, const uint8_t* p, unsigned n); /* "AA BB CC " */

/* ---- 日志：打开 / 写一行（带时间戳，追加） ---- */
int  RpLogOpen(void* selfModule, const char* fileName);
void RpLogClose(void);
void RpLog(const char* msg);
int  RpLogIsOpen(void);

#ifdef __cplusplus
}
#endif
