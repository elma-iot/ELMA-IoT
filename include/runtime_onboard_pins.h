#pragma once
#include <cstring>
inline bool onboardPeripheralPin(const char* group,const char* profile,unsigned index,const char* signal,int pin){
if(index)return false;
#if APP_COMPILED_BOARD_PROFILE_ID == 34
if(pin==12&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"SCK"))return true;
if(pin==11&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"MOSI"))return true;
if(pin==10&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"CS"))return true;
if(pin==13&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"DC"))return true;
if(pin==9&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"RST"))return true;
if(pin==15&&!strcmp(group,"display")&&!strcmp(profile,"spi-tft")&&!strcmp(signal,"BL"))return true;
if(pin==7&&!strcmp(group,"audio")&&!strcmp(profile,"max98357a-i2s-amp")&&!strcmp(signal,"BCLK"))return true;
if(pin==5&&!strcmp(group,"audio")&&!strcmp(profile,"max98357a-i2s-amp")&&!strcmp(signal,"WS"))return true;
if(pin==6&&!strcmp(group,"audio")&&!strcmp(profile,"max98357a-i2s-amp")&&!strcmp(signal,"DIN"))return true;
if(pin==47&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"SCK"))return true;
if(pin==21&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"WS"))return true;
if(pin==14&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"SD"))return true;
if(pin==48&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"MCLK"))return true;
if(pin==18&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"SDA"))return true;
if(pin==8&&!strcmp(group,"audioIn")&&!strcmp(profile,"tembed-es7210")&&!strcmp(signal,"SCL"))return true;
if(pin==42&&!strcmp(group,"control")&&!strcmp(profile,"apa102-led-strip")&&!strcmp(signal,"DIN"))return true;
if(pin==45&&!strcmp(group,"control")&&!strcmp(profile,"apa102-led-strip")&&!strcmp(signal,"CLK"))return true;
if(pin==2&&!strcmp(group,"input")&&!strcmp(profile,"rotary-encoder")&&!strcmp(signal,"A"))return true;
if(pin==1&&!strcmp(group,"input")&&!strcmp(profile,"rotary-encoder")&&!strcmp(signal,"B"))return true;
if(pin==0&&!strcmp(group,"input")&&!strcmp(profile,"rotary-encoder")&&!strcmp(signal,"SW"))return true;
if(pin==39&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==40&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==41&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==38&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==4&&!strcmp(group,"sensor")&&!strcmp(profile,"battery-voltage-divider-220k")&&!strcmp(signal,"SIGNAL"))return true;
#endif
#if APP_COMPILED_BOARD_PROFILE_ID == 26
if(pin==5&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==18&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==23&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==19&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==34&&!strcmp(group,"sensor")&&!strcmp(profile,"ldr")&&!strcmp(signal,"SIG"))return true;
#endif
#if APP_COMPILED_BOARD_PROFILE_ID == 27
if(pin==5&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==18&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==23&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==19&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==34&&!strcmp(group,"sensor")&&!strcmp(profile,"ldr")&&!strcmp(signal,"SIG"))return true;
#endif
#if APP_COMPILED_BOARD_PROFILE_ID == 28
if(pin==5&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==18&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==23&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==19&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==34&&!strcmp(group,"sensor")&&!strcmp(profile,"ldr")&&!strcmp(signal,"SIG"))return true;
#endif
#if APP_COMPILED_BOARD_PROFILE_ID == 4
if(pin==2&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==11&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==3&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==12&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==39&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"SCK"))return true;
if(pin==40&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"WS"))return true;
if(pin==38&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"SD"))return true;
#endif
#if APP_COMPILED_BOARD_PROFILE_ID == 32
if(pin==2&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"CS"))return true;
if(pin==11&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"SCK"))return true;
if(pin==3&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MOSI"))return true;
if(pin==12&&!strcmp(group,"storage")&&!strcmp(profile,"microsd-spi")&&!strcmp(signal,"MISO"))return true;
if(pin==39&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"SCK"))return true;
if(pin==40&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"WS"))return true;
if(pin==38&&!strcmp(group,"audioIn")&&!strcmp(profile,"spk-dual-mic")&&!strcmp(signal,"SD"))return true;
#endif
return false;
}
