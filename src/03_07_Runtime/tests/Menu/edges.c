/* Non-game counterexamples shared by original and MenuLog1. The test uses
   only owned buffers. Never dereference the intentionally wrapped address. */
#include <windows.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "Nioh2Menu.c"
#define REQUIRE(cond) do {if(!(cond)){fprintf(stderr,"unexpected result, line %d\n",__LINE__);return 1;}}while(0)
typedef struct {const char *name; void *rows; unsigned count,pad;} Group;
typedef struct {unsigned reserved,n,rows,pad[3];Group g[3];} RC;
typedef struct {unsigned char header[MENU_RC_OFF]; RC *rc;} Menu;
typedef struct {const char *name,*key;} Row;
int main(void) {
    Row rows[3]={{"UPPER","LAST_TRIANGLE"},{"MIDDLE","LAST_TRIANGLE"},{"LOWER","LAST_TRIANGLE"}};
    RC rc={0,3,3,{0},{{"UPPER",&rows[0],1,0},{"MIDDLE",&rows[1],1,0},{"LOWER",&rows[2],1,0}}};
    Menu menu={{0},&rc};
    REQUIRE(sizeof(Menu)==MENU_SIZE && offsetof(RC,g)==RC_GROUPS_OFF && sizeof(Group)==GRP_SIZE);
    ConfigDefaults();BuildLabel();g_keyPtr[0]=g_keyName[0];
    REQUIRE(CheckRCShape((unsigned char*)&rc,NULL));
    Menu *first=(Menu*)ExtendMenu(&menu,0);
    REQUIRE(first!=&menu && first->rc->rows==6 && rc.rows==3);
    rows[0].key="GUARD_SQUARE";
    Menu *second=(Menu*)ExtendMenu(&menu,0);
    REQUIRE(first==second && ((Row*)second->rc->g[0].rows)[0].key!=rows[0].key);
    puts("reproduced: same menu + container addresses return cached pre-edit key");
    rc.g[1].name="UPPER";
    REQUIRE(CheckRCShape((unsigned char*)&rc,NULL));
    REQUIRE(ExtendMenu(&menu,1)!=&menu);
    puts("reproduced: UPPER/UPPER/LOWER passes both stance checks");
    REQUIRE(IsReadable((void*)(~(UINT_PTR)0 - 3),8));
    puts("reproduced: address+8 wrap accepted by range test alone, not dereferenced");
    g_nOurRow=0;
    REQUIRE(!IsOurRowPtr((unsigned long long)first->rc->g[0].rows));
    REQUIRE(IsOurRowPtr((unsigned long long)first->rc->g[0].rows+ROW_SIZE));
    puts("control: fallback identifies appended row, not native row, for three groups");
    REQUIRE(!IsKnownLabelId(0x27fc9b) && IsKnownLabelId(0x32e139));
    puts("PASS 3 counterexamples, 2 controls. Expected findings, not fixes.");
    return 0;
}
