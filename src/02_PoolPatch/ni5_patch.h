/* Sorted immutable rows. This layout is verified in the linked ASI. */
#ifndef NI5_PATCH_H
#define NI5_PATCH_H
#include <stdint.h>
#include <stddef.h>
#include "ni5_count.h"
typedef struct {
    uint16_t sid;
    uint8_t weapon;
    uint8_t stance;
} Ni5Row;
typedef struct {
    char magic[8];
    uint32_t count;
    uint32_t reserved;
    Ni5Row rows[NI5_COUNT];
} Ni5Table;
typedef char Ni5RowSize[(sizeof(Ni5Row) == 4) ? 1 : -1];
typedef char Ni5Offset[(offsetof(Ni5Table, rows) == 16) ? 1 : -1];
extern const Ni5Table NI5_TABLE;

/* Called only for slot 10 after WL_ALL, valid stance and valid weapon checks. */
static __inline int Ni5Match(uint32_t sid, unsigned weapon, unsigned stance)
{
    unsigned lo = 0, hi = NI5_COUNT;
    while (lo < hi) {
        unsigned mid = lo + ((hi - lo) >> 1);
        const Ni5Row *r = &NI5_TABLE.rows[mid];
        if (r->sid < sid || (r->sid == sid && (r->weapon < weapon ||
            (r->weapon == weapon && r->stance < stance)))) lo = mid + 1;
        else hi = mid;
    }
    if (lo == NI5_COUNT) return 0;
    const Ni5Row *r = &NI5_TABLE.rows[lo];
    return r->sid == sid && r->weapon == weapon && r->stance == stance;
}
#endif
