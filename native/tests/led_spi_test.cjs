const fs=require('fs')
let s=fs.readFileSync('native/main/light_driver.h','utf8')
s=s.slice(s.indexOf('static void pack_led'),s.indexOf('#endif\nstatic void show')).replace('static void pack_led(unsigned rgb)','constexpr void pack_led(unsigned rgb,unsigned char (&frame)[11])').replace('memset(frame,0,sizeof(frame));','for(auto &v:frame) v=0;')
console.log(s)
console.log(`constexpr bool check(unsigned rgb){
  unsigned char data[11]={};pack_led(rgb,data);
  if(data[0]||data[10])return false;
  unsigned channels[]={rgb>>8&255,rgb>>16&255,rgb&255};
  for(int i=0;i<72;i++){
    unsigned v=(data[1+i/8]>>(7-i%8))&1;
    unsigned expected=i%3==0?1:i%3==2?0:(channels[i/24]>>(7-(i/3)%8))&1;
    if(v!=expected)return false;
  }return true;
}
static_assert(check(0)&&check(0xffffff)&&check(0x1a0000)&&check(0x001a00)&&check(0x00001a)&&check(0x123456));
constexpr bool all(){for(unsigned i=0;i<256;i++)if(!check(i*0x010101))return false;return true;}
static_assert(all());`)
