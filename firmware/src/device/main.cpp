#include <Arduino.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <RTClib.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include "Pins.h"
#include "radar/BasicWidgets.h"
#include "radar/DashboardPolicy.h"
#include "radar/Graphics.h"
#include "radar/Scheduler.h"

using namespace radar;

// OpenRadar's own data types. These types describe app settings and data,
// unlike library types such as String, Preferences, DHT, and WebServer.

// A struct groups related data into a type. Its members are public by default.
// Holds settings saved in flash and used by the dashboard and network task.
struct Settings
{
    String ssid, password, message, weatherCA, quakeCA, alertURL, alertCA;
    float latitude = 0, longitude = 0;
    bool panel = false, automatic = true, location = false, buzzer = false;
    uint8_t day = 64, night = 8, nightStart = 22, nightEnd = 6;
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
    Alert alert;
    float temperature = NAN, humidity = NAN, lux = NAN;
    bool rtc = false, connected = false;
    uint8_t brightness = 0;
    uint32_t requestedEpoch = 0;
    bool panelReady = false;
};

// App state shared by the display loop and network task.
Shared shared;
Settings settings;
SemaphoreHandle_t sharedLock;

// Arduino and ESP-IDF services used for storage and the local web page.
Preferences prefs;
WebServer server(80);
String adminPassword, csrf;

// Physical hardware objects and their current detection or timing state.
DHT dht(pins::DHT, DHT11);              // Room temperature and humidity sensor.
RTC_DS3231 rtc;                         // Real-time clock connected over I2C.
MatrixPanel_I2S_DMA *matrix = nullptr;  // HUB75 matrix driver, created during startup.
bool rtcPresent = false;                // True when the DS3231 responds on I2C.
bool lightPresent = false;              // True when the I2C light sensor responds.
bool rtcSynced = false;                 // Tracks whether network time reached the RTC.
uint32_t lastSensor = 0, lastLight = 0; // Last sample times, in milliseconds.
bool keypadMuted = false;               // Keypad mute lasts until restart.
uint8_t keypadBrightness = 0;           // Four temporary brightness levels.
volatile bool keypadInterruptPending = true;

// Cached display time, updated from the system clock.
LocalTime localTime;

// Lock shared data so another task cannot change it during a read or write.
void lock() { xSemaphoreTake(sharedLock, portMAX_DELAY); }
// Release the shared-data lock so the other task can continue.
void unlock() { xSemaphoreGive(sharedLock); }

// Keep the display blank while the ESP32 configures its output pins.
void blankDisplay()
{
    // Set each output level before enabling its pin to avoid a startup pulse.
    gpio_set_level(GPIO_NUM_12, 0);
    gpio_set_direction(GPIO_NUM_12, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_13, 1);
    gpio_set_direction(GPIO_NUM_13, GPIO_MODE_OUTPUT);
}

// Adapt the HUB75 library to the small display interface used by dashboard widgets.
// ': public Display' inherits its interface; final prevents further inheritance.
class MatrixDisplay final : public Display
{
public:
    // override checks that these methods match virtual methods in Display.
    // const means these methods do not modify this object's members.
    // Report the physical matrix size to the drawing code.
    uint16_t width() const override { return 64; }
    uint16_t height() const override { return 32; }
    // Draw only pixels that fall inside the matrix bounds.
    void pixel(int x, int y, uint16_t value) override
    {
        if (matrix && x >= 0 && x < 64 && y >= 0 && y < 32)
        {
            matrix->drawPixel(x, y, value); // '->' calls a member through a pointer.
        }
    }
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
            matrix->flipDMABuffer();
        }
    }
} display;

// Configure the matrix driver and release the external buffer only after setup succeeds.
bool startDisplay()
{
    // Match library signal order to the board's verified GPIO assignments.
    HUB75_I2S_CFG::i2s_pins gpio =
        {
            pins::R1, pins::G1, pins::BLUE1, pins::R2, pins::G2, pins::BLUE2,
            pins::A, pins::B, pins::C, pins::D, -1, pins::LAT, pins::OE, pins::CLK};
    // Create a 64 by 32, single-panel HUB75 configuration.
    HUB75_I2S_CFG config(64, 32, 1, gpio);
    // Use two buffers so drawing can happen away from the currently visible frame.
    config.double_buff = true;
    matrix = new MatrixPanel_I2S_DMA(config);
    // Leave the panel blank if driver initialization fails.
    if (!matrix->begin())
    {
        blankDisplay();
        matrix = nullptr;
        return false;
    }
    // Clear both buffers before enabling the external level-converter buffer.
    matrix->setBrightness8(0);
    matrix->clearScreen();
    matrix->flipDMABuffer();
    matrix->clearScreen();
    matrix->flipDMABuffer();
    // The display is initialized, so the external buffer can now pass signals.
    digitalWrite(pins::ENABLE, HIGH);
    return true;
}

// Read saved JSON settings from nonvolatile storage, using defaults on invalid data.
Settings loadSettings()
{
    // Start with safe defaults, then check that stored data has a reasonable size.
    Settings s;
    JsonDocument doc;
    const size_t length = prefs.getBytesLength("settings");
    if (!length || length > 15000)
        return s;
    std::unique_ptr<char[]> buffer(new char[length]);
    if (prefs.getBytes("settings", buffer.get(), length) != length || deserializeJson(doc, buffer.get(), length))
        return s;
    // Copy saved values into the settings structure, with defaults for missing keys.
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
    return s;
}

// Convert settings to JSON and store them in the ESP32's nonvolatile preferences.
bool saveSettings(const Settings &s)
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
    String encoded;
    serializeJson(doc, encoded);
    return prefs.putBytes("settings", encoded.c_str(), encoded.length()) == encoded.length();
}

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

// Require the local administrator login before serving settings or accepting changes.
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
    // Take a copy while locked so page formatting does not hold up the display task.
    lock();
    const Shared snapshot = shared;
    unlock();
    const Settings &s = settings;
    String body = "<!doctype html><meta name='viewport' content='width=device-width'><title>OpenRadar</title>"
                  "<h1>OpenRadar</h1><p>Settings are stored on this device. Save restarts device.</p>";
    body += String("<p>Panel: ") + (snapshot.panelReady ? "ready" : "blank") +
            " | RTC: " + (snapshot.rtc ? "present" : "missing") +
            " | Wi-Fi: " + (snapshot.connected ? "connected" : "offline") + "</p>";
    body += String("<p>Room temperature: ") + snapshot.temperature + " C | Humidity: " +
            snapshot.humidity + "% | Light: " + snapshot.lux + " lx | Brightness: " +
            snapshot.brightness + "</p>";
    body += "<form method='post' action='/settings'><input type='hidden' name='csrf' value='" + csrf + "'>";
    body += checkbox("panel", s.panel);
    body += "<p>Enable panel only after verifying connector, JP2 and 1/16 scan.</p>";
    body += field("ssid", s.ssid);
    body += "<label>Wi-Fi password <input type='password' name='password' placeholder='leave blank to retain'></label><br>";
    body += checkbox("automatic", s.automatic);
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
    body += "<p>Enter current root CA PEM certificates for optional HTTPS feeds.</p>";
    body += "<label>Open-Meteo CA<br><textarea name='weatherCA' rows='6' cols='40'>" + html(s.weatherCA) + "</textarea></label><br>";
    body += "<label>USGS CA<br><textarea name='quakeCA' rows='6' cols='40'>" + html(s.quakeCA) + "</textarea></label><br>";
    body += field("alertURL", s.alertURL);
    body += "<label>Alert feed CA<br><textarea name='alertCA' rows='6' cols='40'>" + html(s.alertCA) + "</textarea></label><br>";
    body += "<button>Save</button></form>";
    body += "<form method='post' action='/clock'><input type='hidden' name='csrf' value='" + csrf + "'><label>Set UTC Unix seconds <input name='epoch'></label><button>Set clock</button></form>";
    server.send(200, "text/html", body);
}

// Escape the setting before adding it to a form control.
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

bool restarting = false;
// Validate and save submitted settings, then restart to apply network changes.
void updateSettings()
{
    if (!authenticated())
        return;
    // Require the per-boot token to protect form submissions from cross-site requests.
    if (server.arg("csrf") != csrf)
    {
        server.send(403, "text/plain", "Invalid token");
        return;
    }
    lock();
    Settings s = settings;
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
    // Reject values that exceed storage limits or fall outside supported ranges.
    if (s.ssid.length() > 32 || s.password.length() > 63 || s.message.length() > 100 ||
        s.weatherCA.length() > 4096 || s.quakeCA.length() > 4096 || s.alertCA.length() > 4096 ||
        s.alertURL.length() > 256 || (s.alertURL.length() && !s.alertURL.startsWith("https://")) ||
        !readInteger("day", 1, 128, day) || !readInteger("night", 0, day, night) ||
        !readInteger("nightStart", 0, 23, start) || !readInteger("nightEnd", 0, 23, end) ||
        !readInteger("offset", -720, 840, s.offset) ||
        !readNumber("latitude", -90, 90, s.latitude) || !readNumber("longitude", -180, 180, s.longitude))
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
    restarting = true;
}

// Queue a valid UTC timestamp for the main loop to apply to the system clock and RTC.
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

// Fetch JSON over verified HTTPS and parse only fields requested by the caller.
bool getJson(const String &url, const String &ca, JsonDocument &doc, JsonDocument &filter)
{
    // Require a configured root certificate, an active Wi-Fi connection, and valid time.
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
void refreshWeather(const Settings &s)
{
    JsonDocument doc, filter;
    filter["current"]["temperature_2m"] = true;
    String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(s.latitude, 5) +
                 "&longitude=" + String(s.longitude, 5) + "&current=temperature_2m";
    if (!getJson(url, s.weatherCA, doc, filter) || !doc["current"]["temperature_2m"].is<float>())
    {
        return;
    }
    lock();
    shared.weather = Feed{true, static_cast<uint32_t>(millis()), doc["current"]["temperature_2m"].as<float>(), 0};
    unlock();
}

// Read recent nearby earthquakes and keep the largest event and event count.
void refreshQuakes(const Settings &s)
{
    JsonDocument doc, filter;
    filter["metadata"]["count"] = true;
    filter["features"][0]["properties"]["mag"] = true;
    time_t yesterday = time(nullptr) - 86400;
    struct tm date;
    gmtime_r(&yesterday, &date);
    char start[24];
    strftime(start, sizeof(start), "%Y-%m-%dT%H:%M:%S", &date);
    String url = "https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&latitude=" +
                 String(s.latitude, 5) + "&longitude=" + String(s.longitude, 5) +
                 "&maxradiuskm=250&minmagnitude=4&limit=10&orderby=magnitude&starttime=" + start;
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

// Read an optional user-configured alert feed and discard malformed or expired alerts.
void refreshAlerts(const Settings &s)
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

// Treat an alert as active only when it is recent, unexpired, and system time is valid.
bool activeAlert(const Alert &alert, uint32_t now)
{
    return isFresh(alert.valid, now, alert.received, 900000) && alert.active && time(nullptr) >= 1700000000 && alert.expires > time(nullptr);
}

// Run Wi-Fi, the local web server, and remote data polling away from display rendering.
void networkTask(void *)
{
    const Settings &config = settings;
    // Start setup access point and reconnect automatically to the configured Wi-Fi network.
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
        // Apply a requested restart only after turning off buffer and buzzer outputs.
        if (restarting)
        {
            delay(250);
            digitalWrite(pins::ENABLE, LOW);
            digitalWrite(pins::BUZZER, LOW);
            ESP.restart();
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

// Poll the DHT11 every five seconds and the light sensor every second.
void updateSensors(uint32_t now)
{
    if (now - lastSensor >= 5000)
    {
        lastSensor = now;
        const float temperature = dht.readTemperature(), humidity = dht.readHumidity();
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

// Convert system UTC time into the configured local clock fields and sync the RTC once.
void updateTime(int offset)
{
    time_t epoch = time(nullptr);
    if (rtcPresent && !rtcSynced && epoch >= 1700000000 && sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
    {
        rtc.adjust(DateTime(static_cast<uint32_t>(epoch)));
        rtcSynced = true;
    }
    localTime.valid = epoch >= 1700000000;
    if (!localTime.valid)
        return;
    epoch += offset * 60;
    struct tm value;
    gmtime_r(&epoch, &value);
    localTime.hour = value.tm_hour;
    localTime.minute = value.tm_min;
    localTime.second = value.tm_sec;
    localTime.weekday = value.tm_wday;
    localTime.day = value.tm_mday;
    localTime.month = value.tm_mon + 1;
    localTime.year = value.tm_year + 1900;
}

// Choose night brightness, fixed daytime brightness, or a lux-based daytime level.
uint8_t brightness(const Shared &s)
{
    const Settings &c = settings;
    if (!localTime.valid)
        return c.night;
    if (isNight(localTime.hour, c.nightStart, c.nightEnd))
        return c.night;
    if (!c.automatic || !std::isfinite(s.lux))
        return c.day;
    return static_cast<uint8_t>(c.night + (c.day - c.night) * fminf(s.lux / 300.0f, 1));
}

// OpenRadar dashboard types. Kind selects a screen, and DashboardWidget
// draws app-specific screens using project types from include/radar.
enum class Kind
{
    Sensor,
    Weather,
    Quake,
    Alert,
    Message,
    Graphics
};
// Draw one dashboard page based on its selected content type.
class DashboardWidget final : public Widget
{
public:
    explicit DashboardWidget(Kind kind) : kind_(kind) {}
    // Copy shared feed data safely before drawing the selected page.
    uint32_t render(Canvas &canvas, uint32_t now) override
    {
        lock();
        const Shared s = shared;
        unlock();
        char value[20];
        // Each case draws one page and chooses how soon the scheduler should redraw it.
        switch (kind_)
        {
        case Kind::Sensor:
            centerText(canvas, 2, "ROOM", color::mint);
            if (std::isfinite(s.temperature) && std::isfinite(s.humidity))
            {
                snprintf(value, sizeof(value), "%.0f C", s.temperature);
                centerText(canvas, 11, value, color::white, 2);
                snprintf(value, sizeof(value), "RH %.0f%%", s.humidity);
                centerText(canvas, 25, value, color::mint);
            }
            else
                centerText(canvas, 14, "NO SENSOR", color::amber);
            break;
        case Kind::Weather:
            centerText(canvas, 2, "WEATHER", color::mint);
            if (isFresh(s.weather.valid, now, s.weather.received, 2700000))
            {
                snprintf(value, sizeof(value), "%.0f C", s.weather.value);
                centerText(canvas, 12, value, color::white, 2);
            }
            else
                centerText(canvas, 14, s.weather.valid ? "STALE" : "NO DATA", color::amber);
            break;
        case Kind::Quake:
            centerText(canvas, 2, "QUAKES 24H", color::amber);
            if (!isFresh(s.quakes.valid, now, s.quakes.received, 2700000))
            {
                centerText(canvas, 14, s.quakes.valid ? "STALE" : "NO DATA", color::amber);
            }
            else if (s.quakes.count)
            {
                snprintf(value, sizeof(value), "M %.1f", s.quakes.value);
                centerText(canvas, 11, value, color::amber, 2);
                centerText(canvas, 25, "250 KM", color::white);
            }
            else
                centerText(canvas, 14, "NONE FOUND", color::mint);
            break;
        case Kind::Alert:
            centerText(canvas, 2, "ALERT", color::amber);
            if (activeAlert(s.alert, now))
            {
                const int w = textWidth(s.alert.title);
                const int x = w <= 64 ? (64 - w) / 2 : 64 - int(now / 100 % (w + 64));
                drawText(canvas, x, 14, s.alert.title, color::white);
            }
            else
                centerText(canvas, 14, isFresh(s.alert.valid, now, s.alert.received, 900000) ? "NO ACTIVE" : "NO DATA", color::amber);
            return 100;
        case Kind::Message:
            centerText(canvas, 2, "MESSAGE", color::mint);
            if (settings.message.length())
            {
                const int width = textWidth(settings.message.c_str());
                const int x = width <= 64 ? (64 - width) / 2 : 64 - int(now / 100 % (width + 64));
                drawText(canvas, x, 14, settings.message.c_str(), color::white);
            }
            return 100;
        case Kind::Graphics:
            for (int i = 0; i < 8; ++i)
                fillRect(canvas, 2 + i * 8, 24 - (i + 1) * 2, 5, (i + 1) * 2, color::mint);
            centerText(canvas, 2, "OPENRADAR", color::white);
            break;
        }
        return 1000;
    }

private:
    Kind kind_;
};

// Create the reusable clock, calendar, and rotating dashboard pages.
ClockWidget clockWidget(localTime);
CalendarWidget calendarWidget(localTime);
DashboardWidget sensorWidget(Kind::Sensor), weatherWidget(Kind::Weather), quakeWidget(Kind::Quake),
    alertWidget(Kind::Alert), messageWidget(Kind::Message), graphicsWidget(Kind::Graphics);
// Define startup as blank, then rotate through the clock and enabled information pages.
Screen screens[] = {{&clockWidget, 10000, true}, {&calendarWidget, 10000, true}, {&sensorWidget, 10000, true}, {&weatherWidget, 5000, true}, {&quakeWidget, 5000, true}, {&alertWidget, 10000, true}, {&messageWidget, 10000, true}, {&graphicsWidget, 5000, true}};
Scheduler scheduler(display, screens, sizeof(screens) / sizeof(screens[0]));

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
    for (int row = 0; row < 2; ++row) {
        if (!keypadWrite(static_cast<uint8_t>(0xff & ~(1u << row)))) return -2;
        if (Wire.requestFrom(static_cast<uint8_t>(pins::KEYPAD_ADDRESS), uint8_t(1)) != 1) return -2;
        uint8_t value = Wire.read();
        for (int col = 0; col < 2; ++col) {
            if (!(value & (1u << (col + 2)))) {
                if (pressed != -1) return -2;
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
    if (!keypadInterruptPending && candidate == -1 && stable == -1 &&
        now - lastRecovery < 5000) return;
    if (now - lastScan < 50) return;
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
    if (ready && digitalRead(pins::KEYPAD_INTERRUPT) == LOW) keypadInterruptPending = true;
    if (!ready) key = -2;
    if (key == -2) key = -1;
    if (key != candidate) {
        candidate = key;
        changedAt = now;
    }
    if (candidate == stable || now - changedAt < 50) return;
    stable = candidate;
    switch (stable) {
        case 0: scheduler.next(now); break;
        case 1: scheduler.previous(now); break;
        case 2: keypadBrightness = (keypadBrightness + 1) % 4; break;
        case 3: keypadMuted = !keypadMuted; break;
    }
}

void setup()
{
    // Force safe output levels before starting libraries or other peripherals.
    blankDisplay();
    // Preload LOW before making the buzzer pin an output.
    gpio_set_level(GPIO_NUM_2, 0);
    gpio_set_direction(GPIO_NUM_2, GPIO_MODE_OUTPUT);
    // Start diagnostics and report chip, reset, flash, and display DMA memory details.
    Serial.begin(115200);
    Serial.printf("\nOpenRadar | %s rev %u | flash %u | reset %d\n", ESP.getChipModel(),
                  ESP.getChipRevision(), ESP.getFlashChipSize(), int(esp_reset_reason()));
    Serial.printf("DMA free %u | largest %u\n", heap_caps_get_free_size(MALLOC_CAP_DMA),
                  heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
    // Create task synchronization and open persistent settings storage.
    sharedLock = xSemaphoreCreateMutex();
    if (!sharedLock || !prefs.begin("openradar", false))
        return;
    // Load saved settings or create a fresh random administrator password.
    settings = loadSettings();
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
    // Keep matrix output disabled unless the user has enabled it after hardware checks.
    if (settings.panel)
        shared.panelReady = startDisplay();
    // Start I2C and probe RTC and light sensor without requiring either device to exist.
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
    dht.begin();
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
    // Update readings, then copy shared state for this display-loop pass.
    const uint32_t now = millis();
    updateSensors(now);
    updateKeypad(now);
    lock();
    const Shared snapshot = shared;
    shared.requestedEpoch = 0;
    unlock();
    // Apply a clock change requested from the web page to system time and the RTC.
    if (snapshot.requestedEpoch)
    {
        const timeval tv{static_cast<time_t>(snapshot.requestedEpoch), 0};
        settimeofday(&tv, nullptr);
        if (rtcPresent)
            rtc.adjust(DateTime(snapshot.requestedEpoch));
    }
    updateTime(settings.offset);
    // Ring once for a new daytime alert, then stop after 250 milliseconds or when it expires.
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
        const uint8_t level = (brightness(snapshot) * factors[keypadBrightness]) / 100;
        if (level != snapshot.brightness)
        {
            display.setBrightness(level);
            lock();
            shared.brightness = level;
            unlock();
        }
        screens[5].enabled = settings.alertURL.length() > 0;
        screens[6].enabled = settings.message.length() > 0;
        scheduler.tick(now);
    }
    delay(20);
}
