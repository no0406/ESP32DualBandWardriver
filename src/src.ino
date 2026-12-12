#include "RuntimeTiming.h"
#include "BenchDiagnostics.h"
#include "configs.h"
#include "BatteryInterface.h"
#include "BleFixTrial.h"
#include "Buffer.h"
#include "settings.h"
#include "display.h"
#include <freertos/timers.h>
#include "GpsInterface.h"
#include "SDInterface.h"
#include "Switches.h"
#include "WiFiOps.h"
#include "utils.h"
#include "ui.h"
#include "logger.h"
#include "freertos/semphr.h"
#ifdef HAS_T_DONGLE_LED
  #include <APA102.h>
#endif

Buffer buffer;
Settings settings;
GpsInterface gps;
BatteryInterface battery;
WiFiOps wifi_ops;
Utils utils;
UI ui_obj;
bool g_force_display_redraw = false;
SPIClass sharedSPI(SPI);

#ifdef HAS_T_DONGLE_LED
APA102<T_DONGLE_LED_DATA_PIN, T_DONGLE_LED_CLOCK_PIN> t_dongle_led;

void restoreTDongleSpi() {
  // APA102 bit-banging changes the shared pins to GPIO outputs. Fully restart
  // the hardware SPI peripheral so TFT and SD traffic owns GPIO2/GPIO6 again.
  sharedSPI.end();
  sharedSPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI);
}

void writeTDongleLed(bool scanning) {
  const uint8_t brightness = scanning ? 10 : 0;
  t_dongle_led.startFrame();
  t_dongle_led.sendColor(0, 0, scanning ? 255 : 0, brightness);
  t_dongle_led.endFrame(1);

  // APA102 has no chip-select, so normal TFT/SD traffic can alter its state.
  // Reassert it last, then immediately return the shared pins to hardware SPI.
  restoreTDongleSpi();
}
#endif

Display display = Display(&sharedSPI, TFT_CS, TFT_DC, TFT_RST);
SDInterface sd_obj = SDInterface(&sharedSPI, SD_CS);

Switches u_btn = Switches(U_BTN, 1000, U_PULL);
Switches d_btn = Switches(D_BTN, 1000, D_PULL);
Switches c_btn = Switches(C_BTN, 1000, C_PULL);

// Boot menu: UP/DOWN to move, SELECT to choose.
// Falls back to BOOT_MODE_DEFAULT after BOOT_MENU_TIMEOUT,
// unless any button is pressed first, which stops the countdown.
uint8_t runBootMenu() {
  const char* options[] = {"1. Start WDR now", "2. Join saved WiFi", "3. Start AP (60s)", "4. Charge only"};
  const uint16_t option_colors[] = {ST77XX_GREEN, YELLOW, CYAN, ST77XX_MAGENTA};
  const uint8_t option_count = sizeof(options) / sizeof(options[0]);
  const uint8_t option_y = 16;
  const uint8_t option_spacing = 12;

  uint8_t selected = BOOT_MODE_DEFAULT;
  int last_secs = -1;
  bool redraw = true;
  bool countdown_active = true;
  uint32_t start = millis();

  display.clearScreen();
  display.tft->setRotation(3);
  display.tft->setTextSize(1);
  display.tft->setTextWrap(false);

  display.tft->setTextColor(ST77XX_WHITE, ST77XX_BLACK);
  display.tft->setCursor(0, 0);
  display.tft->print("== Boot Menu :) ==");
  display.tft->setCursor(0, TFT_HEIGHT - SMALL_CHAR_HEIGHT);
  display.tft->print("UP/DN:Move SEL:Choose");

  Logger::log(STD_MSG, "Showing boot menu...");

  while (true) {
    uint32_t elapsed = millis() - start;

    if ((countdown_active) && (elapsed >= BOOT_MENU_TIMEOUT)) {
      Logger::log(STD_MSG, "Boot menu timed out. Using default option.");
      selected = BOOT_MODE_DEFAULT;
      break;
    }

    if (u_btn.justPressed()) {
      selected = (selected == 0) ? option_count - 1 : selected - 1;
      redraw = true;
    }

    if (d_btn.justPressed()) {
      selected = (selected + 1) % option_count;
      redraw = true;
    }

    if (c_btn.justPressed())
      break;

    // Any input stops the countdown
    if ((redraw) && (countdown_active) && (last_secs != -1)) {
      countdown_active = false;
      display.tft->fillRect(TFT_WIDTH - 18, 0, 18, SMALL_CHAR_HEIGHT, ST77XX_BLACK);
      Logger::log(STD_MSG, "Boot menu countdown stopped.");
    }

    if (redraw) {
      redraw = false;
      for (uint8_t i = 0; i < option_count; i++) {
        int y = option_y + i * option_spacing;
        display.tft->fillRect(0, y, TFT_WIDTH, SMALL_CHAR_HEIGHT, ST77XX_BLACK);
        display.tft->setCursor(0, y);
        if (i == selected) {
          display.tft->setTextColor(ST77XX_BLACK, option_colors[i]);
          display.tft->print("> ");
        }
        else {
          display.tft->setTextColor(option_colors[i], ST77XX_BLACK);
          display.tft->print("  ");
        }
        display.tft->print(options[i]);
      }
    }

    int secs = (BOOT_MENU_TIMEOUT - elapsed + 999) / 1000;
    if ((countdown_active) && (secs != last_secs)) {
      last_secs = secs;
      String secs_str = String(secs) + "s";
      display.tft->fillRect(TFT_WIDTH - 18, 0, 18, SMALL_CHAR_HEIGHT, ST77XX_BLACK);
      display.tft->setTextColor(ST77XX_WHITE, ST77XX_BLACK);
      display.tft->setCursor(TFT_WIDTH - secs_str.length() * 6, 0);
      display.tft->print(secs_str);
    }

    gps.main(); // keep reading the GPS while the menu waits

    delay(20);
  }

  display.tft->setTextColor(ST77XX_WHITE, ST77XX_BLACK);
  display.clearScreen();

  Logger::log(STD_MSG, "Boot option selected: " + String(options[selected]));

  return selected;
}

// Charge only: WiFi/BLE are never started, so nothing scans or logs.
// Screen stays on, dimmed to CHARGE_SCREEN_BRIGHTNESS so status is always
// visible. SELECT reboots back to the boot menu.
void runChargeMode() {
  uint32_t last_update = 0;

  Logger::log(STD_MSG, "Charge only mode. Radios off.");

  // PWM the backlight; nothing else touches TFT_BL until the reboot
  analogWrite(TFT_BL, (ON == HIGH) ? CHARGE_SCREEN_BRIGHTNESS : 255 - CHARGE_SCREEN_BRIGHTNESS);

  display.clearScreen();
  display.tft->setTextColor(ST77XX_WHITE, ST77XX_BLACK);
  display.tft->setCursor(0, 0);
  display.tft->print("Charge only - radios off");
  display.tft->setCursor(0, TFT_HEIGHT - SMALL_CHAR_HEIGHT);
  display.tft->print("SEL:Reboot to menu");

  while (true) {
    uint32_t now = millis();

    if (c_btn.justPressed()) {
      Logger::log(STD_MSG, "Leaving charge mode. Rebooting...");
      delay(100);
      ESP.restart();
    }

    if ((last_update == 0) || (now - last_update >= 3000)) {
      last_update = now;
      int8_t pct = battery.getBatteryLevel();
      String level = battery.i2c_supported ? String(pct) + "%" : String("n/a");
      float volts = battery.getBatteryVoltage();
      String volt_str = (volts > 0) ? String(volts, 2) + "V" : String("--V");

      // Green only when basically full, red when low
      uint16_t pct_color = !battery.i2c_supported ? ST77XX_WHITE
                         : (pct > 95) ? ST77XX_GREEN
                         : (pct > 20) ? YELLOW
                         : RED;
      // Green once the cell reaches charge-complete voltage
      uint16_t volt_color = (volts <= 0) ? ST77XX_WHITE
                          : (volts > 4.15) ? ST77XX_GREEN
                          : YELLOW;

      display.tft->fillRect(0, 14, TFT_WIDTH, 50, ST77XX_BLACK);
      display.tft->setTextSize(2);
      display.tft->setTextColor(pct_color, ST77XX_BLACK);
      display.tft->setCursor(0, 14);
      display.tft->print("BAT " + level);
      display.tft->setTextColor(volt_color, ST77XX_BLACK);
      display.tft->setCursor(0, 34);
      display.tft->print(volt_str);
      display.tft->setTextSize(1);
      display.tft->setTextColor(ST77XX_WHITE, ST77XX_BLACK);

      if (volts > 0) {
        float rate = battery.getChargeRate();
        display.tft->setCursor(0, 56);
        display.tft->print("Rate " + String(rate > 0 ? "+" : "") + String(rate, 1) + "%/hr");
      }

      Logger::log(STD_MSG, "Charge: " + level + " " + volt_str);
    }

    gps.main(); // the GPS keeps working towards a fix while charging

    delay(20);
  }
}

static void sampleWardriveButtons(TimerHandle_t) {
  u_btn.sample();
  d_btn.sample();
  c_btn.sample();
}

void setup() {
  Serial.begin(115200);

#if defined(C5_WARDRIVER) && !defined(C5_BENCH_MODE)
  Serial.println("C5 Wardriver normal application");
#endif

  // Do SPI stuff first
  sharedSPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI);

  // Give SPI some time I guess
  delay(100);

  // Init the display before SD
  display.begin();

  // Give SD some time
  delay(100);

  // Show us IDF information
  Logger::log(STD_MSG, "ESP-IDF version is: " + String(esp_get_idf_version()));

  #ifdef HAS_ACTIVITY_LED
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
  #endif

  // Load settings
#ifdef C5_BENCH_MODE
  Bench::begin();
#endif
  if (!settings.begin()) {
    Serial.println("SETTINGS HALTED: unable to load supported settings; SPIFFS left intact");
    display.tft->println("Settings unavailable");
    display.tft->println("SPIFFS preserved");
    while (true) { delay(1000); }
  }
  Logger::log(GUD_MSG, "Current settings format supported");

  if (!buffer.ensureAllocated())
    Logger::log(WARN_MSG, "Insufficient memory for log buffers");

  // Init SD Card
  if(!sd_obj.initSD())
    Logger::log(WARN_MSG, "SD Card NOT Supported");

  // Check for firmware updates now
  Logger::log(STD_MSG, "Checking for firmware updates...");
#ifndef C5_BENCH_MODE
  sd_obj.runUpdate();
#endif

  // Enable SD debug logging if setting is on
  Logger::enableSDLog(settings.loadSetting<bool>(DEBUG_LOG_NAME));

  // Init battery
  battery.RunSetup();
  battery.battery_level = battery.getBatteryLevel();

  ui_obj.begin();

  // Start the GPS before the boot menu so it works towards a fix during the
  // menu, charge mode and the WiFi/AP window. This board's console is the CH343
  // on UART0 and the GPS uses GPIO13/14, so the console is not affected.
  gps.begin();

  uint8_t boot_mode = runBootMenu();

  if (boot_mode == BOOT_MODE_CHARGE)
    runChargeMode(); // never returns

  // Init wifi and bluetooth (the GPS is already running, see above)
  const bool wifiPrepared = wifi_ops.begin(boot_mode);

  // Capture taps even when the foreground loop is busy with radio or SD I/O.
  static StaticTimer_t buttonTimerStorage;
  TimerHandle_t buttonTimer = xTimerCreateStatic("buttons", pdMS_TO_TICKS(10), pdTRUE,
                                                 nullptr, sampleWardriveButtons, &buttonTimerStorage);
  u_btn.primeSample();
  d_btn.primeSample();
  c_btn.primeSample();
  if (buttonTimer) {
    Switches::setCapture(true);
    if (xTimerStart(buttonTimer, portMAX_DELAY) != pdPASS) Switches::setCapture(false);
  }

  BleFixTrial::begin(wifi_ops.run_mode == CORE_MODE && sd_obj.supported);

  gps.main();
  BleFixTrial::observeFix(gps.getFixStatus(), gps.getNumSats());
  BleFixTrial::service();
  if (wifiPrepared && wifi_ops.finishStartup())
    Logger::log(GUD_MSG, "Initialization complete!");
  else
    Logger::log(WARN_MSG, "Collection initialization pending or failed; see mode status");
  Logger::log(STD_MSG, "Free heap: " + String(ESP.getFreeHeap()) + " bytes");

  #ifdef HAS_T_DONGLE_LED
    // Latch idle/off once, then immediately return GPIO2/GPIO6 to SPI.
    writeTDongleLed(false);
  #endif
}

static void writeCoreBatch(void* completion) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    buffer.service();
    xSemaphoreGive(static_cast<SemaphoreHandle_t>(completion));
  }
}

static void serviceBufferedLogs(bool core) {
  static TaskHandle_t writer = nullptr;
  if (!core && writer) {
    vTaskDelete(writer);
    writer = nullptr;
  }
  if (!core || !buffer.reliableIoDue()) {
    buffer.service();
    return;
  }
  static StaticSemaphore_t storage;
  static SemaphoreHandle_t finished = xSemaphoreCreateBinaryStatic(&storage);
  if (!writer && xTaskCreate(writeCoreBatch, "coreSD", 5120, finished, 1, &writer) != pdPASS) {
    buffer.service();
    return;
  }
  // Only the writer touches the buffer or SPI until this completion is taken.
  xTaskNotifyGive(writer);
  while (xSemaphoreTake(finished, 1) != pdTRUE)
    wifi_ops.serviceCoreRepliesDuringWrite();
#ifdef C5_BENCH_MODE
  static UBaseType_t previousFree = UINT32_MAX;
  const UBaseType_t freeStack = uxTaskGetStackHighWaterMark(writer);
  if (freeStack < previousFree) {
    previousFree = freeStack;
    Serial.printf("BENCH Core SD worker minimum free stack=%u\n", unsigned(freeStack));
  }
#endif
}

void loop() {
  // Take current time of this loop for functions
  uint32_t currentTime = millis();

  const bool measureCore = wifi_ops.run_mode == CORE_MODE;
  if (measureCore) RuntimeTiming::report(currentTime);
  RuntimeTiming::Scope loopTiming(RuntimeTiming::Loop, measureCore);

  // Refresh all functions
  { RuntimeTiming::Scope timing(RuntimeTiming::Wifi, measureCore); wifi_ops.main(currentTime, ui_obj.stat_display_mode == SD_FILES); }
  { RuntimeTiming::Scope timing(RuntimeTiming::Settings, measureCore); settings.main(currentTime); }
  { RuntimeTiming::Scope timing(RuntimeTiming::Battery, measureCore); battery.main(currentTime); }
  { RuntimeTiming::Scope timing(RuntimeTiming::Gps, measureCore); gps.main(); }
  BleFixTrial::observeFix(gps.getFixStatus(), gps.getNumSats());
  BleFixTrial::service();
  { RuntimeTiming::Scope timing(RuntimeTiming::Sd, measureCore); sd_obj.main(); }
  { RuntimeTiming::Scope timing(RuntimeTiming::Buffer, measureCore); serviceBufferedLogs(wifi_ops.run_mode == CORE_MODE); }
  // Report lines the SD buffer had to drop (counted in Buffer::add)
  if (const uint32_t dropped = buffer.takeDropped())
    Logger::log(WARN_MSG, "[BUF] Buffer full, dropped " + String(dropped) + " entries");
  { RuntimeTiming::Scope timing(RuntimeTiming::Ui, measureCore); ui_obj.main(currentTime); }
  { RuntimeTiming::Scope timing(RuntimeTiming::Bench, measureCore); Bench::poll(currentTime); }

  // Solo or Core modes
  if ((gps.getFixStatus()) && (sd_obj.supported) && (ui_obj.stat_display_mode != SD_FILES))
    wifi_ops.setCurrentScanMode(WIFI_WARDRIVING);
  // Nodes
  else if ((wifi_ops.run_mode == NODE_MODE) && (wifi_ops.getNodeReady())) {
    wifi_ops.setCurrentScanMode(WIFI_WARDRIVING);
    #ifdef HAS_ACTIVITY_LED
      digitalWrite(LED_PIN, HIGH);
    #endif
  }
  else {
    wifi_ops.setCurrentScanMode(WIFI_STANDBY);
    if (wifi_ops.run_mode == NODE_MODE) {
      #ifdef HAS_ACTIVITY_LED
        digitalWrite(LED_PIN, LOW);
      #endif
    }
  }

  #ifdef HAS_T_DONGLE_LED
    // TFT and SD traffic can also clock the chip-select-less APA102. Reassert
    // its intended state last; writeTDongleLed() immediately restores SPI.
    writeTDongleLed(wifi_ops.getCurrentScanMode() == WIFI_WARDRIVING);
  #endif
}
