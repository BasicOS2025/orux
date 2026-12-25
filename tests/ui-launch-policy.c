#include <assert.h>
#include "../src/ui-launch-policy.h"
int main(void){
 struct ui_launch_credit p={0};assert(!ui_launch_valid(&p,10,0));
 ui_launch_mark(&p,UINT32_MAX-10,20);assert(ui_launch_valid(&p,10,30));
 struct ui_launch_credit c=ui_launch_fork(&p,10,30);assert(c.phase==2);
 ui_launch_exec(&c,20,40);assert(c.phase==3&&c.exec_ms==20);
 ui_launch_exec(&c,30,50);assert(c.phase==3&&c.exec_ms==20);
 assert(!ui_launch_fork(&c,40,60).phase);
 assert(!ui_launch_valid(&c,120020,50));assert(!ui_launch_valid(&c,40,256000040));
 assert(!ui_launch_fork(&p,60000,30).phase);
 assert(!ui_launch_valid(&p,1,32000020));return 0;
}
