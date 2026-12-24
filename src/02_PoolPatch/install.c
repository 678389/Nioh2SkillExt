/* NI29 is optional. If any dependency differs leave NI28 fully active. */
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "MinHook.h"
#include "focus.h"

extern void HintGate(void);
void *HintResume;
static void *active;
static const struct Span { unsigned rva,len; uint64_t hash; } spans[]={
    {0xF296AD,43,0x0B06DF300ED1BE11ULL},
    {0xF28DE0,67,0xF4B4E77390EDCD67ULL},
    {0xF2973D,20,0xE3A948D1257B80BAULL},
    {0xEB4740,131,0x089CD22B562C02AEULL},
    {0xF18C95,54,0xA3BF78FEDFA06269ULL},
    {0xF420E4,22,0x96BBFBF6F5904540ULL},
    {0xF421CE,55,0x53AB9E7B3FFF25A1ULL},
    {0xF42CC9,104,0x41A42037E4F97776ULL},
    {0x212C10,4,0x1D1D9EF6FF49DC10ULL}
};
static int match(const unsigned char *base) {
    __try {
        for (unsigned n=0;n<sizeof spans/sizeof *spans;++n) {
            const struct Span *s=&spans[n];
            uint64_t h=0xCBF29CE484222325ULL;
            for (unsigned i=0;i<s->len;i++) h=(h^base[s->rva+i])*1099511628211ULL;
            if (h!=s->hash) return 0;
        }
        return !memcmp(base+0x16B88F0,"DOWN_TRIANGLE",14) &&
               *(const unsigned char * const *)(base+0x1CE8730+11*8)==base+0x16B88F0 &&
               *(const unsigned *)(base+0x16B72E0+11*4)==10;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
int HintStart(unsigned char *base) {
    if (!base || active || !match(base)) return 0;
    void *site=base+0xF296BC;
    if (MH_CreateHook(site, (void*)HintGate, &HintResume)!=MH_OK) return -1;
    HintBase=base;
    if (MH_EnableHook(site)!=MH_OK) {
        MH_RemoveHook(site);
        HintBase=NULL;
        return -2;
    }
    active=site;
    return 1;
}
void HintStop(void) {
    if (active) {
        MH_DisableHook(active);
        MH_RemoveHook(active);
        active=NULL;
        HintBase=NULL;
    }
}
