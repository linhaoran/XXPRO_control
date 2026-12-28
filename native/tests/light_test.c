#include "../main/lights.h"
#define CHECK(x) do {if(!(x))return __LINE__;}while(0)
#define RGB(t,on,j,r,s,m,b) render(&l,t,on,j,r,s,m,b,255)
int main(void){
    lights_t l={0};
    CHECK(RGB(0,0,0,0,0,0,0)==WHITE);
    CHECK(RGB(1100,0,0,0,0,0,0)==BLUE);
    CHECK(RGB(1200,0,1,0,0,0,0)==DARK);
    CHECK(RGB(3100,0,1,1,0,0,0)==ORANGE);
    CHECK(RGB(3100,1,0,0,0,0,0)==BLUE);
    CHECK(RGB(3100,1,0,0,1,1,0)==PURPLE);
    CHECK(RGB(3100,1,0,0,2,1,0)==YELLOW);
    CHECK(RGB(3100,1,0,0,3,0,0)==GREEN);
    CHECK(RGB(4800,1,0,0,3,1,0)==0x0100);
    CHECK(render(&l,4800,1,0,0,3,1,0,26)==0x0100);
    CHECK(render(&l,6000,1,0,0,3,1,0,26)==0x1a00);
    CHECK(render(&l,5400,1,0,0,3,1,0,26)==0x0700);
    CHECK(render(&l,6600,1,0,0,3,1,0,26)==0x0700);
    CHECK(render(&l,7200,1,0,0,3,1,0,26)==0x0100);
    CHECK(render(&l,7200,1,0,0,3,1,0,0)==0);
    CHECK(RGB(6000,1,0,0,3,1,0)==GREEN);
    CHECK(RGB(6000,1,0,0,3,1,1)==RED);
    feedback(&l,6100,5,180,0,0);
    CHECK(RGB(6220,1,0,0,3,0,0)==WHITE);
    feedback(&l,6260,5,180,5,180);
    CHECK(RGB(6260,1,0,0,3,0,0)==GREEN);
    feedback(&l,6300,17,-20,5,180);
    CHECK(RGB(6300,1,0,0,3,0,0)==CYAN);
    feedback(&l,6500,17,29,17,0);
    CHECK(RGB(6500,1,0,0,3,0,0)==GREEN);
    feedback(&l,6600,17,30,17,0);
    CHECK(RGB(6600,1,0,0,3,0,0)==CYAN);
    l.alert=7600;
    CHECK(RGB(6600,1,0,0,3,0,0)==RED);
    CHECK(RGB(6800,1,0,0,3,0,0)==DARK);
    CHECK(render(&l,6600,1,0,0,3,0,0,0)==0);
    return 0;
}
