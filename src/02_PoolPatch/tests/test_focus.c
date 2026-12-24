/* NI29 offline x64 test. No game code or files are loaded. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "focus.h"

typedef unsigned char Byte;

enum { EQUIP_A, EQUIP_B, EQUIP_C, CANDIDATE, CALLERS };
enum { SKILL_ID = 0x899A, WEAPON = 10, MAX_ROWS = 256, NORMAL = 12 };
static const unsigned callers[] = {0xF18CCB, 0xF420FA, 0xF42205, 0xF42D31};
/* Index by UPPER=1, MIDDLE=2, LOWER=4, excluding 000 and 111. */
static const unsigned hints[] = {0, 0x17875F0, 0x14938DF, 0x1544771,
                                 0x154D715, 0x15558EA, 0x15B155E};
static const char *const stances[] = {"UPPER", "MIDDLE", "LOWER"};
static __declspec(align(16)) Byte image[0x1E66500], player[0x1CB000];
static __declspec(align(16)) struct {
    Byte ui[0x300], panel[0x100], menu[0x4B00], list[0x100];
    Byte frame[0x2150], row[0xE0], selector[0x40];
    Byte entry[MAX_ROWS][0x40], native[0x10], extension[0x10];
} f;
static unsigned checks, failures;

#define PTR(p,o) (*(const void **)((p)+(o)))
#define U32(p,o) (*(uint32_t *)((p)+(o)))
#define U16(p,o) (*(uint16_t *)((p)+(o)))
#define SLOT(i) PTR(f.menu,0x4260+8*(i))
#define CELL(t,k) U16(player,0x1C9868+2*((3*WEAPON+(t))*31+(k)))

static void fixture(unsigned caller, unsigned stance, unsigned mask, unsigned pos)
{
    unsigned i, visible = pos;
    memset(&f, 0, sizeof f);
    PTR(image,0x1E66400) = f.ui;
    PTR(image,0x1E66418) = player;
    PTR(image,0x16FFFC0+0x50) = image+0x212C10;
    memcpy(image+0x16B88F0, "DOWN_TRIANGLE", sizeof "DOWN_TRIANGLE");
    memcpy(image+0x16B8900, "DOWN_SQUARE", sizeof "DOWN_SQUARE");
    memcpy(image+0x16B88A0, "LAST_TRIANGLE", sizeof "LAST_TRIANGLE");
    PTR(f.ui,0x268) = f.panel;
    PTR(f.ui,0x270) = f.menu;
    PTR(f.ui,0x280) = f.list;
    PTR(f.list,0xC8) = image+0xEFB4F0;
    PTR(f.menu,0x4AB8) = f.selector;
    U32(f.menu,0x4A60) = WEAPON;
    PTR(f.selector,0) = image+0x16FFFC0;
    PTR(f.native,0) = PTR(f.extension,0) = stances[stance];
    PTR(f.native,8) = image+0x16B88A0;
    PTR(f.extension,8) = image+0x16B88F0;
    for (i=0; i<=pos; ++i) {
        SLOT(i) = f.entry[i];
        PTR(f.entry[i],8) = i==pos ? f.extension : f.native;
    }
    if (pos==NORMAL) {
        /* The visible cursor skips both a missing row and a missing descriptor. */
        SLOT(1) = NULL;
        PTR(f.entry[4],8) = NULL;
        visible -= 2;
    }
    U32(f.selector,8) = visible+1;
    U32(f.selector,0x10) = visible;
    U16(f.row,0) = SKILL_ID;
    f.row[0x2F] = WEAPON;
    U32(f.row,0x64) = 5;
    for (i=0; i<3; ++i) {
        f.row[0x68+i] = (Byte)((mask>>i)&1u);
        CELL(i,10) = 0;
        CELL(i,5) = SKILL_ID; /* The same skill in a native slot is not sufficient. */
    }
    CELL(stance,10) = caller==CANDIDATE ? 0x522B : SKILL_ID;
    U32(f.frame,0x30) = hints[mask];
    PTR(f.frame,0x38) = f.row;
    PTR(f.frame,0x48) = f.panel;
    PTR(f.frame,0x2118) = image+callers[caller];
    if (caller==EQUIP_A) {
        PTR(f.frame,0x2108) = f.menu;
        U32(f.frame,0x2110) = 0xABCD0000u | SKILL_ID;
    } else if (caller==CANDIDATE) {
        PTR(f.frame,0x2110) = f.menu;
        PTR(f.frame,0x2108) = f.list;
        U32(f.frame,0x2100) = 0xABCD0000u | SKILL_ID;
        PTR(f.frame,0x20F0) = f.row;
    } else {
        PTR(f.frame,0x2138) = f.menu;
        if (caller==EQUIP_B) {
            U32(f.frame,0x2100) = pos;
            U32(f.frame,0x2108) = visible;
            PTR(f.frame,0x20E8) = &SLOT(pos);
        }
    }
}

static void check(int expected, const char *name, unsigned line)
{
    int got = -1;
    ++checks;
    __try {
        got = ShouldHide(f.frame, U32(f.frame,0x30), SKILL_ID, f.row, f.panel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fprintf(stderr,"focus exception %08lX at line %u\n",GetExceptionCode(),line);
    }
    if (got!=expected) {
        fprintf(stderr,"focus line %u %s expected %d got %d\n",line,name,expected,got);
        ++failures;
    }
}

#define EXPECT(v) check((v),#v,__LINE__)
#define REJECT(field,value) do { \
    Byte save[sizeof(field)]; memcpy(save,&(field),sizeof save); \
    (field)=(value); check(0,#field " = " #value,__LINE__); \
    memcpy(&(field),save,sizeof save); \
} while(0)

static void cases(const Byte *bad)
{
    unsigned c,t,m;
    for (c=0;c<CALLERS;++c) {
        for (t=0;t<3;++t) for (m=1;m<=6;++m) {
            fixture(c,t,m,NORMAL);
            EXPECT(1);
            REJECT(PTR(f.entry[NORMAL],8),f.native);
            REJECT(PTR(f.extension,8),image+0x16B8900);
            REJECT(f.row[0x68],(Byte)(f.row[0x68]^1));
            if (c!=CANDIDATE) REJECT(CELL(t,10),0);
        }
        fixture(c,0,1,0);
        SLOT(1) = bad; /* A successful search should stop before this row. */
        EXPECT(1);
        fixture(c,2,1,MAX_ROWS-1);
        EXPECT(1);
        REJECT(U32(f.selector,0x10),MAX_ROWS);
        fixture(c,1,1,NORMAL);
        REJECT(PTR(f.frame,0x2118),image+0xF45ABC);
        REJECT(PTR(f.frame,0x2118),image+callers[c]+1);
        REJECT(U32(f.frame,0x34),1);
        REJECT(U32(f.frame,0x30),0xFFFFFFFFu);
        REJECT(f.row[0x68],2);
        REJECT(PTR(f.frame,0x38),f.row+8);
        REJECT(PTR(f.frame,0x48),f.menu);
        REJECT(PTR(f.ui,0x268),f.list);
        REJECT(PTR(f.ui,0x270),NULL);
        REJECT(U16(f.row,0),SKILL_ID+1);
        REJECT(f.row[0x2D],3);
        REJECT(f.row[0x90],1);
        REJECT(f.row[0x2F],WEAPON-1);
        REJECT(U32(f.menu,0x4A60),WEAPON+1);
        REJECT(PTR(f.selector,0),bad);
        REJECT(PTR(image,0x16FFFC0+0x50),image+0x212C11);
        REJECT(U32(f.selector,0x10),NORMAL);
        REJECT(U32(f.selector,0x10),NORMAL-3);
        REJECT(U32(f.selector,0x10),0xFFFFFFFFu);
        REJECT(SLOT(NORMAL),NULL);
        REJECT(PTR(f.entry[NORMAL],8),NULL);
        REJECT(f.entry[NORMAL][0x30],1);
        REJECT(PTR(f.extension,0),"COMMON");
        REJECT(PTR(f.extension,0),"UPPER_X");
        REJECT(PTR(f.extension,0),"SECRET");
        REJECT(PTR(f.extension,8),"DOWN_TRIANGLE");
        REJECT(PTR(f.extension,8),"SELFDOWN_TRIANGLE");
        REJECT(PTR(image,0x1E66400),bad);
        REJECT(PTR(f.menu,0x4AB8),bad);
        REJECT(SLOT(0),bad);
        REJECT(PTR(f.entry[NORMAL],8),bad);
        REJECT(PTR(f.extension,0),bad);
        if (c==EQUIP_A) {
            REJECT(PTR(f.frame,0x2108),f.panel);
            REJECT(U16(f.frame,0x2110),SKILL_ID-1);
        } else if (c==CANDIDATE) {
            REJECT(PTR(f.frame,0x2110),f.panel);
            REJECT(PTR(f.frame,0x2108),f.menu);
            REJECT(PTR(f.ui,0x280),NULL);
            REJECT(U16(f.frame,0x2100),SKILL_ID-1);
            REJECT(PTR(f.frame,0x20F0),f.row+8);
            REJECT(PTR(f.list,0xC8),image+0xEFB4F1);
            CELL(1,10) = 0;
            EXPECT(1);
        } else {
            REJECT(PTR(f.frame,0x2138),f.panel);
            if (c==EQUIP_B) {
                REJECT(U32(f.frame,0x2100),NORMAL-2);
                REJECT(U32(f.frame,0x2108),NORMAL);
                REJECT(PTR(f.frame,0x20E8),&SLOT(NORMAL-1));
            }
        }
        if (c!=CANDIDATE) REJECT(PTR(image,0x1E66418),bad);
        EXPECT(1);
    }
    /* Vary actual call arguments independently of the frame snapshots. */
    fixture(EQUIP_C,1,1,NORMAL);
#define DENY(...) do { \
    ++checks; if (ShouldHide(__VA_ARGS__)) { \
        fprintf(stderr,"unexpected hide at line %u\n",__LINE__); ++failures; \
    } \
} while(0)
    DENY(f.frame,hints[2],SKILL_ID,f.row,f.panel);
    DENY(f.frame,0,SKILL_ID,f.row,f.panel);
    DENY(f.frame,hints[1],0,f.row,f.panel);
    DENY(f.frame,hints[1],0x10000+SKILL_ID,f.row,f.panel);
    DENY(f.frame,hints[1],SKILL_ID,NULL,f.panel);
    DENY(f.frame,hints[1],SKILL_ID,f.row,NULL);
    DENY(NULL,hints[1],SKILL_ID,f.row,f.panel);
    DENY(bad,hints[1],SKILL_ID,f.row,f.panel);
    HintBase = NULL;
    DENY(f.frame,hints[1],SKILL_ID,f.row,f.panel);
    HintBase = image;
#undef DENY
}

int TestFocus(void)
{
    const Byte *prior = HintBase;
    Byte *bad = VirtualAlloc(NULL,sizeof player,MEM_RESERVE,PAGE_NOACCESS);
    if (!bad) return 1;
    checks = failures = 0;
    HintBase = image;
    cases(bad);
    HintBase = prior;
    if (!VirtualFree(bad,0,MEM_RELEASE)) ++failures;
    if (failures || checks!=512) return 1;
    printf("PASS focus: 4 callers, 3 stances, 6 labels, %u checks\n",checks);
    return 0;
}
