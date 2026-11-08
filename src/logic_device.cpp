#include "rotary_hmi.h"
#include "runtime_onboard_pins.h"
#include <driver/gpio.h>
#include <WiFi.h>
#include "logic_device.h"
#include "led_array.h"
#if !defined(APP_DISABLE_AUDIO)
#include "led_microphone.h"
#endif
#include "portable_peripherals.h"
#include "peripheral_pin_binding.h"
#include "runtime_peripherals.h"
#include "runtime_board_pins.h"
#include "system_metrics.h"
#include "device_log.h"
#include "storage_backend.h"
#include "logic_validation.h"
#include "rs485_service.h"
#include "amoled_sensors.h"
#include "can_service.h"
#include "logic_catalog.h"
#include "logic_storage.h"
#include "logic_storage_graph.h"
#include "logic_recovery_policy.h"
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_random.h>
#include <cstring>

namespace {
bool releaseEditorCatalog(JsonDocument& graph) {
    // Live validation already excludes the catalog; avoid another graph copy.
    if(!graph.containsKey("devices"))return !graph.overflowed();
    graph.remove("devices");
    // ArduinoJson remove/shrinkToFit keeps freed slots in its pool. Copy the
    // small executable graph to return the catalog's pools to the system heap.
    JsonDocument compact(graph.allocator());
    if(!compact.set(graph) || compact.overflowed()) {
        // Compaction is optional. Under heap fragmentation a second full graph
        // may not fit even though the original executable graph remains valid.
        // Reuse that graph rather than reject an already-persisted edit.
        graph.shrinkToFit();
        return !graph.overflowed();
    }
    graph=std::move(compact);return true;
}
constexpr uint32_t kLogicActivityMagic = 0x454c4d41u;
constexpr uint32_t kLogicActionStableMs = 30000u;
constexpr uint8_t kLogicMaxAutoRetries = ElmaLogic::MaxAutoRetries;
constexpr char kLogicRecoveryNamespace[] = "logic_guard";
struct LogicActivityMarker {uint32_t magic;char node[64];char group[64];};
RTC_NOINIT_ATTR LogicActivityMarker logicActivityMarker;

bool abnormalRuntimeReset() {
    const esp_reset_reason_t reason=esp_reset_reason();
    return reason==ESP_RST_PANIC||reason==ESP_RST_INT_WDT||reason==ESP_RST_TASK_WDT||reason==ESP_RST_WDT;
}
void markLogicActivity(const char* node,const std::string& group) {
    logicActivityMarker.magic=kLogicActivityMagic;
    std::strncpy(logicActivityMarker.node,node?node:"",sizeof(logicActivityMarker.node)-1);
    logicActivityMarker.node[sizeof(logicActivityMarker.node)-1]='\0';
    std::strncpy(logicActivityMarker.group,group.c_str(),sizeof(logicActivityMarker.group)-1);
    logicActivityMarker.group[sizeof(logicActivityMarker.group)-1]='\0';
}
void clearLogicActivity(){logicActivityMarker.magic=0;logicActivityMarker.node[0]='\0';logicActivityMarker.group[0]='\0';}

int pin(JsonObjectConst node) {
    for (JsonPairConst item : node["binding"]["pins"].as<JsonObjectConst>())
        if (item.value().is<int>() && item.value().as<int>() >= 0) return item.value().as<int>();
    return -1;
}
std::string outputKey(JsonObjectConst node) {
    if(node["type"]=="hardware.led")return "builtin-led";
    if(node["type"]=="hardware.gpio"&&(node["parameters"]["mode"]=="output"||node["parameters"]["mode"]=="pwm"))return "pin:"+std::to_string(node["parameters"]["pin"]|-1);
    if(LedArrays::matches(node))return "array:"+std::to_string(node["binding"]["pins"]["DIN"]|-1);
    if(PortablePeripherals::output(node)||(node["binding"]["group"]=="control"&&String(node["peripheral"]["profile"]|"").indexOf("relay")>=0))return "pin:"+std::to_string(pin(node));
    return {};
}
}

void LogicDevice::rememberOutput(JsonObjectConst node,JsonVariantConst args) {
    auto key=outputKey(node);if(key.empty())return;
    if(args["action"]=="release")outputOwners_.erase(key);
    else outputOwners_[key]=node["id"]|"";
}
void LogicDevice::stopOwnedOutputs(const char* groupId) {
    for(auto it=outputOwners_.begin();it!=outputOwners_.end();) {
        if(groupId&&groupForNode(it->second.c_str())!=groupId){++it;continue;}
        for(JsonObjectConst node:runtime_.nodes())if(node["id"]==it->second.c_str()) {
            JsonDocument args;args["action"]="off";std::string ignored;
            if(node["type"]=="hardware.gpio")gpio_.resetNode(it->second.c_str());
            else if(LedArrays::matches(node))LedArrays::releasePin(node["binding"]["pins"]["DIN"]|-1);
            else if(PortablePeripherals::output(node))PortablePeripherals::action(node,args.as<JsonVariantConst>(),ignored);
            else if(node["type"]=="hardware.led"){if(actions_)actions_(node,args.as<JsonVariantConst>(),ignored);}
            else {int gpio=pin(node);if(gpio>=0)digitalWrite(gpio,LOW);}
            break;
        }
        it=outputOwners_.erase(it);
    }
    if(audioOwned_&&(!groupId||groupForNode(audioOwner_.c_str())==groupId))for(JsonObjectConst node:runtime_.nodes())if(node["id"]==audioOwner_){
        JsonDocument args;args["action"]="stop";std::string ignored;if(actions_)actions_(node,args.as<JsonVariantConst>(),ignored);audioOwned_=false;break;
    }
    if(!groupId||!std::strcmp(logicActivityMarker.group,groupId)){clearLogicActivity();activityStableAt_=0;actionMarkedThisTick_=false;}
}

std::string LogicDevice::groupForNode(const char* nodeId) const {
    if(!nodeId||!*nodeId)return {};
    for(JsonObjectConst group:runtime_.graph()["groups"].as<JsonArrayConst>())
        for(JsonVariantConst member:group["nodes"].as<JsonArrayConst>())
            if(member==nodeId)return group["id"]|"";
    return {};
}

void LogicDevice::clearRecoveryState() {
    Preferences preferences;
    if(preferences.begin(kLogicRecoveryNamespace,false)){
        preferences.remove("active");preferences.remove("group");preferences.remove("node");preferences.remove("warning");preferences.remove("retries");preferences.end();
    }
    quarantinedGroup_.clear();quarantinedNode_.clear();recoveryWarning_.clear();
    recoveryConfirmationRequired_=false;recoveryAppliedThisBoot_=false;
    recoveryRetries_=0;recoveryStableAt_=0;
}

void LogicDevice::loadRecoveryState(JsonDocument& graph) {
    Preferences preferences;
    if(preferences.begin(kLogicRecoveryNamespace,true)){
        recoveryRetries_=preferences.getUChar("retries",0);
        if(preferences.getBool("active",false)){
            quarantinedGroup_=preferences.getString("group","").c_str();
            quarantinedNode_=preferences.getString("node","").c_str();
            recoveryWarning_=preferences.getString("warning","").c_str();
            recoveryConfirmationRequired_=true;
        }
        preferences.end();
    }
    // An empty editor has no automation to recover. Unrelated audio/display
    // crashes must not consume its retry budget or leave a permanent warning.
    if(graph["nodes"].as<JsonArrayConst>().size()==0){
        if(recoveryConfirmationRequired_ || recoveryRetries_)clearRecoveryState();
        clearLogicActivity();
        return;
    }
    // Old releases stopped on the first crash or merely on a storage migration.
    // Release only those identifiable legacy guards, never a current exhausted
    // retry budget or an ordinary user-selected Stop/Pause state.
    if(recoveryConfirmationRequired_ && ElmaLogic::legacyPrematureStop(recoveryWarning_,recoveryRetries_)){
        for(JsonObject group:graph["groups"].as<JsonArray>())
            if(!quarantinedGroup_.empty() && group["id"]==quarantinedGroup_)group["mode"]="playing";
        clearRecoveryState();mode_="playing";graph["mode"]="playing";
        recoveryAppliedThisBoot_=true;
    }
    const auto recoveryAction=ElmaLogic::recoveryAction(abnormalRuntimeReset(),mode_=="playing",recoveryConfirmationRequired_,recoveryRetries_);
    if(recoveryAction!=ElmaLogic::RecoveryAction::None){
        const std::string lastNode=logicActivityMarker.magic==kLogicActivityMagic?logicActivityMarker.node:"";
        bool retrySaved=false;
        if(recoveryAction==ElmaLogic::RecoveryAction::Retry){
            Preferences writer;
            if(writer.begin(kLogicRecoveryNamespace,false)){
                retrySaved=writer.putUChar("retries",recoveryRetries_+1)==1;
                writer.end();
            }
        }
        if(retrySaved){
            ++recoveryRetries_;
            recoveryStableAt_=millis()+kLogicActionStableMs;
            recoveryWarning_="Logics restarted after an unexpected device reset (automatic retry "+
                std::to_string(recoveryRetries_)+" of "+std::to_string(kLogicMaxAutoRetries)+").";
            DebugLog.printf("[logic-guard] automatic retry %u/%u after abnormal reset; last node=%s\n",
                static_cast<unsigned>(recoveryRetries_),static_cast<unsigned>(kLogicMaxAutoRetries),lastNode.c_str());
        } else {
            quarantinedNode_=lastNode;
            quarantinedGroup_.clear();
            recoveryWarning_=recoveryRetries_>=kLogicMaxAutoRetries
                ? "Logics stopped after three automatic restart attempts failed. Review the graph and device logs, then explicitly start it."
                : "Logics stopped because its restart counter could not be saved. Check internal storage, then explicitly start it.";
            recoveryConfirmationRequired_=true;recoveryAppliedThisBoot_=true;
            Preferences writer;
            if(writer.begin(kLogicRecoveryNamespace,false)){
                writer.putBool("active",true);writer.putString("group","");
                writer.putString("node",quarantinedNode_.c_str());writer.putString("warning",recoveryWarning_.c_str());writer.end();
            }
            DebugLog.printf("[logic-guard] %s\n",recoveryWarning_.c_str());
        }
    } else if(!abnormalRuntimeReset() && !recoveryConfirmationRequired_ && recoveryRetries_){
        // A clean boot breaks the crash streak; a stable running interval also clears it below.
        Preferences writer;
        if(writer.begin(kLogicRecoveryNamespace,false)){writer.remove("retries");writer.end();}
        recoveryRetries_=0;
    }
    clearLogicActivity();
    if(!recoveryConfirmationRequired_)return;

    bool nodeExists=quarantinedNode_.empty();
    for(JsonObjectConst node:graph["nodes"].as<JsonArrayConst>())if(node["id"]==quarantinedNode_){nodeExists=true;break;}
    if(!nodeExists && !quarantinedGroup_.empty()){clearRecoveryState();return;}
    bool groupStopped=false;
    if(!quarantinedGroup_.empty())for(JsonObject group:graph["groups"].as<JsonArray>())if(group["id"]==quarantinedGroup_){group["mode"]="stopped";groupStopped=true;break;}
    if(!groupStopped){quarantinedGroup_.clear();mode_="stopped";graph["mode"]="stopped";}
}

bool LogicDevice::buildPeripheralDevices(const SettingsBundle& settings,JsonDocument& next,String& error){
 JsonDocument profiles,helpers,config;
 const String selections=settings.ui.peripheralProfileSelections,bindings=settings.ui.peripheralHelperBindings;
 bool ok=!deserializeJson(profiles,selections)&&!deserializeJson(helpers,bindings);
 config["audio"]["wsPin"]=settings.audio.wsPin;config["audio"]["bclkPin"]=settings.audio.bclkPin;config["audio"]["doutPin"]=settings.audio.doutPin;
 config["oled"]["sdaPin"]=settings.oled.sdaPin;config["oled"]["sclPin"]=settings.oled.sclPin;config["oled"]["resetPin"]=settings.oled.resetPin;
 config["sd"]["csPin"]=settings.sd.csPin;config["sd"]["sckPin"]=settings.sd.sckPin;config["sd"]["mosiPin"]=settings.sd.mosiPin;config["sd"]["misoPin"]=settings.sd.misoPin;
 config["battery"]["adcPin"]=settings.battery.adcPin;config["_firstDivider"]=RuntimePeripherals::firstDivider(profiles.as<JsonObjectConst>());
 config["device"]["statusLedPin"]=settings.device.statusLedPin;config["device"]["statusLedType"]=settings.device.statusLedType;
 if(ok)ok=RuntimePeripherals::validateResources(profiles.as<JsonObjectConst>(),helpers.as<JsonObjectConst>(),config["device"],error,RuntimePeripherals::graphPwm(runtime_.nodes()));
 if(ok)ok=RuntimePeripherals::reconcile(next,devices_.as<JsonArrayConst>(),profiles.as<JsonObjectConst>(),helpers.as<JsonObjectConst>(),config.as<JsonObjectConst>(),error);
 if(!ok){if(error.isEmpty())error="Cannot read peripheral settings";return false;}
 {
  JsonArray entries=next.as<JsonArray>();
  for(size_t i=entries.size();i>0;--i){String type=entries[i-1]["type"]|"";
   if((type.startsWith("hardware.can.")&&!CanBus::available())||(type.startsWith("hardware.modbus.")&&!Rs485::available()))entries.remove(i-1);
  }
  JsonDocument filter,catalog;
  if(CanBus::available())for(const char* key:{"configure","send","received","status"})filter[String("hardware.can.")+key]=true;
  if(Rs485::available())for(const char* key:{"read","received","value","status"})filter[String("hardware.modbus.")+key]=true;
  if(filter.size()&&!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter)))for(JsonPairConst entry:catalog.as<JsonObjectConst>()){
   bool exists=false;for(JsonObjectConst n:entries)if(n["type"]==entry.key().c_str())exists=true;
   if(!exists){JsonObject n=entries.add<JsonObject>();n.set(entry.value());n["type"]=entry.key().c_str();n["title"]=entry.key().c_str();n["category"]="Communication";}
  }
 }
 std::string why;
 for(JsonObject n:next.as<JsonArray>())if(LedArrays::matches(n)){
  const String key="control:"+String(n["binding"]["index"]|0);
  if(!LedArrays::updateBinding(n["binding"],helpers[key],why)){error=why.c_str();return false;}
  if(n["type"]=="peripheral.strip")n["parameters"].set(n["binding"]["defaults"]);
 }
 for(JsonObjectConst n:next.as<JsonArrayConst>())if(n["binding"]["kind"]=="peripheral"){
  const char* id=n["peripheral"]["id"]|"";
  for(JsonPairConst signal:n["binding"]["pins"].as<JsonObjectConst>()){
   int pin=signal.value()|-1;if(pin<0)continue;
   const std::string group=n["binding"]["group"]|"",key=signal.key().c_str();
   const bool output=group=="control"||group=="audio"||key=="SDA"||key=="SCL"||key=="SCK"||key=="MOSI"||key=="CS"||key=="DC"||key=="RST"||key=="BL";
   String profile=n["peripheral"]["profile"]|"";
   const bool analog=((profile.indexOf("potentiometer")>=0||profile.indexOf("joystick")>=0)&&strcmp(signal.key().c_str(),"SW"))||profile=="battery-voltage-divider-220k";
   const bool builtin=onboardPeripheralPin(group.c_str(),profile.c_str(),n["binding"]["index"]|0,key.c_str(),pin);
   if(analog&&!builtin&&physicalPins_[String(pin)]["analog"]!=true){error="This peripheral requires an available analog GPIO";return false;}
   JsonObjectConst caps=physicalPins_[String(pin)].as<JsonObjectConst>();
   if(!GPIO_IS_VALID_GPIO(pin)||(output&&!GPIO_IS_VALID_OUTPUT_GPIO(pin))||(!builtin&&(caps.isNull()||(!settings.ui.gpioSafetyOverride&&caps["safe"]!=true&&caps["compiled"]!=true)))){
    error="Peripheral GPIO is unavailable or reserved on this board: "+String(pin);return false;
   }
   for(int reserved:{int(settings.device.statusLedPin),settings.device.statusLedType=="rgb"?settings.device.statusLedGreenPin:-1,settings.device.statusLedType=="rgb"?settings.device.statusLedBluePin:-1})if(pin==reserved){error="Peripheral GPIO conflicts with the status LED";return false;}
   for(JsonObjectConst graphNode:runtime_.nodes())if(graphNode["type"]=="hardware.gpio"&&graphNode["parameters"]["pin"]==pin){error="Peripheral GPIO is used by a Logics GPIO node";return false;}
   for(JsonObjectConst other:next.as<JsonArrayConst>())if(other["binding"]["kind"]=="peripheral"&&strcmp(other["peripheral"]["id"]|"",id)){
    for(JsonPairConst port:other["binding"]["pins"].as<JsonObjectConst>())if(port.value()==pin){
     const bool shared=!strcmp(signal.key().c_str(),port.key().c_str())&&(!strcmp(port.key().c_str(),"SDA")||!strcmp(port.key().c_str(),"SCL"));
     if(!shared){error="Peripheral GPIO is already assigned to another peripheral: "+String(pin);return false;}
    }
   }
  }
 }
 // Remove occupied signals from the generic GPIO palette, restoring freed pins.
 for(JsonObject n:next.as<JsonArray>())if(n["type"]=="hardware.gpio"){
  n["binding"]["allowedPins"].set(physicalPins_);
  if(!settings.ui.gpioSafetyOverride){JsonObject pins=n["binding"]["allowedPins"];for(JsonPair entry:physicalPins_.as<JsonObject>())if(entry.value()["safe"]!=true)pins.remove(entry.key().c_str());}
  for(JsonObjectConst peripheral:next.as<JsonArrayConst>())if(peripheral["binding"]["kind"]=="peripheral")for(JsonPairConst pin:peripheral["binding"]["pins"].as<JsonObjectConst>())if(pin.value().as<int>()>=0)n["binding"]["allowedPins"].remove(String(pin.value().as<int>()));
  for(int pin:{int(settings.device.statusLedPin),settings.device.statusLedType=="rgb"?settings.device.statusLedGreenPin:-1,settings.device.statusLedType=="rgb"?settings.device.statusLedBluePin:-1})n["binding"]["allowedPins"].remove(String(pin));
 }
 return !next.overflowed();
}

bool LogicDevice::validatePeripheralConfiguration(SettingsBundle& settings,String& error){
 if(!mutex_)return true;
 if(xSemaphoreTake(mutex_,pdMS_TO_TICKS(100))!=pdTRUE){error="Peripheral configuration is busy; retry";return false;}
 JsonDocument next,profiles,helpers;
 bool ok=!deserializeJson(profiles,settings.ui.peripheralProfileSelections)&&!deserializeJson(helpers,settings.ui.peripheralHelperBindings);
 if(ok)ok=RuntimePeripherals::assignIds(profiles.as<JsonObjectConst>(),helpers.as<JsonObject>(),devices_.as<JsonArrayConst>(),[](){return std::string("web:")+std::to_string(esp_random())+":"+std::to_string(esp_random());},error);
 if(ok){settings.ui.peripheralHelperBindings="";serializeJson(helpers,settings.ui.peripheralHelperBindings);profiles.clear();helpers.clear();ok=buildPeripheralDevices(settings,next,error);}
 xSemaphoreGive(mutex_);return ok;
}

void LogicDevice::configureRuntimePeripherals(const SettingsBundle& settings){
 const std::array<int,19> hardware={settings.audio.wsPin,settings.audio.bclkPin,settings.audio.doutPin,settings.audio.enabled,settings.oled.sdaPin,settings.oled.sclPin,settings.oled.resetPin,settings.oled.enabled,settings.sd.csPin,settings.sd.sckPin,settings.sd.mosiPin,settings.sd.misoPin,settings.sd.enabled,settings.battery.adcPin,settings.device.statusLedPin,settings.device.statusLedGreenPin,settings.device.statusLedBluePin,settings.ui.gpioSafetyOverride,settings.device.statusLedType=="rgb"?2:settings.device.statusLedType=="neopixel"?1:0};
 const bool unchanged=runtimeProfiles_==settings.ui.peripheralProfileSelections&&runtimeHelpers_==settings.ui.peripheralHelperBindings&&runtimeHardware_==hardware;
 if(shutdown_||(unchanged&&(peripheralsReady_||int32_t(millis()-peripheralRetryAt_)<0))||!mutex_||xSemaphoreTake(mutex_,0)!=pdTRUE)return;
 const String selections=settings.ui.peripheralProfileSelections,bindings=settings.ui.peripheralHelperBindings;
 JsonDocument next;String error;bool ok=buildPeripheralDevices(settings,next,error);
 if(ok){
  peripheralError_.clear();
  bool removed=false;
  for(JsonObjectConst node:runtime_.nodes())if(node["binding"]["kind"]=="peripheral"){
   bool found=false;for(JsonObjectConst definition:next.as<JsonArrayConst>())if(node["peripheral"]["id"]==definition["peripheral"]["id"]&&node["type"]==definition["type"]){found=true;break;}
   removed|=!found;
  }
  if(removed){stopOwnedOutputs();runtime_.pause(millis());mode_="paused";peripheralError_="A Logics peripheral was removed; update its graph before resuming";}
  for(JsonObjectConst old:devices_.as<JsonArrayConst>())if(LedArrays::matches(old)){
   bool found=false;for(JsonObjectConst n:next.as<JsonArrayConst>())if(old["peripheral"]["id"]==n["peripheral"]["id"]){found=true;break;}
   if(!found)LedArrays::releasePin(old["binding"]["pins"]["DIN"]|-1);
  }
  devices_=std::move(next);
  RotaryInputs::configure(devices_.as<JsonArrayConst>());
  for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(n["binding"]["kind"]=="peripheral")runtime_.setPeripheralBinding(n["peripheral"]["id"]|"",n["binding"]);
  runtimeProfiles_=selections;runtimeHelpers_=bindings;arrayHelpers_="";
  runtimeHardware_=hardware;
  peripheralsReady_=true;
  ++peripheralRevision_;
 }else {
  stopOwnedOutputs();LedArrays::reset();runtime_.pause(millis());mode_="paused";
  peripheralsReady_=false;peripheralError_=error.length()?error.c_str():"Cannot read peripheral settings";
  runtimeProfiles_=selections;runtimeHelpers_=bindings;runtimeHardware_=hardware;peripheralRetryAt_=millis()+1000;
 }
 xSemaphoreGive(mutex_);
}

bool LogicDevice::configurePeripheralPins(const SettingsBundle& settings){
 if(!mutex_)return true;
 if(xSemaphoreTake(mutex_,0)!=pdTRUE)return false;
 JsonDocument helpers,primary,profiles,filter;
 bool ok=!deserializeJson(helpers,settings.ui.peripheralHelperBindings);
 filter["sensors"]=true;
 ok=ok&&!deserializeJson(profiles,settings.ui.peripheralProfileSelections,DeserializationOption::Filter(filter));
 int first=-1,index=0;for(JsonVariantConst p:profiles["sensors"].as<JsonArrayConst>()){
  if(String(p|"").indexOf("voltage-divider")>=0){first=index;break;}++index;
 }
 primary["_firstDivider"]=first;primary["battery"]["adcPin"]=settings.battery.adcPin;
 primary["audio"]["wsPin"]=settings.audio.wsPin;primary["audio"]["bclkPin"]=settings.audio.bclkPin;primary["audio"]["doutPin"]=settings.audio.doutPin;
 primary["oled"]["sdaPin"]=settings.oled.sdaPin;primary["oled"]["sclPin"]=settings.oled.sclPin;primary["oled"]["resetPin"]=settings.oled.resetPin;
 primary["sd"]["csPin"]=settings.sd.csPin;primary["sd"]["sckPin"]=settings.sd.sckPin;primary["sd"]["mosiPin"]=settings.sd.mosiPin;primary["sd"]["misoPin"]=settings.sd.misoPin;
 ok=ok&&!helpers.overflowed()&&!primary.overflowed()&&!profiles.overflowed();
 if(!ok){peripheralError_="Peripheral GPIO settings could not be read; retrying";xSemaphoreGive(mutex_);return false;}
 for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(!LedArrays::matches(n)&&PeripheralPins::changed(n,helpers.as<JsonObjectConst>(),primary.as<JsonObjectConst>()))
  for(JsonPairConst p:n["binding"]["pins"].as<JsonObjectConst>()){
   int next=PeripheralPins::resolve(n,p.key().c_str(),helpers.as<JsonObjectConst>(),primary.as<JsonObjectConst>());
   if(next>=0&&(!GPIO_IS_VALID_GPIO(next)||(PortablePeripherals::output(n)&&!GPIO_IS_VALID_OUTPUT_GPIO(next)))){peripheralError_="Peripheral GPIO is unavailable on this chip";xSemaphoreGive(mutex_);return false;}
  }
 struct Output {const char* id;uint16_t duty;};std::vector<Output> outputs;
 for(JsonObjectConst old:runtime_.nodes())if(!LedArrays::matches(old)&&PeripheralPins::changed(old,helpers.as<JsonObjectConst>(),primary.as<JsonObjectConst>())){
   auto owner=outputOwners_.find(outputKey(old));
   if(owner!=outputOwners_.end()&&owner->second==(old["id"]|"")){
    int gpio=pin(old);if(gpio<0||gpio>=64){outputOwners_.erase(owner);continue;}
    uint16_t duty=PortablePeripherals::output(old)?PortablePeripherals::outputDuty[gpio]:(digitalRead(gpio)?1023:0);
    outputs.push_back({old["id"]|"",duty});
    JsonDocument args;args["action"]="off";std::string ignored;
    if(PortablePeripherals::output(old))PortablePeripherals::action(old,args.as<JsonVariantConst>(),ignored);
    if(GPIO_IS_VALID_OUTPUT_GPIO(gpio)){digitalWrite(gpio,LOW);pinMode(gpio,INPUT);}
    outputOwners_.erase(owner);
   }
 }
 for(JsonObject n:devices_.as<JsonArray>())if(!LedArrays::matches(n)&&PeripheralPins::changed(n,helpers.as<JsonObjectConst>(),primary.as<JsonObjectConst>())){
  const char* id=n["peripheral"]["id"]|"";
  PeripheralPins::apply(n,helpers.as<JsonObjectConst>(),primary.as<JsonObjectConst>());
  runtime_.setPeripheralPins(id,n["binding"]["pins"].as<JsonObjectConst>());
 }
 RotaryInputs::configure(devices_.as<JsonArrayConst>());
 for(const auto& output:outputs)for(JsonObjectConst n:runtime_.nodes())if(n["id"]==output.id&&mode_=="playing"&&runtime_.nodeRunning(output.id)){
  int gpio=pin(n);if(gpio<0)continue;
  JsonDocument args;args["action"]="set";std::string ignored;
  if(PortablePeripherals::output(n)){args["value"]=n["peripheral"]["profile"]=="relay-module"?(output.duty?1.:0.):output.duty*100./1023.;PortablePeripherals::action(n,args.as<JsonVariantConst>(),ignored);}
  else {pinMode(gpio,OUTPUT);digitalWrite(gpio,output.duty?HIGH:LOW);}
  rememberOutput(n,args.as<JsonVariantConst>());
 }
 if(peripheralError_.rfind("Peripheral GPIO",0)==0)peripheralError_.clear();
 xSemaphoreGive(mutex_);return true;
}

// Called from the main loop so array allocation/refresh never runs in TCP callbacks.
void LogicDevice::configureLedArrays(const String& helpers){
 if(shutdown_||!peripheralsReady_||arrayHelpers_==helpers||!mutex_||xSemaphoreTake(mutex_,0)!=pdTRUE)return;
 // A TCP settings save can replace the source String while pixels are being
 // allocated. Cache exactly the document we applied, never the newer reference.
 const String appliedHelpers=helpers;
 JsonDocument options,updated;std::string error;
 if(deserializeJson(options,appliedHelpers)){xSemaphoreGive(mutex_);return;}
 updated.set(devices_);
 for(JsonObject n:updated.as<JsonArray>())if(LedArrays::matches(n)){
  String key="control:"+String(n["binding"]["index"]|0);
  if(!LedArrays::updateBinding(n["binding"],options[key],error))break;
  if(n["type"]=="peripheral.strip")n["parameters"].set(n["binding"]["defaults"]);
  for(const char* signal:{"DIN","CLK"}){
   if(!strcmp(signal,"CLK")&&n["binding"]["pins"][signal].isNull())continue;
   int pin=n["binding"]["pins"][signal]|-1;
   if(!GPIO_IS_VALID_OUTPUT_GPIO(pin)||pin==(ledBinding_["pin"]|-1)||pin==(ledBinding_["greenPin"]|-1)||pin==(ledBinding_["bluePin"]|-1)){error="LED output GPIO conflicts with board configuration";break;}
  }
  if(!error.empty())break;
 }
 if(error.empty())for(JsonObjectConst n:updated.as<JsonArrayConst>())if(LedArrays::matches(n)){
  for(const char* signal:{"DIN","CLK"}){
  if(!strcmp(signal,"CLK")&&n["binding"]["pins"][signal].isNull())continue;
  int pin=n["binding"]["pins"][signal]|-1;
  const char* id=n["peripheral"]["id"]|"";
  for(JsonObjectConst other:updated.as<JsonArrayConst>())if(strcmp(other["peripheral"]["id"]|"",id)!=0)
   for(JsonPairConst pair:other["binding"]["pins"].as<JsonObjectConst>())if(pair.value().as<int>()==pin){error="LED data GPIO conflicts with another peripheral";break;}
  if(!error.empty())break;
  }
  if(!error.empty())break;
 }
 if(error.empty()){
  LedArrays::reset();devices_=std::move(updated);
  for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(LedArrays::matches(n)){
   runtime_.setPeripheralBinding(n["peripheral"]["id"]|"",n["binding"]);
   {JsonDocument args;args.set(n["binding"]["defaults"]);args["action"]="strip";args["configured"]=true;LedArrays::action(n,args.as<JsonVariantConst>(),error);}
  }
  arrayHelpers_=appliedHelpers;
 }
 if(!error.empty()){peripheralError_=error;arrayHelpers_=appliedHelpers;}
 xSemaphoreGive(mutex_);
}

void LogicDevice::configureStatusLed(const DeviceSettings& device) {
    const int pin=device.statusLedPin==255?-1:device.statusLedPin;
    bool defined=false;
    for(JsonObjectConst definition:devices_.as<JsonArrayConst>())if(definition["type"]=="hardware.led"){defined=true;break;}
    if((defined || pin<0) && ledBinding_["pin"]==pin && ledBinding_["ledType"]==device.statusLedType &&
       ledBinding_["greenPin"]==device.statusLedGreenPin && ledBinding_["bluePin"]==device.statusLedBluePin)return;
    // Called again from the main loop if a simultaneous web request owns the
    // graph. Rebinding must not block device service or reset the scheduler.
    if(!mutex_ || xSemaphoreTake(mutex_,0)!=pdTRUE)return;
    ledBinding_["kind"]="led";ledBinding_["pin"]=pin;
    ledBinding_["ledType"]=device.statusLedType;
    ledBinding_["greenPin"]=device.statusLedGreenPin;
    ledBinding_["bluePin"]=device.statusLedBluePin;
    // Factory/empty projects may omit the peripheral catalog altogether. The
    // fitted LED still needs a definition for the browser's hardware palette.
    if(!defined && pin>=0){
        JsonDocument filter,catalog;
        filter["hardware.led"]=true;
        if(!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter))){
            if(devices_.isNull())devices_.to<JsonArray>();
            JsonObject definition=devices_.as<JsonArray>().add<JsonObject>();
            definition.set(catalog["hardware.led"]);
            definition["type"]="hardware.led";
            definition["title"]=device.statusLedType=="rgb"?"Built-in RGB LED":"Built-in LED";
            definition["category"]="Hardware";
        }
    }
    for(JsonObject definition:devices_.as<JsonArray>())if(definition["type"]=="hardware.led")definition["binding"].set(ledBinding_);
    runtime_.setLedBinding(ledBinding_.as<JsonObjectConst>());
    xSemaphoreGive(mutex_);
}

bool LogicDevice::begin(const char* program, AppState& state, StatusWriter status, ElmaLogic::Runtime::Action actions, const SettingsBundle& settings) {
    const DeviceSettings& device=settings.device;
    state_=&state;status_=std::move(status);actions_=std::move(actions);mode_="stopped";
    mutex_=xSemaphoreCreateMutex();
    if(!mutex_)return false;
    source_=2166136261u;for(const char* p=program;*p;++p)source_=(source_^uint8_t(*p))*16777619u;
    JsonDocument compiled;
    if(deserializeJson(compiled,program)) {
        state.setLastError("Cannot load compiled Logics: invalid JSON or insufficient memory");
        return false;
    }
    devices_.set(compiled["devices"]);
    {
        JsonDocument filter,pins;filter[settings.ui.gpioBoardSelection]=true;
        if(!deserializeJson(pins,FPSTR(ELMA_RUNTIME_BOARD_PINS),DeserializationOption::Filter(filter)))physicalPins_.set(pins[settings.ui.gpioBoardSelection]);
    }
    if(physicalPins_.isNull())for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(n["type"]=="hardware.gpio")physicalPins_.set(n["binding"]["allowedPins"]);
    for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(n["binding"]["kind"]=="peripheral")for(JsonPairConst pin:n["binding"]["pins"].as<JsonObjectConst>())if(pin.value().is<int>()&&pin.value().as<int>()>=0){
        JsonObject caps=physicalPins_[String(pin.value().as<int>())].as<JsonObject>();
        if(caps.isNull())caps=physicalPins_[String(pin.value().as<int>())].to<JsonObject>();
        caps["input"]=true;caps["output"]=GPIO_IS_VALID_OUTPUT_GPIO(pin.value().as<int>());caps["compiled"]=true;
    }
    {
        bool present=false;for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(n["type"]=="hardware.gpio")present=true;
        if(!present){JsonDocument filter,catalog;filter["hardware.gpio"]=true;
            if(!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter))){
                if(devices_.isNull())devices_.to<JsonArray>();JsonObject gpio=devices_.as<JsonArray>().add<JsonObject>();gpio.set(catalog["hardware.gpio"]);
                gpio["type"]="hardware.gpio";gpio["title"]="GPIO";gpio["category"]="Hardware";gpio["binding"]["kind"]="gpio";gpio["binding"]["maxPwmFrequency"]=20000;gpio["binding"]["pwmAllowed"]=device.statusLedType!="rgb";gpio["binding"]["allowedPins"].set(physicalPins_);
            }
        }
    }

#if APP_ROTARY_HMI
    {
        if(devices_.isNull())devices_.to<JsonArray>();JsonDocument filter,catalog;
        for(const char* key:{"rotated","clockwise","counterclockwise","pressed","longPressed","doublePressed","touchPressed","touchReleased","touchLong","swipe","selected","valueChanged","create","add","submenu","navigate","select","text","icon","gauge","progress","value","brightness","confirm"})filter[String("hardware.hmi.")+key]=true;
        if(!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter)))for(JsonPairConst entry:catalog.as<JsonObjectConst>()){
            bool exists=false;for(JsonObjectConst old:devices_.as<JsonArrayConst>())if(old["type"]==entry.key().c_str())exists=true;
            if(!exists){auto item=devices_.as<JsonArray>().add<JsonObject>();item.set(entry.value());item["type"]=entry.key().c_str();item["title"]=String("Circular Menu ")+String(entry.key().c_str()).substring(13);item["category"]="Circular Menu";}
        }
    }
#endif
    if(Rs485::available()){
        if(devices_.isNull())devices_.to<JsonArray>();
        JsonDocument filter,catalog;for(const char* key:{"read","received","value","status"})filter[String("hardware.modbus.")+key]=true;
        if(!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter)))for(JsonPairConst entry:catalog.as<JsonObjectConst>()){
            bool exists=false;for(JsonObjectConst old:devices_.as<JsonArrayConst>())if(old["type"]==entry.key().c_str())exists=true;
            if(!exists){auto item=devices_.as<JsonArray>().add<JsonObject>();item.set(entry.value());item["type"]=entry.key().c_str();item["title"]=String("Modbus RTU ")+String(entry.key().c_str()).substring(16);item["category"]="RS485 / Modbus";}
        }
    }
    if(CanBus::available()){
        if(devices_.isNull())devices_.to<JsonArray>();
        JsonDocument filter,catalog;for(const char* key:{"configure","send","received","status"})filter[String("hardware.can.")+key]=true;
        if(!deserializeJson(catalog,ELMA_LOGIC_CATALOG,DeserializationOption::Filter(filter)))for(JsonPairConst entry:catalog.as<JsonObjectConst>()){
            bool exists=false;for(JsonObjectConst old:devices_.as<JsonArrayConst>())if(old["type"]==entry.key().c_str())exists=true;
            if(!exists){auto item=devices_.as<JsonArray>().add<JsonObject>();item.set(entry.value());item["type"]=entry.key().c_str();item["title"]=String("CAN ")+String(entry.key().c_str()).substring(13);item["category"]="CAN";}
        }
    }
    if(devices_.overflowed()) {
        devices_.clear();
        state.setLastError("Insufficient memory for Logics device bindings");
        return false;
    }
    // The device owns the editor catalog; the scheduler only needs graph nodes.
    // Keeping both copies exhausts classic ESP32 heap before web registration.
    if(!releaseEditorCatalog(compiled)){state.setLastError("Insufficient memory for Logics graph");return false;}
    configureStatusLed(device);
    configureRuntimePeripherals(settings);
    mode_=compiled["mode"]|"playing";
    if(mode_!="playing"&&mode_!="paused"&&mode_!="stopped")mode_="stopped";
    {
    JsonDocument data;
    if(loadLogicRecord(data)) {
        if(data["source"]==source_) {
#ifdef APP_LEGACY_OTA_FIT
            // Compatibility builds retain the compiled graph; only saved control modes are restored.
            for(JsonObject group:compiled["groups"].as<JsonArray>())for(JsonObjectConst savedGroup:data["graph"]["groups"].as<JsonArrayConst>())if(group["id"]==savedGroup["id"]) {
                const char* mode=savedGroup["mode"]|"playing";
                if(std::string(mode)=="playing"||std::string(mode)=="paused"||std::string(mode)=="stopped")group["mode"]=mode;
            }
            mode_=data["mode"]|"playing";
            if(mode_!="playing"&&mode_!="paused"&&mode_!="stopped")mode_="stopped";
#else
            JsonDocument accepted;std::string message;
            if(ElmaLogic::validateEditable(data["graph"],devices_.as<JsonArrayConst>(),accepted,message)) {
                compiled=std::move(accepted);mode_=data["mode"]|"playing";
                if(mode_!="playing"&&mode_!="paused"&&mode_!="stopped")mode_="stopped";
            }
#endif
        }
    }
    }
    // Keep one graph document: serializing and reparsing several copies here
    // exhausted internal RAM on LCD boards without PSRAM before setup finished.
    loadRecoveryState(compiled);
    std::string error;
    LedArrays::reset();
    if(!compiled["devices"].isNull() && !releaseEditorCatalog(compiled)){state.setLastError("Insufficient memory for saved Logics graph");return false;}
    bool ok=runtime_.begin(std::move(compiled),[this](JsonObjectConst n,JsonVariantConst a,std::string& e){return action(n,a,e);},error);
    if(ok)runtime_.setLedBinding(ledBinding_.as<JsonObjectConst>());
    if(ok&&peripheralsReady_){
        for(JsonObjectConst node:runtime_.nodes())if(!peripheralNodeAvailable(node)){mode_="paused";peripheralError_="A saved automation references a removed peripheral; update its graph";break;}
        JsonDocument profiles,helpers;deserializeJson(profiles,runtimeProfiles_);deserializeJson(helpers,runtimeHelpers_);String resourceError;
        if(!RuntimePeripherals::validateResources(profiles.as<JsonObjectConst>(),helpers.as<JsonObjectConst>(),ledBinding_.as<JsonObjectConst>(),resourceError,RuntimePeripherals::graphPwm(runtime_.nodes()))){mode_="paused";peripheralError_=resourceError.c_str();}
    }
    if(!peripheralsReady_)mode_="paused";
    if (!ok) {state_->setLastError(error.c_str());DebugLog.printf("[logics] %s\n",error.c_str());}
    if(ok && mode_=="paused")runtime_.pause(millis());
    if(ok && recoveryAppliedThisBoot_){String ignored;persist(runtime_.graph(),mode_,ignored);state_->setLastError(recoveryWarning_.c_str());}
    else if(ok && recoveryRetries_)state_->setLastError(recoveryWarning_.c_str());
    return ok;
}

bool LogicDevice::peripheralNodeAvailable(JsonObjectConst node) const {
 if(node["binding"]["kind"]!="peripheral")return true;
 if(!peripheralsReady_)return false;
 for(JsonObjectConst definition:devices_.as<JsonArrayConst>())if(node["type"]==definition["type"]&&node["peripheral"]["id"]==definition["peripheral"]["id"]&&node["peripheral"]["profile"]==definition["peripheral"]["profile"])return true;
 return false;
}

bool LogicDevice::action(JsonObjectConst node, JsonVariantConst args, std::string& error) {
    if(!peripheralNodeAvailable(node)){error="Peripheral was removed or its driver is unavailable; update the Logics graph";return false;}
    markLogicActivity(node["id"]|"",groupForNode(node["id"]|""));
    actionMarkedThisTick_=true;
    activityStableAt_=millis()+kLogicActionStableMs;
    if(String(node["type"]|"").startsWith("hardware.can.")){String problem;bool ok=CanBus::command(args,problem);error=problem.c_str();return ok;}
    if(String(node["type"]|"")=="hardware.modbus.read"){String problem;bool ok=Rs485::command(args,problem);error=problem.c_str();return ok;}
    if(String(node["type"]|"").startsWith("hardware.hmi.")){String problem;bool ok=RoundHmi::command(args,problem);error=problem.c_str();return ok;}
    if(LedArrays::matches(node)){bool ok=LedArrays::action(node,args,error);if(ok)rememberOutput(node,args);return ok;}
 if(PortablePeripherals::output(node)){bool ok=PortablePeripherals::action(node,args,error);if(ok)rememberOutput(node,args);return ok;}
    if (node["binding"]["group"]=="control" && std::string(node["peripheral"]["profile"]|"").find("relay")!=std::string::npos) {
        int gpio=pin(node);std::string command=args["action"]|"";
        if(gpio<0 || (command!="on" && command!="off" && command!="toggle" && command!="set")) {error="Unsupported Logics relay action";return false;}
        bool on=command=="on" || (command=="toggle" && digitalRead(gpio)==HIGH);
        if(command=="toggle")on=!on;
        if(command=="set"){if(!args["value"].is<double>() || (args["value"]!=0 && args["value"]!=1)){error="Relay Set Value accepts 0 or 1";return false;}on=args["value"].as<double>()!=0;}
        pinMode(gpio,OUTPUT);digitalWrite(gpio,on?HIGH:LOW);rememberOutput(node,args);return true;
    }
    if(node["type"]=="hardware.gpio"){bool ok=gpio_.action(node,args,error);if(ok)rememberOutput(node,args);return ok;}
    bool ok=actions_ && actions_(node,args,error);
    if(ok && (node["binding"]["group"]=="audio" || std::string(node["peripheral"]["profile"]|"").find("buzzer")!=std::string::npos))audioOwned_=args["action"]=="play" || (audioOwned_ && args["action"]!="stop");
    if(ok && args["action"]=="play")audioOwner_=node["id"]|"";
    if(ok)rememberOutput(node,args);
    return ok;
}

void LogicDevice::loop(uint32_t now, bool updating, uint32_t minimumPollIntervalMs) {
    if(!mutex_ || xSemaphoreTake(mutex_,0)!=pdTRUE)return;
    struct Unlock {SemaphoreHandle_t m;~Unlock(){xSemaphoreGive(m);}} unlock{mutex_};
    if(shutdown_)return;
    updating_=updating;
    LedArrays::bootWifi((WiFi.getMode()&WIFI_AP)!=0,WiFi.status()==WL_CONNECTED,now);
    LedArrays::tick(now,!updating);
    if (!runtime_.active() || !state_)return;
    if (updating) {runtime_.suspend();polled_=false;return;}
    if(mode_!="playing"||!runtime_.hasRunningNodes())return;
    if (polled_ && uint32_t(now-lastPoll_)<(mode_=="playing"?runtime_.recordingPollInterval(minimumPollIntervalMs):minimumPollIntervalMs))return;
    polled_=true;lastPoll_=now;
    ++executionSnapshots_;
    JsonDocument snapshot;JsonObject root=snapshot.to<JsonObject>();state_->toJson(root);appendSystemMetricsJson(root);
    root["system"]["lastError"]=state_->snapshot().system.lastError;
    if(status_)status_(root);
    RoundHmi::snapshot(root["hmi"].to<JsonObject>());
#if APP_WAVESHARE_AMOLED
    AmoledSensors::snapshot(root["onboardImu"].to<JsonObject>());
#endif
    for(JsonObjectConst n:runtime_.nodes())if(String(n["type"]|"").startsWith("hardware.can.")){CanBus::snapshot(root["can"].to<JsonObject>());break;}
    for(JsonObjectConst n:runtime_.nodes())if(String(n["type"]|"").startsWith("hardware.modbus.")){Rs485::snapshot(root["rs485"].to<JsonObject>(),false);break;}
    for(JsonObjectConst n:runtime_.nodes()) {
        if(!runtime_.nodeRunning(n["id"]|""))continue;
        if(n["type"]=="hardware.gpio" && mode_=="playing")gpio_.sample(n,root["gpio"][n["id"].as<std::string>()].to<JsonObject>());
        if(n["binding"]["kind"]!="peripheral")continue;
        std::string id=n["peripheral"]["id"].as<std::string>();auto target=root["peripherals"][id];
        if(n["binding"]["group"]=="input"&&(n["peripheral"]["profile"]=="rotary-encoder"||(n["binding"]["index"]|0)>=2)){PortablePeripherals::sample(n,root);continue;}
#if !defined(APP_DISABLE_AUDIO)
        if(n["binding"]["group"]=="audioIn"){
            const int status=LedMicrophone::status().load();const bool available=status==1&&LedMicrophone::enabled().load();
            target["available"]=available;target["error"]=status<0;
            if(available)target["value"]=std::max(LedMicrophone::peakLeft().load(),LedMicrophone::peakRight().load())/32768.f;
            continue;
        }
#endif
        if(n["binding"]["group"]=="sensor" && n["peripheral"]["profile"]=="ldr") {
            int gpio=n["binding"]["pins"]["SIG"]|-1;
            target["available"]=gpio>=0;target["error"]=gpio<0;
            if(gpio>=0)target["value"]=analogRead(gpio);
        } else if(n["binding"]["group"]=="sensor" && n["peripheral"]["profile"]=="battery-voltage-divider-220k" && root["battery"]["available"].as<bool>()) {
            target["voltage"].set(root["battery"]["voltage"]);target["percentage"].set(root["battery"]["percentage"]);
        } else if(n["binding"]["group"]=="input" && (std::string(n["peripheral"]["profile"]|"").find("joystick")!=std::string::npos || std::string(n["peripheral"]["profile"]|"").find("potentiometer")!=std::string::npos)) {
            auto pins=n["binding"]["pins"];int x=pins["VRX"]|pins["OUT"]|-1,y=pins["VRY"]|-1,sw=pins["SW"]|-1;
            if(x>=0){target["value"]=analogRead(x);target["x"].set(target["value"]);}
            if(y>=0)target["y"]=analogRead(y);
            if(sw>=0){pinMode(sw,INPUT_PULLUP);target["pressed"]=digitalRead(sw)==LOW;}
        } else if(n["binding"]["group"]=="control" || n["binding"]["group"]=="input") {
            int gpio=pin(n);if(gpio<0)continue;bool active=PortablePeripherals::output(n)?PortablePeripherals::state(gpio):digitalRead(gpio)==HIGH;
            if(n["binding"]["group"]=="input") {
                int i=n["binding"]["index"]|0;auto button=root["input"][i==0?"button1":"button2"];
                if(i<2 && button["configuredIndex"]==i)active=button["active"].as<bool>();
            }
            target["state"]=active;
        }
    }
    actionMarkedThisTick_=false;
    const bool waitingForActionStability=logicActivityMarker.magic==kLogicActivityMagic &&
        logicActivityMarker.node[0]!='\0' && static_cast<int32_t>(now-activityStableAt_)<0;
    if(!waitingForActionStability)markLogicActivity("",{});
    runtime_.tick(now,snapshot.as<JsonVariantConst>());
    if(recoveryRetries_ && mode_=="playing" && runtime_.error().empty() &&
        static_cast<int32_t>(now-recoveryStableAt_)>=0){
        Preferences writer;
        if(writer.begin(kLogicRecoveryNamespace,false)){
            if(writer.remove("retries")){
                recoveryRetries_=0;recoveryStableAt_=0;recoveryWarning_.clear();
                DebugLog.println("[logic-guard] Logics stable for 30 seconds; retry counter cleared");
            }
            writer.end();
        }
    }
    if(!actionMarkedThisTick_&&!waitingForActionStability)clearLogicActivity();
    if(runtime_.error()!=reportedError_) {reportedError_=runtime_.error();if(!reportedError_.empty()){state_->setLastError(reportedError_.c_str());DebugLog.printf("[logics] %s\n",reportedError_.c_str());}}
}

void LogicDevice::enterRecoverySafeMode(const char* warning) {
    if(!mutex_ || xSemaphoreTake(mutex_,pdMS_TO_TICKS(500))!=pdTRUE)return;
    struct Unlock {SemaphoreHandle_t m;~Unlock(){xSemaphoreGive(m);}} unlock{mutex_};
    if(runtime_.nodes().size()==0)return;
    quarantinedGroup_.clear();quarantinedNode_.clear();
    recoveryWarning_=warning&&*warning?warning:"Recovery safe mode stopped Logics after repeated abnormal restarts.";
    recoveryConfirmationRequired_=true;recoveryAppliedThisBoot_=true;
    Preferences preferences;
    if(preferences.begin(kLogicRecoveryNamespace,false)){
        preferences.putBool("active",true);preferences.putString("group","");preferences.putString("node","");
        preferences.putString("warning",recoveryWarning_.c_str());preferences.end();
    }
    stopOwnedOutputs();gpio_.reset();runtime_.restart();mode_="stopped";String ignored;persist(runtime_.graph(),mode_,ignored);
}

void LogicDevice::shuttingDown() {
    if(!mutex_ || xSemaphoreTake(mutex_,pdMS_TO_TICKS(500))!=pdTRUE)return;
    struct Unlock {SemaphoreHandle_t m;~Unlock(){xSemaphoreGive(m);}} unlock{mutex_};
    if(shutdown_)return;
    shutdown_=true;if(mode_=="playing")runtime_.lifecycle("shutting_down");runtime_.suspend();gpio_.reset();
    if(!LedArrays::shutdown())Serial.println("[led] Shutdown frame transmission timed out");
}
bool LogicDevice::prepareForUpdate(){
    if(!mutex_||xSemaphoreTake(mutex_,pdMS_TO_TICKS(1000))!=pdTRUE)return false;
    updating_=true;stopOwnedOutputs();gpio_.reset();runtime_.releaseForUpdate();polled_=false;
    LedArrays::shutdown();
    xSemaphoreGive(mutex_);return true;
}
void LogicDevice::resumeAfterUpdate(){
    if(!mutex_||xSemaphoreTake(mutex_,pdMS_TO_TICKS(1000))!=pdTRUE)return;
    runtime_.restoreAfterUpdate();updating_=false;polled_=false;arrayHelpers_="";
    xSemaphoreGive(mutex_);
}

bool LogicDevice::persist(JsonVariantConst graph,const std::string& mode,String& error) {
    JsonDocument record;record["source"]=source_;record["mode"]=mode;
    ElmaLogic::copyPersistedGraph(graph,record["graph"].to<JsonObject>());
    if(record.overflowed()){error="Insufficient memory to save complete Logics graph; previous save retained";return false;}
    return saveCompactLogicRecord(record,error);
}
void LogicDevice::applyMode(const std::string& mode) {
    if(mode=="stopped"){stopOwnedOutputs();gpio_.reset();}
    if(mode==mode_)return;
    if(mode=="paused")runtime_.pause(millis());
    else if(mode=="stopped") {
        runtime_.restart();
        if(audioOwned_)for(JsonObjectConst n:runtime_.nodes())if(n["id"]==audioOwner_) {
            JsonDocument args;args["action"]="stop";args["all"]=true;std::string error;actions_(n,args.as<JsonVariantConst>(),error);break;
        }
        audioOwned_=false;
    } else if(mode_=="paused")runtime_.resume(millis());
    else runtime_.restart();
    mode_=mode;
}
void LogicDevice::ledSnapshot(JsonObject response) {
    // HTTP reads must not restart the graph or race the LED render task.
    if(!mutex_ || xSemaphoreTake(mutex_,0)!=pdTRUE)return;
    LedArrays::snapshot(response["ledArrays"].to<JsonArray>(),mode_=="playing");
    JsonDocument profiles,helpers;deserializeJson(profiles,runtimeProfiles_);deserializeJson(helpers,runtimeHelpers_);
    RuntimePeripherals::capabilities(response["peripheralCapabilities"].to<JsonObject>(),false,profiles.as<JsonObjectConst>(),helpers.as<JsonObjectConst>(),ledBinding_.as<JsonObjectConst>(),RuntimePeripherals::graphPwm(runtime_.nodes()));
    response["peripheralCapabilities"]["error"]=peripheralError_;
    JsonObject capabilities=response["ledCapabilities"].to<JsonObject>();
    JsonArray effects=capabilities["effects"].to<JsonArray>();
    for(int i=0;i<16;i++)if(LedEffects::enabled(i))effects.add(LedEffects::names[i]);
    JsonObject limits=capabilities["limits"].to<JsonObject>();
    for(JsonObjectConst n:devices_.as<JsonArrayConst>())if(LedArrays::matches(n)){
        String key="control:"+String(n["binding"]["index"]|0);
        limits[key]=n["binding"]["maxCount"]|256;
    }
    xSemaphoreGive(mutex_);
}
void LogicDevice::snapshot(JsonDocument& response,bool graph) {
    if(!mutex_ || xSemaphoreTake(mutex_,pdMS_TO_TICKS(500))!=pdTRUE){response["error"]="Logics busy";return;}
    response["mode"]=mode_;response["updating"]=updating_;
    if(mode_=="playing")runtime_.telemetry(response["live"].to<JsonObject>());else response["live"]["error"]=runtime_.error();
    if(!peripheralError_.empty())response["live"]["error"]=peripheralError_;
    response["requestDeduplication"]=true;
    response["peripheralRevision"]=peripheralRevision_;
    response["execution"]["running"]=mode_=="playing"&&runtime_.hasRunningNodes();
    response["execution"]["ownedOutputs"]=outputOwners_.size();response["execution"]["snapshots"]=executionSnapshots_;
    response["groups"].set(runtime_.graph()["groups"]);
    bool hasPlots=false;for(JsonObjectConst node:runtime_.graph()["nodes"].as<JsonArrayConst>())if(node["type"]=="mainboard.plot"){hasPlots=true;break;}response["hasPlots"]=hasPlots;
    response["ledBinding"].set(ledBinding_);
    response["onboardImu"]=bool(APP_WAVESHARE_AMOLED);
#ifdef APP_DISABLE_AUDIO
    response["audioEnabled"]=false;
#else
    response["audioEnabled"]=true;
#endif
    if(graph){response["graph"].set(runtime_.graph());response["graph"]["devices"].set(devices_);}
    if(recoveryConfirmationRequired_ || recoveryRetries_){response["recovery"]["confirmationRequired"]=recoveryConfirmationRequired_;response["recovery"]["retryAttempt"]=recoveryRetries_;response["recovery"]["retryLimit"]=kLogicMaxAutoRetries;response["recovery"]["groupId"]=quarantinedGroup_;response["recovery"]["nodeId"]=quarantinedNode_;response["recovery"]["warning"]=recoveryWarning_;}
    xSemaphoreGive(mutex_);
}
void LogicDevice::printDiagnostics() {
    if(!mutex_||xSemaphoreTake(mutex_,pdMS_TO_TICKS(20))!=pdTRUE){DebugLog.println("[logics-state] busy");return;}
    DebugLog.printf("[logics-state] mode=%s running=%u snapshots=%u owned=%u retries=%u confirmation=%u error=%s\n",mode_.c_str(),unsigned(mode_=="playing"&&runtime_.hasRunningNodes()),unsigned(executionSnapshots_),unsigned(outputOwners_.size()),unsigned(recoveryRetries_),unsigned(recoveryConfirmationRequired_),runtime_.error().c_str());
    for(JsonObjectConst group:runtime_.graph()["groups"].as<JsonArrayConst>())DebugLog.printf("[logics-group] id=%s mode=%s\n",group["id"]|"",group["mode"]|"playing");
    xSemaphoreGive(mutex_);
}
bool LogicDevice::request(JsonVariantConst command,JsonDocument& response,String& error) {
    if(!mutex_ || xSemaphoreTake(mutex_,pdMS_TO_TICKS(500))!=pdTRUE){error="Logics busy";return false;}
    struct Unlock {SemaphoreHandle_t m;~Unlock(){xSemaphoreGive(m);}} unlock{mutex_};
    if(updating_){error="Wait for firmware transfer to finish";return false;}
    const auto requestState=requestGuard_.check(command);
    if(requestState==LogicRequestGuard::Invalid||requestState==LogicRequestGuard::Conflict){error="Invalid or reused Logics request sequence";return false;}
    if(requestState==LogicRequestGuard::Replayed){response["mode"]=mode_;response["groups"].set(runtime_.graph()["groups"]);response["saved"]=true;response["replayed"]=true;return true;}
    bool saved=true;
    std::string mode=command["mode"]|mode_.c_str();
    if(mode!="playing"&&mode!="paused"&&mode!="stopped"){error="Invalid Logics control state";return false;}
    if(command["graph"].isNull()&&(!command["test"].isNull()||(mode=="playing"&&mode_!="playing")||command["group"]["mode"]=="playing"))for(JsonObjectConst node:runtime_.nodes())if(!peripheralNodeAvailable(node)){error="A Logics peripheral was removed; update the graph before resuming";return false;}
    if(!command["test"].isNull()) {
        const char* nodeId=command["test"]["nodeId"]|"";const char* action=command["test"]["action"]|"";
        std::string message;if(!runtime_.testAction(nodeId,action,message)){error=message.c_str();return false;}
        response["tested"]=action;response["nodeId"]=nodeId;runtime_.telemetry(response["live"].to<JsonObject>());
    } else if(!command["group"].isNull()) {
        const char* id=command["group"]["id"]|"";const char* groupMode=command["group"]["mode"]|"";
        if(std::string(groupMode)!="playing"&&std::string(groupMode)!="paused"&&std::string(groupMode)!="stopped"){error="Invalid group control state";return false;}
        if(recoveryConfirmationRequired_&&std::string(groupMode)=="playing"&&(quarantinedGroup_.empty()||quarantinedGroup_==id)&&!(command["confirmUnsafeRestart"]|false)){error=(std::string("RECOVERY_CONFIRMATION_REQUIRED: ")+recoveryWarning_+" Confirm to retry this automation.").c_str();return false;}
        if(recoveryConfirmationRequired_&&std::string(groupMode)=="playing"&&(quarantinedGroup_.empty()||quarantinedGroup_==id))clearRecoveryState();
        runtime_.releaseEvaluationCache();
        // Stop releases producers/caches first; persistence must never keep an
        // effect, output or recording alive merely because RAM is tight.
        if(std::string(groupMode)=="stopped"){
            if(!runtime_.controlGroup(id,"stopped",millis())){error="Group not found; save the canvas first";return false;}
            stopOwnedOutputs(id);
        }
        JsonDocument updated;
        ElmaLogic::copyPersistedGraph(runtime_.graph(),updated.to<JsonObject>());
        if(updated.overflowed()){error="Insufficient memory to update automation state; try again";return false;}
        bool found=false;
        for(JsonObject group:updated["groups"].as<JsonArray>())if(group["id"]==id){group["mode"]=groupMode;found=true;}
        if(!found){error="Group not found; save the canvas first";return false;}
        const bool resumeRuntime=std::string(groupMode)=="playing"&&mode_!="playing";
        if(resumeRuntime) {
            // A group Start must resume the scheduler without starting other groups.
            for(JsonObject group:updated["groups"].as<JsonArray>())if(group["id"]!=id)group["mode"]="stopped";
        }
        saved=persist(updated.as<JsonVariantConst>(),resumeRuntime?"playing":mode_,error);
        if(resumeRuntime) {
            applyMode("playing");
            for(JsonObjectConst group:updated["groups"].as<JsonArrayConst>())if(group["id"]!=id){runtime_.controlGroup(group["id"]|"","stopped",millis());stopOwnedOutputs(group["id"]|"");}
            polled_=false;
        }
        runtime_.controlGroup(id,groupMode,millis());
        if(std::string(groupMode)=="stopped")stopOwnedOutputs(id);
    } else if(!command["graph"].isNull()) {
#ifdef APP_LEGACY_OTA_FIT
        error="Legacy OTA compatibility runs the compiled graph. Recompile to edit, or migrate to the larger OTA layout for live graph editing.";return false;
#else
        runtime_.releaseEvaluationCache();
        JsonDocument accepted;std::string message;
        if(!ElmaLogic::validateEditable(command["graph"],devices_.as<JsonArrayConst>(),accepted,message)){error=message.c_str();return false;}
        {JsonDocument profiles,helpers;deserializeJson(profiles,runtimeProfiles_);deserializeJson(helpers,runtimeHelpers_);
         if(!RuntimePeripherals::validateResources(profiles.as<JsonObjectConst>(),helpers.as<JsonObjectConst>(),ledBinding_.as<JsonObjectConst>(),error,RuntimePeripherals::graphPwm(accepted["nodes"])))return false;}
        if(!persist(accepted.as<JsonVariantConst>(),mode,error))return false;
        if(audioOwned_)for(JsonObjectConst n:runtime_.nodes())if(n["id"]==audioOwner_){JsonDocument stop;stop["action"]="stop";stop["all"]=true;std::string ignored;actions_(n,stop.as<JsonVariantConst>(),ignored);break;}
        audioOwned_=false;
        if(!releaseEditorCatalog(accepted)){error="Insufficient memory for Logics graph";return false;}
        stopOwnedOutputs();gpio_.reset();
        LedArrays::reset();
        arrayHelpers_="";
        if(!runtime_.begin(std::move(accepted),[this](JsonObjectConst n,JsonVariantConst a,std::string& e){return action(n,a,e);},message)){error=message.c_str();return false;}
        mode_="stopped";applyMode(mode);polled_=false;
        if(runtime_.nodes().size()==0 && (recoveryConfirmationRequired_ || recoveryRetries_))clearRecoveryState();
#endif
    } else if(mode!=mode_) {
        if(recoveryConfirmationRequired_&&mode=="playing"&&quarantinedGroup_.empty()&&!(command["confirmUnsafeRestart"]|false)){error=(std::string("RECOVERY_CONFIRMATION_REQUIRED: ")+recoveryWarning_+" Confirm to retry Logics.").c_str();return false;}
        if(recoveryConfirmationRequired_&&mode=="playing"&&quarantinedGroup_.empty())clearRecoveryState();
        runtime_.releaseEvaluationCache();
        if(mode=="stopped")applyMode(mode);
        saved=persist(runtime_.graph(),mode,error);
        applyMode(mode);
    }
    response["mode"]=mode_;response["groups"].set(runtime_.graph()["groups"]);response["saved"]=saved;
    if(!saved){response["warning"]=String("Control applied for this session; reboot persistence failed. ")+error;error="";}
    else requestGuard_.remember(command);
    return true;
}
