#include <Arduino.h>

#include <Adafruit_BMP280.h>
#include <ArduinoJson.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <RTClib.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <memory>
#include <sys/time.h>

#include "Pins.h"
#include "radar/BasicWidgets.h"
#include "radar/DashboardPolicy.h"
#include "radar/Graphics.h"
#include "radar/Scheduler.h"
#include "radar/ScreenWidgets.h"

using namespace radar;

// ---- Data types ----
// OpenRadar's own data types. These types describe app settings and data,
// unlike library types such as String, Preferences, and WebServer.

// A struct groups related data into a type. Its members are public by default.
// Holds settings saved in flash and used by the dashboard and network task.
struct LegacySettings
{
  String ssid, password, message, weatherCA, quakeCA, alertURL, alertCA;
  float latitude = 0, longitude = 0;
  bool panel = false, automatic = true, location = false, buzzer = false;
  uint8_t day = 64, night = 8, nightStart = 22, nightEnd = 6;
  uint8_t theme = 0;
  int offset = 0;
};

// Stores the latest value returned by a network data feed.
struct Feed
{
  // Constructors run when a Feed object is created. The initializer list
  // after ':' initializes each member from the supplied argument.
  Feed() = default;
  Feed(bool v, uint32_t r, float f, int c) : valid(v), received(r), value(f), count(c) {}
  bool valid = false;
  uint32_t received = 0;
  float value = 0;
  int count = 0;
};

// Stores one alert and the times used to decide whether it is still current.
struct Alert
{
  bool valid = false;
  bool active = false;
  uint32_t received = 0;
  uint32_t expires = 0;
  char id[48] = {}, title[80] = {};
};

// Holds values shared between the display loop and the network task.
struct Shared
{
  Feed weather, quakes;
  uint8_t clockWeather = 0;
  Alert alert;
  float temperature = NAN, humidity = NAN, pressure = NAN, lux = NAN;
  bool rtc = false, connected = false;
  uint8_t brightness = 0;
  uint32_t requestedEpoch = 0;
  bool panelReady = false;
};

// ---- Shared state and globals ----
// App state shared by the display loop and network task.
Shared shared;
LegacySettings settings;
SemaphoreHandle_t sharedLock;
SemaphoreHandle_t restartAck; // Core 1 gives this once outputs are blank.

// Arduino and ESP-IDF services used for storage and the local web page.
Preferences prefs;
WebServer server(80);
String adminPassword, csrf;

// ---- Hardware objects and runtime state ----
// Physical hardware objects and their current detection or timing state.
Adafruit_BMP280 bmp;                    // Air pressure sensor connected over I2C.
RTC_DS3231 rtc;                         // Real-time clock connected over I2C.
MatrixPanel_I2S_DMA *matrix = nullptr;  // HUB75 matrix driver, created during startup.
bool rtcPresent = false;                // True when the DS3231 responds on I2C.
bool lightPresent = false;              // True when the I2C light sensor responds.
bool climatePending = false;            // True while the AHT20 is measuring.
uint8_t pressureAddress = 0;            // BMP280 I2C address, or zero when missing.
bool rtcSynced = false;                 // Tracks whether network time reached the RTC.
uint32_t lastSensor = 0, lastLight = 0; // Last sample times, in milliseconds.
bool keypadMuted = false;               // Keypad mute lasts until restart.
uint8_t keypadBrightness = 0;           // Four temporary brightness levels.
volatile bool keypadInterruptPending = true;
bool calibrationPreview = false; // Serial calibration is temporary and never saved.
uint8_t previewBrightness = 200; // New-install brightness preview starts at 200/255.

// Cached display time, updated from the system clock.
LocalTime localTime;
// One compact cached view model feeds all stable catalog screen IDs.
ScreenViewData screenView;
int weatherPreview = -1; // -1 follows the cached weather code.
radar::Settings catalogSettings = makeDefaultSettings();
// Runtime-only local state; Phase 3 persists it.
FocusTimerState focusTimer;
RoutineBoard routineBoard;
LocalEvent localEvent;
TimeZoneRule displayTimeZone;
bool usDaylightPreview = false;
std::atomic<bool> restarting{false};

// ---- Locking and output pins ----
// Lock shared data so another task cannot change it during a read or write.
void lock()
{
  xSemaphoreTake(sharedLock, portMAX_DELAY);
}
// Release the shared-data lock so the other task can continue.
void unlock()
{
  xSemaphoreGive(sharedLock);
}

// Keep the display blank while the ESP32 configures its output pins.
void blankDisplay()
{
  // Set each output level before enabling its pin to avoid a startup pulse.
  gpio_set_level(GPIO_NUM_12, 0);
  gpio_set_direction(GPIO_NUM_12, GPIO_MODE_OUTPUT);
  gpio_set_level(GPIO_NUM_13, 1);
  gpio_set_direction(GPIO_NUM_13, GPIO_MODE_OUTPUT);
}

// ---- Display ----
// Adapt the HUB75 library to the small display interface used by dashboard
// widgets.
// ': public Display' inherits its interface; final prevents further
// inheritance.
class MatrixDisplay final : public Display
{
public:
  // override checks that these methods match virtual methods in Display.
  // const means these methods do not modify this object's members.
  // Report the physical matrix size to the drawing code.
  uint16_t width() const override { return 64; }
  uint16_t height() const override { return 32; }
  // Draw only pixels that fall inside the matrix bounds.
  void pixel(int x, int y, uint16_t value) override { pixelRgb(x, y, fromRgb565(value)); }
  // Keep full source colors in one 64 by 32 reusable canvas.
  void pixelRgb(int x, int y, Rgb888 value) override
  {
    if (x >= 0 && x < width() && y >= 0 && y < height())
      source_[static_cast<size_t>(y) * width() + x] = value;
  }
  // Clear the source canvas without 2,048 virtual pixel calls.
  void clearPixels() override { std::fill_n(source_, 64 * 32, Rgb888{}); }

  // Forward brightness changes to the HUB75 driver when it exists.
  void setBrightness(uint8_t value) override
  {
    if (matrix)
    {
      matrix->setBrightness8(value);
    }
  }
  // Show the completed DMA frame by switching display buffers.
  void present() override
  {
    if (matrix)
    {
      for (int y = 0; y < height(); ++y)
      {
        for (int x = 0; x < width(); ++x)
        {
          const Rgb888 corrected = corrector_.convert(source_[static_cast<size_t>(y) * width() + x], static_cast<uint8_t>(x), static_cast<uint8_t>(y));
          // This driver uses the low depth bits when NO_CIE1931 is set.
          matrix->drawPixelRGB888(x, y, corrected.red, corrected.green, corrected.blue);
        }
      }
      matrix->flipDMABuffer();
    }
  }

  bool setColorCalibration(const ColorCalibration &settings) override { return corrector_.configure(settings); }

  const ColorCalibration &calibration() const { return corrector_.settings(); }

private:
  Rgb888 source_[64 * 32]{}; // 6 KiB RGB888 input canvas.
  ColorCorrector corrector_{};
} display;

// Configure the matrix driver and release the external buffer only after setup
// succeeds.
bool startDisplay()
{
  DisplayStartupGate startupGate;
  startupGate.beginBlank();
  blankDisplay();
  // Match library signal order to the board's verified GPIO assignments.
  HUB75_I2S_CFG::i2s_pins gpio = {pins::R1, pins::G1, pins::BLUE1, pins::R2, pins::G2, pins::BLUE2, pins::A, pins::B, pins::C, pins::D, -1, pins::LAT, pins::OE, pins::CLK};
  // Create a 64 by 32, single-panel HUB75 configuration.
  HUB75_I2S_CFG config(64, 32, 1, gpio);
  // Use two buffers so drawing can happen away from the currently visible
  // frame.
  config.double_buff = true;
  matrix = new MatrixPanel_I2S_DMA(config);
  // Leave the panel blank if driver initialization fails.
  if (!matrix->begin())
  {
    startupGate.driverInitialized(false);
    blankDisplay();
    matrix = nullptr;
    return false;
  }
  startupGate.driverInitialized(true);
  // Clear both buffers before enabling the external level-converter buffer.
  matrix->setBrightness8(0);
  matrix->clearScreen();
  matrix->flipDMABuffer();
  startupGate.bufferCleared();
  matrix->clearScreen();
  matrix->flipDMABuffer();
  startupGate.bufferCleared();
  // Show the first startup frame using the same single source canvas.
  drawStartup(display, 0, nullptr);
  display.setBrightness(40);
  display.present();
  // The display is initialized, so the external buffer can now pass signals.
  if (!startupGate.releaseBuffer())
  {
    blankDisplay();
    matrix = nullptr;
    return false;
  }
  digitalWrite(pins::ENABLE, HIGH);
  return true;
}

// ---- Serial commands and calibration ----
// Focus timer length from the catalog, in seconds, or 25 minutes if unset.
uint32_t focusDurationSeconds()
{
  const TypedFieldValue &field = catalogSettings.screens[static_cast<size_t>(ScreenId::Focus)].fields[0];
  return field.type == FieldValueType::Integer && field.value.integer > 0 ? static_cast<uint32_t>(field.value.integer) : 1500u;
}

bool handleVisualCommand(const char *command);

// Handle focus, event, routine and timezone commands. Returns false when the
// line is not one of them, so calibration parsing can continue.
bool handleLocalCommand(const char *command)
{
  int slot = -1;
  char label[33]{};
  long long eventEpoch = 0;
  if (std::strcmp(command, "focus start") == 0)
  {
    startFocusTimer(focusTimer, millis());
    Serial.println("Focus timer started");
  }
  else if (std::strcmp(command, "focus pause") == 0)
  {
    pauseFocusTimer(focusTimer, millis());
    Serial.println("Focus timer paused");
  }
  else if (std::strcmp(command, "focus reset") == 0)
  {
    focusTimer.remainingSeconds = focusDurationSeconds();
    focusTimer.running = false;
    focusTimer.configured = true;
    Serial.printf("Focus timer reset to %lu seconds\n", static_cast<unsigned long>(focusTimer.remainingSeconds));
  }
  else if (std::sscanf(command, "event set %lld %32[^\r\n]", &eventEpoch, label) == 2 && eventEpoch > 0)
  {
    localEvent.configured = true;
    localEvent.targetUtc = static_cast<int64_t>(eventEpoch);
    std::snprintf(localEvent.label, sizeof(localEvent.label), "%s", label);
    Serial.println("Local event countdown set");
  }
  else if (std::strcmp(command, "event clear") == 0)
  {
    localEvent = LocalEvent{};
    Serial.println("Local event cleared");
  }
  else if (std::sscanf(command, "routine set %d %32[^\r\n]", &slot, label) == 2 && slot >= 0 && slot < 8)
  {
    routineBoard.enabled[slot] = true;
    routineBoard.completed[slot] = false;
    std::snprintf(routineBoard.labels[slot], sizeof(routineBoard.labels[slot]), "%s", label);
    Serial.printf("Routine slot %d set\n", slot);
  }
  else if (std::sscanf(command, "routine done %d", &slot) == 1 && slot >= 0 && slot < 8)
  {
    routineBoard.completed[slot] = routineBoard.enabled[slot];
    Serial.printf("Routine slot %d completed\n", slot);
  }
  else if (std::sscanf(command, "routine clear %d", &slot) == 1 && slot >= 0 && slot < 8)
  {
    routineBoard.enabled[slot] = false;
    routineBoard.completed[slot] = false;
    routineBoard.labels[slot][0] = '\0';
    Serial.printf("Routine slot %d cleared\n", slot);
  }
  else if (std::strcmp(command, "timezone dst us") == 0 || std::strcmp(command, "timezone dst off") == 0)
  {
    usDaylightPreview = std::strcmp(command, "timezone dst us") == 0;
    Serial.printf("Daylight adjustment %s\n", usDaylightPreview ? "enabled" : "disabled");
  }
  else
    return false;
  return true;
}

// Read serial commands a byte at a time so a partial line never blocks the
// frame loop.
void handleSerialCalibration()
{
  static char command[64]{};
  static size_t length = 0;
  while (Serial.available() > 0)
  {
    const char next = static_cast<char>(Serial.read());
    if (next != '\n' && next != '\r')
    {
      if (length + 1 < sizeof(command))
        command[length++] = next;
      continue;
    }
    if (!length)
      continue;
    command[length] = '\0';
    length = 0;
    if (handleVisualCommand(command) || handleLocalCommand(command))
      continue;

    int number = 0;
    int red = 0, green = 0, blue = 0;
    float gamma = 0.0f;
    ColorCalibration nextCalibration = display.calibration();
    if (std::sscanf(command, "brightness %d", &number) == 1 && std::strncmp(command, "brightness ", 11) == 0 && number >= 0 && number <= 255)
    {
      previewBrightness = static_cast<uint8_t>(number);
      calibrationPreview = true;
      display.setBrightness(previewBrightness);
      Serial.printf("Preview brightness: %u/255\n", previewBrightness);
    }
    else if (std::sscanf(command, "gamma %f", &gamma) == 1 && std::strncmp(command, "gamma ", 6) == 0)
    {
      nextCalibration.gammaAdjustment = gamma;
      if (display.setColorCalibration(nextCalibration))
      {
        calibrationPreview = true;
        display.present();
        Serial.printf("Preview gamma: %.2f\n", gamma);
      }
      else
        Serial.println("Gamma must be finite and between 0.5 and 3.0");
    }
    else if (std::sscanf(command, "gain %d %d %d", &red, &green, &blue) == 3 && std::strncmp(command, "gain ", 5) == 0)
    {
      if (red < 0 || red > 200 || green < 0 || green > 200 || blue < 0 || blue > 200)
        Serial.println("Each RGB gain must be between 0 and 200 percent");
      else
      {
        nextCalibration.redGainPercent = static_cast<uint8_t>(red);
        nextCalibration.greenGainPercent = static_cast<uint8_t>(green);
        nextCalibration.blueGainPercent = static_cast<uint8_t>(blue);
        display.setColorCalibration(nextCalibration);
        calibrationPreview = true;
        display.present();
        Serial.printf("Preview RGB gain: %d/%d/%d percent\n", red, green, blue);
      }
    }
    else if (std::strcmp(command, "dither on") == 0 || std::strcmp(command, "dither off") == 0)
    {
      nextCalibration.spatialDither = std::strcmp(command, "dither on") == 0;
      if (display.setColorCalibration(nextCalibration))
      {
        calibrationPreview = true;
        display.present();
        Serial.printf("Spatial dither %s\n", nextCalibration.spatialDither ? "on" : "off");
      }
      else
        Serial.println("Dither setting was rejected by the current calibration");
    }
    else if (std::strcmp(command, "calibration reset") == 0)
    {
      ColorCalibration defaults;
#ifdef PIXEL_COLOR_DEPTH_BITS
      defaults.depthBits = PIXEL_COLOR_DEPTH_BITS;
#endif
      if (!display.setColorCalibration(defaults))
      {
        Serial.println("Calibration reset failed; previous preview kept");
        continue;
      }
      previewBrightness = 200;
      calibrationPreview = true;
      display.setBrightness(previewBrightness);
      display.present();
      Serial.println("Preview reset: brightness 200, gamma 1.0, gains 100, dither on");
    }
    else
      Serial.println("Commands: theme classic/aurora/arcade/amber/radar/minimal/cyber, "
                     "weather auto/clear/rain/storm, screen 1-27, n/p, pause/resume; "
                     "focus start/pause/reset; "
                     "event set <unix> <label>/clear; "
                     "routine set <slot> <label>, done/clear <slot>; "
                     "timezone dst us/off; "
                     "brightness 0-255, gamma 0.5-3.0, gain R G B, "
                     "dither on/off, calibration reset");
  }
}

// ---- Settings storage ----
// Read saved JSON settings from nonvolatile storage, using defaults on invalid
// data.
LegacySettings loadSettings()
{
  // Start with safe defaults, then check that stored data has a reasonable
  // size.
  LegacySettings s;
  JsonDocument doc;
  const size_t length = prefs.getBytesLength("settings");
  if (!length || length > 15000)
    return s;
  std::unique_ptr<char[]> buffer(new char[length]);
  if (prefs.getBytes("settings", buffer.get(), length) != length || deserializeJson(doc, buffer.get(), length))
    return s;
  // Copy saved values into the settings structure, with defaults for missing
  // keys.
  s.ssid = doc["ssid"] | "";
  s.password = doc["password"] | "";
  s.message = doc["message"] | "";
  s.weatherCA = doc["weatherCA"] | "";
  s.quakeCA = doc["quakeCA"] | "";
  s.alertURL = doc["alertURL"] | "";
  s.alertCA = doc["alertCA"] | "";
  s.buzzer = doc["buzzer"] | false;
  s.latitude = doc["latitude"] | 0.0f;
  s.longitude = doc["longitude"] | 0.0f;
  s.panel = doc["panel"] | false;
  s.automatic = doc["automatic"] | true;
  s.location = doc["location"] | false;
  s.day = doc["day"] | 64;
  s.night = doc["night"] | 8;
  s.nightStart = doc["nightStart"] | 22;
  s.nightEnd = doc["nightEnd"] | 6;
  s.offset = doc["offset"] | 0;
  parseTheme(doc["theme"] | "classic", s.theme);
  return s;
}

// Convert settings to JSON and store them in the ESP32's nonvolatile
// preferences.
bool saveSettings(const LegacySettings &s)
{
  JsonDocument doc;
  doc["ssid"] = s.ssid;
  doc["password"] = s.password;
  doc["message"] = s.message;
  doc["weatherCA"] = s.weatherCA;
  doc["quakeCA"] = s.quakeCA;
  doc["alertURL"] = s.alertURL;
  doc["alertCA"] = s.alertCA;
  doc["buzzer"] = s.buzzer;
  doc["latitude"] = s.latitude;
  doc["longitude"] = s.longitude;
  doc["panel"] = s.panel;
  doc["automatic"] = s.automatic;
  doc["location"] = s.location;
  doc["day"] = s.day;
  doc["night"] = s.night;
  doc["nightStart"] = s.nightStart;
  doc["nightEnd"] = s.nightEnd;
  doc["offset"] = s.offset;
  doc["theme"] = themeNames[s.theme];
  String encoded;
  serializeJson(doc, encoded);
  return prefs.putBytes("settings", encoded.c_str(), encoded.length()) == encoded.length();
}

// ---- Local web settings page ----
// Escape user-provided text before inserting it into HTML markup.
String html(String input)
{
  input.replace("&", "&amp;");
  input.replace("<", "&lt;");
  input.replace(">", "&gt;");
  input.replace("\"", "&quot;");
  input.replace("'", "&#39;");
  return input;
}

// Require the local administrator login before serving settings or accepting
// changes.
bool authenticated()
{
  if (server.authenticate("admin", adminPassword.c_str()))
    return true;
  server.requestAuthentication(DIGEST_AUTH, "OpenRadar");
  return false;
}

// Build a safely escaped text input for the settings page.
String field(const char *name, const String &value)
{
  return String("<label>") + name + " <input name='" + name + "' value='" + html(value) + "'></label><br>";
}

// Build a checkbox and mark it selected when its setting is true.
String checkbox(const char *name, bool checked)
{
  return String("<label><input type='checkbox' name='") + name + "'" + (checked ? " checked" : "") + "> " + name + "</label><br>";
}

// Render current device status and the local settings forms.
void settingsPage()
{
  if (!authenticated())
    return;
  // Take a copy while locked so page formatting does not hold up the display
  // task.
  lock();
  const Shared snapshot = shared;
  unlock();
  const LegacySettings &s = settings;
  String body = "<!doctype html><meta name='viewport' "
                "content='width=device-width'><title>OpenRadar</title>"
                "<h1>OpenRadar</h1><p>Settings are stored on this device. Save "
                "restarts device.</p>";
  body +=
      String("<p>Panel: ") + (snapshot.panelReady ? "ready" : "blank") + " | RTC: " + (snapshot.rtc ? "present" : "missing") + " | Wi-Fi: " + (snapshot.connected ? "connected" : "offline") + "</p>";
  body += String("<p>Room temperature: ") + snapshot.temperature + " C | Humidity: " + snapshot.humidity + "% | Pressure: " + snapshot.pressure + " hPa | Light: " + snapshot.lux +
          " lx | Brightness: " + snapshot.brightness + "</p>";
  body += "<form method='post' action='/settings'><input type='hidden' "
          "name='csrf' value='" +
          csrf + "'>";
  body += checkbox("panel", s.panel);
  body += "<p>Enable panel only after verifying connector, HUB75 pin 12 and 1/16 "
          "scan.</p>";
  body += field("ssid", s.ssid);
  body += "<label>Wi-Fi password <input type='password' name='password' "
          "placeholder='leave blank to retain'></label><br>";
  body += checkbox("automatic", s.automatic);
  body += "<label>Display theme <select name='theme'>";
  for (unsigned i = 0; i < kThemeCount; ++i)
  {
    body += i == s.theme ? "<option selected>" : "<option>";
    body += themeNames[i];
    body += "</option>";
  }
  body += "</select></label><br>";
  body += checkbox("buzzer", s.buzzer);
  body += field("day", String(s.day));
  body += field("night", String(s.night));
  body += field("nightStart", String(s.nightStart));
  body += field("nightEnd", String(s.nightEnd));
  body += field("offset", String(s.offset));
  body += "<p>UTC offset in minutes. Adjust manually for daylight saving.</p>";
  body += field("message", s.message);
  body += checkbox("location", s.location);
  body += field("latitude", String(s.latitude, 5));
  body += field("longitude", String(s.longitude, 5));
  body += "<p><a href='https://open-meteo.com/'>Weather data by Open-Meteo.com</a> "
          "(<a href='https://creativecommons.org/licenses/by/4.0/'>CC BY 4.0</a>)"
          "</p>";
  body += "<p>Enter current root CA PEM certificates for optional HTTPS feeds.</p>";
  body += "<label>Open-Meteo CA<br><textarea name='weatherCA' rows='6' cols='40'>" + html(s.weatherCA) + "</textarea></label><br>";
  body += "<label>USGS CA<br><textarea name='quakeCA' rows='6' cols='40'>" + html(s.quakeCA) + "</textarea></label><br>";
  body += field("alertURL", s.alertURL);
  body += "<label>Alert feed CA<br><textarea name='alertCA' rows='6' cols='40'>" + html(s.alertCA) + "</textarea></label><br>";
  body += "<button>Save</button></form>";
  body += "<form method='post' action='/clock'><input type='hidden' "
          "name='csrf' value='" +
          csrf +
          "'><label>Set UTC Unix seconds <input "
          "name='epoch'></label><button>Set clock</button></form>";
  server.send(200, "text/html", body);
}

// ---- Web request handlers ----
// Parse a finite number from the request and check its range.
bool readNumber(const char *name, float minValue, float maxValue, float &value)
{
  String text = server.arg(name);
  char *end;
  value = strtof(text.c_str(), &end);
  return end != text.c_str() && *end == '\0' && std::isfinite(value) && value >= minValue && value <= maxValue;
}

// Accept a whole number only when it parses and stays inside the allowed range.
bool readInteger(const char *name, int minValue, int maxValue, int &value)
{
  float number;
  if (!readNumber(name, minValue, maxValue, number) || floorf(number) != number)
    return false;
  value = static_cast<int>(number);
  return true;
}

// Validate and save submitted settings, then restart to apply network changes.
void updateSettings()
{
  if (!authenticated())
    return;
  // Require the per-boot token to protect form submissions from cross-site
  // requests.
  if (server.arg("csrf") != csrf)
  {
    server.send(403, "text/plain", "Invalid token");
    return;
  }
  lock();
  LegacySettings s = settings;
  unlock();
  // Preserve the existing password when the password field is left blank.
  s.ssid = server.arg("ssid");
  if (server.arg("password").length())
    s.password = server.arg("password");
  if (!s.ssid.length())
    s.password = "";
  s.message = server.arg("message");
  s.weatherCA = server.arg("weatherCA");
  s.quakeCA = server.arg("quakeCA");
  s.alertURL = server.arg("alertURL");
  s.alertCA = server.arg("alertCA");
  s.buzzer = server.hasArg("buzzer");
  s.panel = server.hasArg("panel");
  s.automatic = server.hasArg("automatic");
  s.location = server.hasArg("location");
  int day, night, start, end;
  if (server.hasArg("theme") && !parseTheme(server.arg("theme").c_str(), s.theme))
  {
    server.send(400, "text/plain", "Invalid theme");
    return;
  }
  // Reject values that exceed storage limits or fall outside supported ranges.
  if (s.ssid.length() > 32 || s.password.length() > 63 || s.message.length() > 100 || s.weatherCA.length() > 4096 || s.quakeCA.length() > 4096 || s.alertCA.length() > 4096 ||
      s.alertURL.length() > 256 || (s.alertURL.length() && !s.alertURL.startsWith("https://")) || !readInteger("day", 1, 128, day) || !readInteger("night", 0, day, night) ||
      !readInteger("nightStart", 0, 23, start) || !readInteger("nightEnd", 0, 23, end) || !readInteger("offset", -720, 840, s.offset) || !readNumber("latitude", -90, 90, s.latitude) ||
      !readNumber("longitude", -180, 180, s.longitude))
  {
    server.send(400, "text/plain", "Invalid settings");
    return;
  }
  // Update the settings only after every submitted value passed validation.
  s.day = day;
  s.night = night;
  s.nightStart = start;
  s.nightEnd = end;
  if (!saveSettings(s))
  {
    server.send(500, "text/plain", "Storage failed");
    return;
  }
  server.send(200, "text/plain", "Saved. Device restarting.");
  // Discard an acknowledgement left over from a prior timed-out request.
  xSemaphoreTake(restartAck, 0);
  restarting.store(true);
}

// Queue a valid UTC timestamp for the main loop to apply to the system clock
// and RTC.
void setClock()
{
  if (!authenticated())
    return;
  if (server.arg("csrf") != csrf)
  {
    server.send(403, "text/plain", "Invalid token");
    return;
  }
  String input = server.arg("epoch");
  char *end;
  unsigned long epoch = strtoul(input.c_str(), &end, 10);
  if (*end || epoch < 1700000000 || epoch > 2147483647)
  {
    server.send(400, "text/plain", "Invalid UTC epoch");
    return;
  }
  lock();
  shared.requestedEpoch = epoch;
  unlock();
  server.send(202, "text/plain", "Clock adjustment queued");
}

// ---- Remote data feeds ----
// Fetch JSON over verified HTTPS and parse only fields requested by the caller.
bool getJson(const String &url, const String &ca, JsonDocument &doc, JsonDocument &filter)
{
  // Require a configured root certificate, an active Wi-Fi connection, and
  // valid time.
  if (!ca.length() || WiFi.status() != WL_CONNECTED || time(nullptr) < 1700000000)
  {
    return false;
  }
  WiFiClientSecure client;
  client.setCACert(ca.c_str());
  client.setHandshakeTimeout(5);
  HTTPClient http;
  http.useHTTP10(true);
  // Bound connection and request waits so network failure cannot stall forever.
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (!http.begin(client, url))
  {
    http.end();
    return false;
  }
  const bool success = http.GET() == HTTP_CODE_OK && !deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  return success;
}

// Read the current outdoor temperature from Open-Meteo.
void refreshWeather(const LegacySettings &s)
{
  JsonDocument doc, filter;
  filter["current"]["temperature_2m"] = true;
  filter["current"]["weather_code"] = true;
  String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(s.latitude, 5) + "&longitude=" + String(s.longitude, 5) + "&current=temperature_2m,weather_code";
  if (!getJson(url, s.weatherCA, doc, filter) || !doc["current"]["temperature_2m"].is<float>())
  {
    return;
  }
  lock();
  shared.weather = Feed{true, static_cast<uint32_t>(millis()), doc["current"]["temperature_2m"].as<float>(), 0};
  shared.clockWeather = weatherEffect(doc["current"]["weather_code"] | -1);
  unlock();
}

// Read recent nearby earthquakes and keep the largest event and event count.
void refreshQuakes(const LegacySettings &s)
{
  JsonDocument doc, filter;
  filter["metadata"]["count"] = true;
  filter["features"][0]["properties"]["mag"] = true;
  time_t yesterday = time(nullptr) - 86400;
  struct tm date;
  gmtime_r(&yesterday, &date);
  char start[24];
  strftime(start, sizeof(start), "%Y-%m-%dT%H:%M:%S", &date);
  String url = "https://earthquake.usgs.gov/fdsnws/event/1/"
               "query?format=geojson&latitude=" +
               String(s.latitude, 5) + "&longitude=" + String(s.longitude, 5) + "&maxradiuskm=250&minmagnitude=4&limit=10&orderby=magnitude&starttime=" + start;
  if (!getJson(url, s.quakeCA, doc, filter) || !doc["metadata"]["count"].is<int>())
  {
    return;
  }
  const int count = doc["metadata"]["count"].as<int>();
  const float magnitude = count ? doc["features"][0]["properties"]["mag"].as<float>() : 0;
  lock();
  shared.quakes = Feed{true, static_cast<uint32_t>(millis()), magnitude, count};
  unlock();
}

// Treat an alert as active only when it is recent, unexpired, and system time
// is valid.
bool activeAlert(const Alert &alert, uint32_t now)
{
  return isFresh(alert.valid, now, alert.received, 900000) && alert.active && time(nullptr) >= 1700000000 && alert.expires > time(nullptr);
}

// Read an optional user-configured alert feed and discard malformed or expired
// alerts.
void refreshAlerts(const LegacySettings &s)
{
  if (!s.alertURL.length())
  {
    return;
  }
  JsonDocument doc, filter;
  filter["active"] = true;
  filter["id"] = true;
  filter["title"] = true;
  filter["expires"] = true;
  if (!getJson(s.alertURL, s.alertCA, doc, filter) || !doc["active"].is<bool>())
  {
    return;
  }
  Alert alert;
  alert.valid = true;
  alert.received = millis();
  alert.active = doc["active"].as<bool>();
  if (alert.active)
  {
    const char *id = doc["id"] | "";
    const char *title = doc["title"] | "";
    alert.expires = doc["expires"] | 0u;
    if (!*id || strlen(id) >= sizeof(alert.id) || !*title || strlen(title) >= sizeof(alert.title) || alert.expires <= time(nullptr))
    {
      return;
    }
    strlcpy(alert.id, id, sizeof(alert.id));
    strlcpy(alert.title, title, sizeof(alert.title));
  }
  lock();
  shared.alert = alert;
  unlock();
}

// ---- Network task ----
// Run Wi-Fi, the local web server, and remote data polling away from display
// rendering.
void networkTask(void *)
{
  const LegacySettings &config = settings;
  // Start setup access point and reconnect automatically to the configured
  // Wi-Fi network.
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("OpenRadar", adminPassword.c_str());
  WiFi.setAutoReconnect(true);
  if (config.ssid.length())
  {
    WiFi.begin(config.ssid.c_str(), config.password.c_str());
  }

  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  // Register local web routes and start serving configuration requests.
  server.on("/", HTTP_GET, settingsPage);
  server.on("/settings", HTTP_POST, updateSettings);
  server.on("/clock", HTTP_POST, setClock);
  server.begin();
  uint32_t lastFetch = 0, lastAlert = 0;
  bool checkedAlerts = false;
  bool fetched = false;
  // Keep serving the local page while periodically refreshing online feeds.
  while (true)
  {
    server.handleClient();
    // The display task blanks hardware and acknowledges before Core 0 restarts.
    if (restarting.load())
    {
      delay(250); // Let the "Saved" reply reach the browser first.
      if (xSemaphoreTake(restartAck, pdMS_TO_TICKS(2000)) == pdTRUE)
        ESP.restart();
      Serial.println("Restart cancelled: display task did not acknowledge blanking");
      restarting.store(false);
    }
    const bool connected = WiFi.status() == WL_CONNECTED;
    lock();
    shared.connected = connected;
    unlock();
    const uint32_t now = millis();
    if (connected && config.location && (!fetched || now - lastFetch >= 900000))
    {
      fetched = true;
      lastFetch = now;
      refreshWeather(config);
      refreshQuakes(config);
    }
    if (connected && config.alertURL.length() && (!checkedAlerts || now - lastAlert >= 300000))
    {
      checkedAlerts = true;
      lastAlert = now;
      refreshAlerts(config);
    }
    delay(20);
  }
}

// ---- Sensors ----
// Check whether an I2C device acknowledges its address.
bool probe(uint8_t address)
{
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

// Start the optional BH1750 light sensor in continuous high-resolution mode.
bool startLight()
{
  if (!probe(0x23))
    return false;
  Wire.beginTransmission(0x23);
  Wire.write(0x10); // continuous high-resolution mode
  return Wire.endTransmission() == 0;
}

// Read two light-sensor bytes and convert the measurement to lux.
float readLight()
{
  if (Wire.requestFrom(uint8_t(0x23), uint8_t(2)) != 2)
    return NAN;
  int high = Wire.read(), low = Wire.read();
  return ((high << 8) | low) / 1.2f;
}

// The AHT20 is read directly because the Adafruit library waits forever if the
// sensor is unplugged during a measurement.
constexpr uint8_t climateAddress = 0x38;

// Start one AHT20 measurement. The result is ready about 80 ms later.
bool startClimate()
{
  if (Wire.requestFrom(climateAddress, uint8_t(1)) != 1)
    return false;
  if (!(Wire.read() & 0x08))
  {
    // Not calibrated yet. Initialize now and measure on the next cycle.
    Wire.beginTransmission(climateAddress);
    Wire.write(0xBE);
    Wire.write(0x08);
    Wire.write(0x00);
    Wire.endTransmission();
    return false;
  }
  Wire.beginTransmission(climateAddress);
  Wire.write(0xAC);
  Wire.write(0x33);
  Wire.write(0x00);
  return Wire.endTransmission() == 0;
}

// Read a finished AHT20 measurement. Both values stay NAN on any failure.
void readClimate(float &temperature, float &humidity)
{
  temperature = humidity = NAN;
  uint8_t data[7];
  if (Wire.requestFrom(climateAddress, uint8_t(7)) != 7)
    return;
  for (uint8_t &value : data)
    value = Wire.read();
  uint8_t crc = 0xFF; // CRC-8, polynomial 0x31, over the first six bytes.
  for (int i = 0; i < 6; ++i)
  {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc & 0x80) ? uint8_t((crc << 1) ^ 0x31) : uint8_t(crc << 1);
  }
  if ((data[0] & 0x80) || crc != data[6])
    return;
  const uint32_t rawHumidity = (uint32_t(data[1]) << 12) | (uint32_t(data[2]) << 4) | (data[3] >> 4);
  const uint32_t rawTemperature = (uint32_t(data[3] & 0x0F) << 16) | (uint32_t(data[4]) << 8) | data[5];
  humidity = rawHumidity * 100.0f / 1048576.0f;
  temperature = rawTemperature * 200.0f / 1048576.0f - 50.0f;
}

// Check that the BMP280 answers and is still measuring. It stops after losing
// power, and then returns meaningless values.
bool pressureRunning(uint8_t address)
{
  Wire.beginTransmission(address);
  Wire.write(0xF4); // control register; the low two bits are 3 while measuring
  if (Wire.endTransmission() != 0 || Wire.requestFrom(address, uint8_t(1)) != 1)
    return false;
  return (Wire.read() & 0x03) == 0x03;
}

// Read the optional BMP280 in hPa. It is looked for again while missing, so it
// can be plugged in later.
float readPressure()
{
  if (pressureAddress && !pressureRunning(pressureAddress))
    pressureAddress = 0;
  if (!pressureAddress)
  {
    for (uint8_t address : {uint8_t(0x77), uint8_t(0x76)})
      if (probe(address) && bmp.begin(address))
      {
        pressureAddress = address;
        break;
      }
    if (!pressureAddress)
      return NAN;
  }
  const float pressure = bmp.readPressure() / 100.0f;
  return pressure >= 300.0f && pressure <= 1100.0f ? pressure : NAN;
}

// Poll the room sensors every five seconds and the light sensor every second.
void updateSensors(uint32_t now)
{
  if (now - lastSensor >= 5000)
  {
    lastSensor = now;
    climatePending = startClimate();
    const float pressure = readPressure();
    lock();
    shared.pressure = pressure;
    if (!climatePending)
      shared.temperature = shared.humidity = NAN;
    unlock();
  }
  if (climatePending && now - lastSensor >= 100)
  {
    climatePending = false;
    float temperature, humidity;
    readClimate(temperature, humidity);
    lock();
    shared.temperature = temperature;
    shared.humidity = humidity;
    unlock();
  }
  if (now - lastLight >= 1000)
  {
    lastLight = now;
    const float lux = lightPresent ? readLight() : NAN;
    lock();
    shared.lux = lux;
    unlock();
  }
}

// ---- Time and brightness ----
// Convert system UTC time into the configured local clock fields and sync the
// RTC once.
void updateTime(int offset)
{
  time_t epoch = time(nullptr);
  if (rtcPresent && !rtcSynced && epoch >= 1700000000 && sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
  {
    rtc.adjust(DateTime(static_cast<uint32_t>(epoch)));
    rtcSynced = true;
  }
  // DstRule defaults are the US transition dates.
  displayTimeZone.standardOffsetMinutes = static_cast<int16_t>(offset);
  displayTimeZone.daylight.enabled = usDaylightPreview;
  localTime.valid = epoch >= 1700000000 && utcToLocal(static_cast<int64_t>(epoch), displayTimeZone, localTime);
}

// Choose night brightness, fixed daytime brightness, or a lux-based daytime
// level.
uint8_t brightness(const Shared &s)
{
  const LegacySettings &c = settings;
  if (!localTime.valid)
    return c.night;
  if (isNight(localTime.hour, c.nightStart, c.nightEnd))
    return c.night;
  if (!c.automatic || !std::isfinite(s.lux))
    return c.day;
  return static_cast<uint8_t>(c.night + (c.day - c.night) * fminf(s.lux / 300.0f, 1));
}

// ---- Screen catalog wiring ----
// Keep one widget per persistent screen ID; Scheduler order is a separate
// mapping.
CatalogWidget catalogWidgets[] = {{ScreenId::ClockSunrise, screenView},  {ScreenId::ClockDay, screenView},   {ScreenId::ClockSunset, screenView}, {ScreenId::ClockNight, screenView},
                                  {ScreenId::Market, screenView},        {ScreenId::Portfolio, screenView},  {ScreenId::GoldFx, screenView},      {ScreenId::Crypto, screenView},
                                  {ScreenId::Cricket, screenView},       {ScreenId::Football, screenView},   {ScreenId::F1, screenView},          {ScreenId::Creator, screenView},
                                  {ScreenId::Focus, screenView},         {ScreenId::Event, screenView},      {ScreenId::Music, screenView},       {ScreenId::Flight, screenView},
                                  {ScreenId::WorldClock, screenView},    {ScreenId::PriceAlert, screenView}, {ScreenId::Routine, screenView},     {ScreenId::NextRace, screenView},
                                  {ScreenId::Calendar, screenView},      {ScreenId::Sensor, screenView},     {ScreenId::Weather, screenView},     {ScreenId::Quake, screenView},
                                  {ScreenId::DisasterAlert, screenView}, {ScreenId::Message, screenView},    {ScreenId::Graphics, screenView}};
Widget *widgetsById[kScreenCount] = {&catalogWidgets[0],  &catalogWidgets[1],  &catalogWidgets[2],  &catalogWidgets[3],  &catalogWidgets[4],  &catalogWidgets[5],  &catalogWidgets[6],
                                     &catalogWidgets[7],  &catalogWidgets[8],  &catalogWidgets[9],  &catalogWidgets[10], &catalogWidgets[11], &catalogWidgets[12], &catalogWidgets[13],
                                     &catalogWidgets[14], &catalogWidgets[15], &catalogWidgets[16], &catalogWidgets[17], &catalogWidgets[18], &catalogWidgets[19], &catalogWidgets[20],
                                     &catalogWidgets[21], &catalogWidgets[22], &catalogWidgets[23], &catalogWidgets[24], &catalogWidgets[25], &catalogWidgets[26]};
Screen screens[kScreenCount]{};
Scheduler scheduler(display, screens, kScreenCount);

// Serial screen numbers follow the catalog even if the rotation order changes.
bool showScreen(ScreenId id, uint32_t now)
{
  for (size_t i = 0; i < kScreenCount; ++i)
    if (catalogSettings.order[i] == id)
      return scheduler.show(i, now);
  return false;
}

bool handleVisualCommand(const char *command)
{
  const uint32_t now = millis();
  if (!std::strncmp(command, "theme ", 6))
  {
    if (parseTheme(command + 6, screenView.theme))
      Serial.printf("Preview theme: %s\n", themeNames[screenView.theme]);
    else
      Serial.println("Unknown theme");
  }
  else if (!std::strncmp(command, "weather ", 8))
  {
    const char *names[] = {"auto", "clear", "rain", "storm"};
    for (int i = 0; i < 4; ++i)
      if (!std::strcmp(command + 8, names[i]))
      {
        weatherPreview = i - 1;
        Serial.printf("Clock effects: %s\n", names[i]);
        return true;
      }
    Serial.println("Use weather auto/clear/rain/storm");
  }
  else if (!std::strncmp(command, "screen ", 7))
  {
    char *end = nullptr;
    const long number = std::strtol(command + 7, &end, 10);
    if (*end || number < 1 || number > static_cast<long>(kScreenCount) || !showScreen(static_cast<ScreenId>(number - 1), now))
      Serial.println("Screen unavailable. Use an enabled screen.");
  }
  else if (!std::strcmp(command, "pause") || !std::strcmp(command, "resume"))
    scheduler.pauseRotation(!std::strcmp(command, "pause"), now);
  else if (!std::strcmp(command, "n"))
    scheduler.next(now);
  else if (!std::strcmp(command, "p"))
    scheduler.previous(now);
  else
    return false;
  return true;
}

// ---- Keypad ----
// Interrupt handlers must be short: defer all I2C work to loop().
void IRAM_ATTR keypadInterrupt()
{
  keypadInterruptPending = true;
}

bool keypadWrite(uint8_t value)
{
  Wire.beginTransmission(pins::KEYPAD_ADDRESS);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

// Read a 2x2 passive switch matrix through PCF8574 P0/P1 rows and P2/P3
// columns. A single press is accepted; simultaneous keys are ignored.
int readKeypad()
{
  int pressed = -1;
  for (int row = 0; row < 2; ++row)
  {
    if (!keypadWrite(static_cast<uint8_t>(0xff & ~(1u << row))))
      return -2;
    if (Wire.requestFrom(static_cast<uint8_t>(pins::KEYPAD_ADDRESS), uint8_t(1)) != 1)
      return -2;
    uint8_t value = Wire.read();
    for (int col = 0; col < 2; ++col)
    {
      if (!(value & (1u << (col + 2))))
      {
        if (pressed != -1)
          return -2;
        pressed = row * 2 + col;
      }
    }
  }
  return pressed;
}

// Debounce changes without blocking the display or repeating held keys.
void updateKeypad(uint32_t now)
{
  static uint32_t lastScan = 0, changedAt = 0, lastRecovery = 0;
  static int candidate = -1, stable = -1;
  // Low-frequency recovery also handles hot-plugging and missed transitions.
  if (!keypadInterruptPending && candidate == -1 && stable == -1 && now - lastRecovery < 5000)
    return;
  if (now - lastScan < 50)
    return;
  lastScan = now;
  lastRecovery = now;
  // Row scanning itself changes expander inputs, so suppress self-interrupts.
  detachInterrupt(digitalPinToInterrupt(pins::KEYPAD_INTERRUPT));
  int key = readKeypad();
  // Drive both rows low at idle, leaving column pins released as inputs.
  // This allows any key to pull a column low and assert INT.
  bool ready = keypadWrite(0xfc);
  if (ready && Wire.requestFrom(static_cast<uint8_t>(pins::KEYPAD_ADDRESS), uint8_t(1)) == 1)
    Wire.read(); // Clear the expander's interrupt latch.
  else
    ready = false;
  keypadInterruptPending = false;
  attachInterrupt(digitalPinToInterrupt(pins::KEYPAD_INTERRUPT), keypadInterrupt, FALLING);
  // Catch a key pressed between clearing INT and re-enabling the handler.
  if (ready && digitalRead(pins::KEYPAD_INTERRUPT) == LOW)
    keypadInterruptPending = true;
  if (!ready)
    key = -2;
  if (key == -2)
    key = -1;
  if (key != candidate)
  {
    candidate = key;
    changedAt = now;
  }
  if (candidate == stable || now - changedAt < 50)
    return;
  stable = candidate;
  switch (stable)
  {
  case 0:
    scheduler.next(now);
    break;
  case 1:
    scheduler.previous(now);
    break;
  case 2:
    keypadBrightness = (keypadBrightness + 1) % 4;
    break;
  case 3:
    keypadMuted = !keypadMuted;
    break;
  }
}

// ---- Startup screen ----
constexpr uint32_t kStartupMinMs = kStartupIntroMs + 1200; // Logo, then at least one sweep.
constexpr uint32_t kStartupMaxMs = 10000;                  // Never wait longer than this for Wi-Fi.

// Animate the startup screen from loop() so sensors, keypad and restart
// handling keep running. Returns false once the dashboard should take over.
bool showStartup(const Shared &snapshot, uint32_t now)
{
  static uint32_t startedAt = 0;
  static bool done = false;
  if (done)
    return false;
  if (!startedAt)
    startedAt = now;
  const uint32_t elapsed = now - startedAt;
  const bool timeReady = time(nullptr) >= 1700000000;
  const bool waiting = settings.ssid.length() && !(snapshot.connected && timeReady);
  if (activeAlert(snapshot.alert, now) || (elapsed >= kStartupMinMs && !waiting) || elapsed >= kStartupMaxMs)
  {
    done = true;
    return false;
  }
  const char *stage = "READY";
  if (!settings.ssid.length())
    stage = "SETUP WIFI";
  else if (!snapshot.connected)
    stage = elapsed >= kStartupMaxMs - 1500 ? "NO WIFI" : "JOINING WIFI";
  else if (!timeReady)
    stage = "GETTING TIME";
  drawStartup(display, elapsed, stage);
  display.present();
  return true;
}

// ---- Arduino setup and loop ----
void setup()
{
  // Force safe output levels before starting libraries or other peripherals.
  blankDisplay();
  // Preload LOW before making the buzzer pin an output.
  gpio_set_level(GPIO_NUM_2, 0);
  gpio_set_direction(GPIO_NUM_2, GPIO_MODE_OUTPUT);
  // Start diagnostics and report chip, reset, flash, and display DMA memory
  // details.
  Serial.begin(115200);
  Serial.printf("\nOpenRadar | %s rev %u | flash %u | reset %d\n", ESP.getChipModel(), ESP.getChipRevision(), ESP.getFlashChipSize(), int(esp_reset_reason()));
  Serial.printf("DMA free %u | largest %u\n", heap_caps_get_free_size(MALLOC_CAP_DMA), heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
  Serial.println("Calibration preview: brightness N, gamma X, gain R G B, "
                 "dither on/off, calibration reset");
  // Create task synchronization and open persistent settings storage.
  sharedLock = xSemaphoreCreateMutex();
  restartAck = xSemaphoreCreateBinary();
  if (!sharedLock || !restartAck || !prefs.begin("openradar", false))
    return;
  // Load saved settings or create a fresh random administrator password.
  settings = loadSettings();
  screenView.theme = settings.theme;
  // Phase 2 builds all catalog entries in RAM; Phase 3 will persist this
  // contract.
  catalogSettings.screens[static_cast<size_t>(ScreenId::Weather)].enabled = settings.location;
  catalogSettings.screens[static_cast<size_t>(ScreenId::Quake)].enabled = settings.location;
  catalogSettings.screens[static_cast<size_t>(ScreenId::DisasterAlert)].enabled = settings.alertURL.length() > 0;
  catalogSettings.screens[static_cast<size_t>(ScreenId::Message)].enabled = settings.message.length() > 0;
  focusTimer.configured = true;
  focusTimer.remainingSeconds = focusDurationSeconds();
  if (!buildScreenSchedule(catalogSettings, widgetsById, screens, kScreenCount))
    return; // Malformed order leaves the panel blank rather than indexing invalid IDs.
  adminPassword = prefs.getString("admin");
  if (!adminPassword.length())
  {
    char password[17];
    snprintf(password, sizeof(password), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    adminPassword = password;
    if (!prefs.putString("admin", adminPassword))
      return;
  }
  csrf = String(esp_random(), HEX) + String(esp_random(), HEX);
  Serial.printf("Setup AP OpenRadar, password and admin login: %s\n", adminPassword.c_str());
  // Keep matrix output disabled unless the user has enabled it after hardware
  // checks.
  if (settings.panel)
    shared.panelReady = startDisplay();
  // Start I2C and probe RTC and light sensor without requiring either device to
  // exist.
  Wire.begin(pins::SDA, pins::SCL, 100000);
  Wire.setTimeOut(50);
  pinMode(pins::KEYPAD_INTERRUPT, INPUT);
  attachInterrupt(digitalPinToInterrupt(pins::KEYPAD_INTERRUPT), keypadInterrupt, FALLING);
  rtcPresent = probe(0x68) && rtc.begin(&Wire);
  shared.rtc = rtcPresent;
  if (rtcPresent && !rtc.lostPower())
  {
    const timeval tv{static_cast<time_t>(rtc.now().unixtime()), 0};
    settimeofday(&tv, nullptr);
  }
  // Start sensor reads and place network work on a separate CPU task.
  lightPresent = startLight();
  xTaskCreatePinnedToCore(networkTask, "network", 12288, nullptr, 1, nullptr, 0);
}

void loop()
{
  // Wait and retry if setup could not create the mutex.
  if (!sharedLock)
  {
    delay(1000);
    return;
  }
  // Core 1 owns panel and buzzer pins; Core 0 waits for this blanking
  // acknowledgement.
  static bool restartPrepared = false;
  if (restarting.load())
  {
    if (!restartPrepared)
    {
      pauseFocusTimerForReboot(focusTimer, millis());
      digitalWrite(pins::BUZZER, LOW);
      if (shared.panelReady)
        display.setBrightness(0);
      // Gate RGB/clock signals without retaking GPIO13 from the DMA driver.
      digitalWrite(pins::ENABLE, LOW);
      restartPrepared = true;
      xSemaphoreGive(restartAck);
    }
    // Stay out of sensor, serial and scheduler work until restart or cancel.
    vTaskDelay(pdMS_TO_TICKS(1));
    return;
  }
  if (restartPrepared)
  {
    // Core 0 timed out: restore brightness before releasing the buffer.
    if (shared.panelReady)
    {
      display.setBrightness(shared.brightness);
      digitalWrite(pins::ENABLE, HIGH);
    }
    restartPrepared = false;
  }
  // Serial commands are parsed incrementally and never wait for a full line.
  handleSerialCalibration();
  // Update readings, then copy shared state for this display-loop pass.
  const uint32_t now = millis();
  updateSensors(now);
  updateKeypad(now);
  lock();
  const Shared snapshot = shared;
  shared.requestedEpoch = 0;
  unlock();
  // Apply a clock change requested from the web page to system time and the
  // RTC.
  if (snapshot.requestedEpoch)
  {
    const timeval tv{static_cast<time_t>(snapshot.requestedEpoch), 0};
    settimeofday(&tv, nullptr);
    if (rtcPresent)
      rtc.adjust(DateTime(snapshot.requestedEpoch));
  }
  updateTime(settings.offset);
  updateFocusTimer(focusTimer, now);
  const uint32_t currentRoutineDay = routineDayKey(localTime);
  advanceRoutineDay(routineBoard, currentRoutineDay);
  // Ring once for a new daytime alert, then stop after 250 milliseconds or when
  // it expires.
  static String lastAlertId;
  static uint32_t buzzerStarted = 0;
  static bool buzzing = false;
  const bool day = localTime.valid && !isNight(localTime.hour, settings.nightStart, settings.nightEnd);
  if (settings.buzzer && !keypadMuted && day && activeAlert(snapshot.alert, now) && !buzzing && lastAlertId != snapshot.alert.id)
  {
    lastAlertId = snapshot.alert.id;
    buzzerStarted = now;
    buzzing = true;
    digitalWrite(pins::BUZZER, HIGH);
  }
  if (buzzing && (keypadMuted || now - buzzerStarted >= 250 || !day || !activeAlert(snapshot.alert, now)))
  {
    digitalWrite(pins::BUZZER, LOW);
    buzzing = false;
  }
  // Render only after the panel driver reported successful initialization.
  if (snapshot.panelReady)
  {
    const uint8_t factors[] = {100, 50, 25, 10};
    const uint8_t requested = calibrationPreview ? previewBrightness : brightness(snapshot);
    const uint8_t level = applyBrightnessCaps(requested, 255, 200, 255, factors[keypadBrightness]);
    if (level != snapshot.brightness)
    {
      display.setBrightness(level);
      lock();
      shared.brightness = level;
      unlock();
    }
    if (showStartup(snapshot, now))
    {
      delay(20);
      return;
    }
    // Widgets see only this cached local copy; none starts a provider
    // operation.
    screenView.localTime = localTime;
    screenView.utcEpoch = static_cast<int64_t>(time(nullptr));
    screenView.utcTime = LocalTime{};
    if (localTime.valid)
      utcToLocal(screenView.utcEpoch, TimeZoneRule{}, screenView.utcTime);
    screenView.sensorValid = std::isfinite(snapshot.temperature) && std::isfinite(snapshot.humidity);
    screenView.temperatureC = snapshot.temperature;
    screenView.humidityPercent = snapshot.humidity;
    screenView.pressureValid = std::isfinite(snapshot.pressure);
    screenView.pressureHpa = snapshot.pressure;
    screenView.history.sample(screenView.sensorValid, snapshot.temperature, screenView.pressureValid, snapshot.pressure, now);
    screenView.weatherValid = snapshot.weather.valid;
    screenView.weatherConfigured = settings.location;
    screenView.weatherOffline = !snapshot.connected;
    screenView.weatherStale = snapshot.weather.valid && !isFresh(snapshot.weather.valid, now, snapshot.weather.received, 2700000);
    screenView.weatherC = snapshot.weather.value;
    screenView.clockWeather = weatherPreview >= 0 ? static_cast<uint8_t>(weatherPreview) : (screenView.weatherValid && !screenView.weatherStale ? snapshot.clockWeather : 0);
    screenView.quakeValid = snapshot.quakes.valid;
    screenView.quakeConfigured = settings.location;
    screenView.quakeOffline = !snapshot.connected;
    screenView.quakeStale = snapshot.quakes.valid && !isFresh(snapshot.quakes.valid, now, snapshot.quakes.received, 2700000);
    screenView.quakeFound = snapshot.quakes.count > 0;
    screenView.quakeMagnitude = snapshot.quakes.value;
    screenView.alertValid = snapshot.alert.valid;
    screenView.alertConfigured = settings.alertURL.length() > 0;
    screenView.alertOffline = !snapshot.connected;
    screenView.alertActive = activeAlert(snapshot.alert, now);
    screenView.alertStale = snapshot.alert.valid && !isFresh(snapshot.alert.valid, now, snapshot.alert.received, 900000);
    std::strncpy(screenView.alertTitle, snapshot.alert.title, sizeof(screenView.alertTitle) - 1);
    std::strncpy(screenView.message, settings.message.c_str(), sizeof(screenView.message) - 1);
    screenView.focusConfigured = focusTimer.configured;
    screenView.focusRunning = focusTimer.running;
    screenView.focusRemainingSeconds = focusTimer.remainingSeconds;
    screenView.focusDurationSeconds = focusDurationSeconds();
    screenView.eventConfigured = localEvent.configured;
    screenView.eventTargetUtc = localEvent.targetUtc;
    std::snprintf(screenView.eventLabel, sizeof(screenView.eventLabel), "%s", localEvent.label);
    // Show the first unfinished routine slot, or ALL DONE once none is left.
    screenView.routineDayKey = currentRoutineDay;
    screenView.routineConfigured = false;
    screenView.routineCount = screenView.routineDone = 0;
    screenView.routineComplete = false;
    for (size_t i = 0; i < 8; ++i)
    {
      if (!routineBoard.enabled[i])
        continue;
      ++screenView.routineCount;
      if (routineBoard.completed[i])
        ++screenView.routineDone;
      if (screenView.routineConfigured && !screenView.routineComplete)
        continue; // Keep counting, but keep the first unfinished label.
      screenView.routineConfigured = true;
      screenView.routineComplete = routineBoard.completed[i];
      std::snprintf(screenView.routineLabel, sizeof(screenView.routineLabel), "%s", routineBoard.completed[i] ? "ALL DONE" : routineBoard.labels[i]);
    }
    // A new active alert interrupts a paused preview and skips the slide.
    static char shownAlert[sizeof(snapshot.alert.id)]{};
    if (!screenView.alertActive)
      shownAlert[0] = '\0';
    else if (std::strcmp(shownAlert, snapshot.alert.id) != 0)
    {
      scheduler.pauseRotation(false, now);
      showScreen(ScreenId::DisasterAlert, now);
      std::snprintf(shownAlert, sizeof(shownAlert), "%s", snapshot.alert.id);
    }
    scheduler.tick(now);
  }
  delay(20);
}
