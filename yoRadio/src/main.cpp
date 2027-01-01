#include "Arduino.h"
#include "core/options.h"
#include "core/config.h"
#include "pluginsManager/pluginsManager.h"
#include "core/telnet.h"
#include "core/player.h"
#include "core/display.h"
#include "core/network.h"
#include "core/netserver.h"
#include "core/controls.h"
//#include "core/mqtt.h"
#include "core/optionschecker.h"
#include "core/timekeeper.h"
#include <nvs.h>
#include <Preferences.h>
#include "core/storage.h"
#include "core/commandhandler.h"
#include "core/diagnostics.h"
#ifdef USE_SD
#include "core/sdmanager.h"
#endif

#if USE_OTA
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
#include <NetworkUdp.h>
#else
#include <WiFiUdp.h>
#endif
#include <ArduinoOTA.h>
#endif

#if DSP_HSPI || TS_HSPI || VS_HSPI
SPIClass  SPI2(HSPI);
#endif

extern __attribute__((weak)) void yoradio_on_setup();

#if USE_OTA
void setupOTA(){
  if(strlen(config.store.mdnsname)>0)
    ArduinoOTA.setHostname(config.store.mdnsname);
#ifdef OTA_PASS
  ArduinoOTA.setPassword(OTA_PASS);
#endif
  ArduinoOTA
    .onStart([]() {
      player.sendCommand({PR_STOP, 0});
      display.putRequest(NEWMODE, UPDATING);
      telnet.printf("Start OTA updating %s\n", ArduinoOTA.getCommand() == U_FLASH?"firmware":"filesystem");
    })
    .onEnd([]() {
      telnet.printf("\nEnd OTA update, Rebooting...\n");
      ESP.restart();
    })
    .onProgress([](unsigned int progress, unsigned int total) {
      unsigned int percent = total ? (progress * 100U / total) : 0;
      if(percent > 100) percent = 100;
      telnet.printf("Progress OTA: %u%%\r", percent);
      display.putRequest(UPDATEPROGRESS, (int)percent);
    })
    .onError([](ota_error_t error) {
      telnet.printf("Error[%u]: ", error);
      if (error == OTA_AUTH_ERROR) {
        telnet.printf("Auth Failed\n");
      } else if (error == OTA_BEGIN_ERROR) {
        telnet.printf("Begin Failed\n");
      } else if (error == OTA_CONNECT_ERROR) {
        telnet.printf("Connect Failed\n");
      } else if (error == OTA_RECEIVE_ERROR) {
        telnet.printf("Receive Failed\n");
      } else if (error == OTA_END_ERROR) {
        telnet.printf("End Failed\n");
      }
    });
  ArduinoOTA.begin();
}
#endif

static void wifiNvsFix() {
  Preferences pr;
  if (!pr.begin("yoradio", false)) return;
  if (pr.getUInt("corever", 0) != (uint32_t)ESP_ARDUINO_VERSION) {
    nvs_handle_t h;
    if (nvs_open("nvs.net80211", NVS_READWRITE, &h) == ESP_OK) {
      nvs_erase_all(h);
      nvs_commit(h);
      nvs_close(h);
    }
    pr.putUInt("corever", (uint32_t)ESP_ARDUINO_VERSION);
    Serial.println("##[BOOT]#\tWiFi NVS reset (core changed)");
  }
  pr.end();
}

void setup() {
  Serial.begin(115200);
  wifiNvsFix();
  storageInit();
  diagRegisterTask("loopTask");
  cmd.init();
  if(REAL_LEDBUILTIN!=255) pinMode(REAL_LEDBUILTIN, OUTPUT);
  if (yoradio_on_setup) yoradio_on_setup();
  pm.on_setup();
  config.init();
  display.init();
  player.init();
  network.begin();
  if (network.status != CONNECTED && network.status!=SDREADY) {
    netserver.begin();
    initControls();
    display.putRequest(DSP_START);
    while(!display.ready()) delay(10);
    enableLoopWDT();
    pm.on_end_setup();
    return;
  }
  if(SDC_CS!=255) {
    display.putRequest(WAITFORSD, 0);
    Serial.print("##[BOOT]#\tSD search\t");
  }
  config.initPlaylistMode();
  netserver.begin();
  telnet.begin();
  initControls();
  display.putRequest(DSP_START);
  while(!display.ready()) delay(10);
  #if USE_OTA
    setupOTA();
  #endif
  if (config.getMode()==PM_SDCARD) player.initHeaders(config.station.url);
  player.lockOutput=false;
  if (config.store.smartstart == 1) {
    player.sendCommand({PR_PLAY, config.lastStation()});
  }
#ifdef USE_SD
  sdman.startAutoDetect();
#endif
  enableLoopWDT();
  pm.on_end_setup();
}

void loop() {
#ifdef HEAPDBG
  static uint32_t heapTs = 0;
  if (millis() - heapTs >= 2000) {
    heapTs = millis();
    Serial.printf("[HEAP DEBUG]Free=%u - Maxblock=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  }
#endif
  timekeeper.loop1();
  network.loop();
  telnet.loop();
  cmd.loop();
  if (network.status == CONNECTED || network.status == SDREADY || network.status == FAILED) {
    player.loop();
  }
  if (network.status == CONNECTED) {
#if USE_OTA
    ArduinoOTA.handle();
#endif
  }
  loopControls();
  #ifdef NETSERVER_LOOP1
  netserver.loop();
  #endif
}

#include "core/audiohandlers.h"
