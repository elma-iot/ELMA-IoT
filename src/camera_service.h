#pragma once
#if APP_HAS_CAMERA && !defined(APP_DISABLE_WEB_UI)
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <functional>
void beginCameraService();
void registerCameraRoutes(AsyncWebServer& server,std::function<bool(AsyncWebServerRequest*)> authorized);
#endif

#if APP_HAS_CAMERA && !defined(APP_DISABLE_WEB_UI)
#include <vector>
#include "bulk_allocator.h"
using CameraFrameBytes=std::vector<uint8_t,BulkAllocator<uint8_t>>;
bool copyCameraFrame(CameraFrameBytes& bytes,uint16_t& width,uint16_t& height);
bool withCameraFrame(const std::function<bool(const uint8_t*,size_t,uint16_t,uint16_t)>& callback);
#endif

// Audio capture shares the media service with camera boards. Original T-Embed
// has no camera: provide an empty frame source, never enable camera hardware.
#if defined(APP_T_EMBED) && !APP_HAS_CAMERA && !defined(APP_DISABLE_WEB_UI)
#include <vector>
#include <functional>
#include "bulk_allocator.h"
using CameraFrameBytes=std::vector<uint8_t,BulkAllocator<uint8_t>>;
inline bool copyCameraFrame(CameraFrameBytes&,uint16_t&,uint16_t&){return false;}
inline bool withCameraFrame(const std::function<bool(const uint8_t*,size_t,uint16_t,uint16_t)>&){return false;}
#endif
