/* 合成回归套件入口。 */
#include <stdio.h>

/* 五套自检的入口与计数（各自 TU 内 static 计数，这里是唯一出口） */
int hook1_suite_main(void);
int hook1_suite_pass(void);
int hook1_suite_fail(void);
int hook1_suite_total(void);

int hook2_suite_main(void);
int hook2_suite_pass(void);
int hook2_suite_fail(void);
int hook2_suite_total(void);

int hook3_suite_main(void);
int hook3_suite_pass(void);
int hook3_suite_fail(void);
int hook3_suite_total(void);

int joint_suite_main(void);
int joint_suite_pass(void);
int joint_suite_fail(void);
int joint_suite_total(void);

int relay_suite_main(void);
int relay_suite_pass(void);
int relay_suite_fail(void);
int relay_suite_total(void);

int main(void)
{
    int rc  = 0;
    int pass = 0, fail = 0, total = 0;

    printf("============================================================================\n");
    printf(" K23  合并 asi（第一钩 0x87BF70 + 第二钩 0x87BE70 + 第三钩 0x7D8D60）\n");
    printf(" 离线自检：零游戏进程 / 零注入 / 零目标内存写入\n");
    printf(" 输入回归：G1 输入位判据（裸按 O 不跳组）/ 第三钩跳过第 10 格\n");
    printf("============================================================================\n");

    rc |= hook1_suite_main();
    rc |= hook2_suite_main();
    rc |= hook3_suite_main();
    rc |= joint_suite_main();
    rc |= relay_suite_main();

    pass  = hook1_suite_pass()  + hook2_suite_pass()  + hook3_suite_pass()  + joint_suite_pass() + relay_suite_pass();
    fail  = hook1_suite_fail()  + hook2_suite_fail()  + hook3_suite_fail()  + joint_suite_fail() + relay_suite_fail();
    total = hook1_suite_total() + hook2_suite_total() + hook3_suite_total() + joint_suite_total() + relay_suite_total();

    printf("\n============================================================================\n");
    printf(" 汇总（五套合计）\n");
    printf("   K1 第一钩（hook1.c）    : PASS %3d / FAIL %d / 共 %3d\n",
           hook1_suite_pass(), hook1_suite_fail(), hook1_suite_total());
    printf("   K2 逻辑（hook2.c）      : PASS %3d / FAIL %d / 共 %3d\n",
           hook2_suite_pass(), hook2_suite_fail(), hook2_suite_total());
    printf("   K3 + TLS（hook3/tls.c） : PASS %3d / FAIL %d / 共 %3d\n",
           hook3_suite_pass(), hook3_suite_fail(), hook3_suite_total());
    printf("   K23 联调（接缝/闸）     : PASS %3d / FAIL %d / 共 %3d\n",
           joint_suite_pass(), joint_suite_fail(), joint_suite_total());
    printf("   中继 cave（k23_relay.c）: PASS %3d / FAIL %d / 共 %3d\n",
           relay_suite_pass(), relay_suite_fail(), relay_suite_total());
    printf("   ------------------------------------------------------------\n");
    printf("   TOTAL                   : PASS %3d / FAIL %d / 共 %3d\n", pass, fail, total);
    printf("============================================================================\n");

    if (fail == 0 && rc == 0) {
        printf(" ALL PASS\n");
        return 0;
    }
    printf(" 有 %d 项未过（suite rc=%d）\n", fail, rc);
    return 1;
}
