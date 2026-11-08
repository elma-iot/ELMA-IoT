#pragma once
#if defined(APP_SPK_BOARD) && !defined(APP_DISABLE_AUDIO) && !defined(APP_DISABLE_WEB_UI)
#include <ESPAsyncWebServer.h>
#include <functional>
namespace MotionCapture {
void begin();
bool armed();
void tick(bool otaActive);
void routes(AsyncWebServer&,std::function<bool(AsyncWebServerRequest*)>);
}
#endif
#if defined(APP_T_EMBED) && !defined(APP_DISABLE_AUDIO) && !defined(APP_DISABLE_WEB_UI)
#include <ESPAsyncWebServer.h>
#include <functional>
namespace MotionCapture {
inline bool armed(){return false;}
inline void tick(bool){}
inline void routes(AsyncWebServer&,std::function<bool(AsyncWebServerRequest*)>){}
}
#endif
