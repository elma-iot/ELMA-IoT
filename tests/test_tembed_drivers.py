"""Run the real APA102 transmitter and encoder decoder against recorded GPIO."""
import pathlib,subprocess,tempfile,unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
class TEmbedDrivers(unittest.TestCase):
 def test_frames_and_quadrature(self):
  vc=pathlib.Path('C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
  if not vc.exists():self.skipTest('MSVC required')
  headers=next(ROOT.glob('.pio/libdeps/*/ArduinoJson/src'))
  with tempfile.TemporaryDirectory() as directory:
   p=pathlib.Path(directory)
   (p/'Arduino.h').write_text('''#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
using String=std::string;
#define OUTPUT 1
#define INPUT 0
#define HIGH 1
#define LOW 0
inline int gpioData=0;inline std::vector<int> wire;
inline void pinMode(int,int){}
inline void digitalWrite(int pin,int value){if(pin==42)gpioData=value;if(pin==45&&value)wire.push_back(gpioData);}
inline uint32_t millis(){return 0;}
inline void delayMicroseconds(unsigned){}
#define constrain(v,l,h) std::min(std::max((v),(l)),(h))
''')
   (p/'Adafruit_NeoPixel.h').write_text('''#pragma once
#include <vector>
#define NEO_GRB 0
#define NEO_KHZ800 0
class Adafruit_NeoPixel {std::vector<uint8_t> data;
public:void updateType(int){}void setPin(int){}void updateLength(int n){data.resize(n*3);}uint8_t* getPixels(){return data.data();}void begin(){}
void setPixelColor(int i,uint32_t c){data[3*i]=c>>8;data[3*i+1]=c>>16;data[3*i+2]=c;}void show(){}
};
''')
   (p/'test.cpp').write_text('''#define APP_DISABLE_AUDIO 1
#include "led_array.h"
#include "rotary_decoder.h"
#include <cassert>
#include <iostream>
int main(){
 LedPixelOutput output;output.setPin(42);output.setClock(45);output.updateLength(7);output.begin();output.setPixelColor(0,0xff0000);output.show();
 assert(wire.size()==32+7*32+8);
 auto byte=[](unsigned offset){unsigned value=0;for(unsigned i=0;i<8;i++)value=(value<<1)|wire[offset*8+i];return value;};
 for(unsigned i=0;i<4;i++)assert(byte(i)==0);
 assert(byte(4)==255&&byte(5)==0&&byte(6)==0&&byte(7)==255);
 assert(byte(32)==255);
 wire.clear();for(int i=0;i<7;i++)output.setPixelColor(i,0);output.show();
 for(unsigned i=0;i<7;i++){assert(byte(4+i*4)==255);for(unsigned j=1;j<4;j++)assert(byte(4+i*4+j)==0);}
 RotaryDecoder decoder;
 for(int i=0;i<100000;i++)for(uint8_t state:{2,3,1,0})decoder.sample(state);
 assert(decoder.position==100000);
 for(int i=0;i<100000;i++)for(uint8_t state:{1,3,2,0})decoder.sample(state);
 assert(decoder.position==0);
 for(int i=0;i<100;i++)for(uint8_t state:{2,0,1,0})decoder.sample(state);
 assert(decoder.position==0);
 decoder.sample(3);decoder.sample(0);assert(decoder.position==0);
 decoder.position=INT32_MAX;for(uint8_t state:{2,3,1,0})decoder.sample(state);assert(decoder.position==INT32_MAX);
 decoder.position=INT32_MIN;for(uint8_t state:{1,3,2,0})decoder.sample(state);assert(decoder.position==INT32_MIN);
 std::cout<<"PASS APA102 start/BGR/end/black frames; encoder direction, bounce, invalid transitions and overflow\\n";
}
''')
   (p/'run.cmd').write_text(f'call "{vc}" >nul\ncl /nologo /std:c++17 /EHsc /I"{p}" /I"{headers}" /I"{ROOT/"src"}" /I"{ROOT/"include"}" "{p/"test.cpp"}" /Fe:"{p/"test.exe"}"\n')
   subprocess.run(['cmd','/c',str(p/'run.cmd')],cwd=p,check=True)
   subprocess.run([str(p/'test.exe')],check=True)
if __name__=='__main__':unittest.main()
