/* Synthetic rows, known padding and a local configuration, no game image. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "rp_core.h"
#include "rp_cfg.h"

#define CHECK(expr) do { if (!(expr)) {fprintf(stderr,"stance check failed: %s (line %d)\n",#expr,__LINE__);return 1;} } while (0)
static unsigned char rows[RP_ROWS_EXPECT][RP_STRIDE+7];
static unsigned char expected[sizeof rows];
int main(void) {
    unsigned changes=0;
    for(unsigned i=0;i<RP_ROWS_EXPECT;i++) {
        for(unsigned j=0;j<sizeof(rows[i]);j++) {
            unsigned char v=(unsigned char)(i+j);
            int target=j>=0x70 && j<=0x72;
            if(target && (i&(1u<<(j-0x70)))) v=0;
            rows[i][j]=v;
            expected[i*sizeof(rows[i])+j]=target && !v ? 1 : v;
            if(target && !v) changes++;
        }
    }
    RpPlan before,after;
    unsigned char *data=(unsigned char*)rows;
    size_t stride=sizeof(rows[0]);
    uint64_t h=RpHashOutside(data,RP_ROWS_EXPECT,stride);
    RpScan(data,RP_ROWS_EXPECT,stride,&before);
    CHECK(before.bytes_changed==changes && before.rows_allzero_before>0);
    CHECK(!RpAllOpen(data,RP_ROWS_EXPECT,stride));
    CHECK(RpFlushApply(data,RP_ROWS_EXPECT,stride,&after)==changes);
    CHECK(before.rows_changed==after.rows_changed && changes==after.bytes_changed);
    CHECK(RpAllOpen(data,RP_ROWS_EXPECT,stride));
    CHECK(RpHashOutside(data,RP_ROWS_EXPECT,stride)==h);
    CHECK(!memcmp(rows,expected,sizeof(rows)));
    CHECK(RpFlushApply(data,RP_ROWS_EXPECT,stride,NULL)==0);
    CHECK(!memcmp(rows,expected,sizeof(rows)));
    CHECK(!RpFlushApply(NULL,0,RP_STRIDE,&after));
    /* This program runs only in a new isolated build directory. */
    RpCfg cfg;
    SetEnvironmentVariableA("NIOH2_STANCE_ALL",NULL);
    RpCfgLoad(&cfg,NULL);
    CHECK(!cfg.iniFound && cfg.enabled);
    FILE *file=NULL;
    CHECK(!fopen_s(&file,"Nioh2StancePatch_v2.ini","wb") && file);
    CHECK(fputs("[stance]\r\nenabled=0\r\n",file)>=0);
    CHECK(!fclose(file));
    RpCfgLoad(&cfg,NULL);
    CHECK(cfg.iniFound && !cfg.enabled && !cfg.envForceOff);
    CHECK(SetEnvironmentVariableA("NIOH2_STANCE_ALL","1"));
    RpCfgLoad(&cfg,NULL);
    CHECK(!cfg.enabled && !cfg.envForceOff);
    CHECK(SetEnvironmentVariableA("NIOH2_STANCE_ALL","off"));
    RpCfgLoad(&cfg,NULL);
    CHECK(!cfg.enabled && cfg.envForceOff);
    printf("Stance PASS: %u synthetic rows, %u changes, idempotent, 4 configuration cases\n",RP_ROWS_EXPECT,changes);
    return 0;
}
