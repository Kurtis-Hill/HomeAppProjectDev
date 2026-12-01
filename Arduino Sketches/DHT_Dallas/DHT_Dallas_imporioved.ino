#include <Arduino.h>
#include <Adafruit_Sensor.h>
#include <FS.h>

#include <ESP8266WiFi.h>
#include <WiFiClient.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WebServer.h>

#include <ArduinoJson.h>

#include <OneWire.h>
#include <DallasTemperature.h>

#include <DHT.h>

#include <Wire.h>

#include "Adafruit_SHT31.h"

// Build environment: set ENV to ENV_DEV for serial logging, ENV_PROD for none
#define ENV_DEV 1
#define ENV_PROD 2
#define ENV ENV_DEV

// In prod the log calls compile to nothing, so the strings don't take up
// memory and the loop isn't slowed down waiting on the serial port
#if ENV == ENV_DEV
  #define LOG_BEGIN(baud) Serial.begin(baud)
  #define LOG_PRINT(...) Serial.print(__VA_ARGS__)
  #define LOG_PRINTLN(...) Serial.println(__VA_ARGS__)
  #define LOG_PRINTF(...) Serial.printf(__VA_ARGS__)
  #define LOG_WIFI_DIAG() WiFi.printDiag(Serial)
#else
  #define LOG_BEGIN(baud) do {} while (0)
  #define LOG_PRINT(...) do {} while (0)
  #define LOG_PRINTLN(...) do {} while (0)
  #define LOG_PRINTF(...) do {} while (0)
  #define LOG_WIFI_DIAG() do {} while (0)
#endif

// Used when a sensor's saved settings don't include a reading interval
#define DEFAULT_READING_INTERVAL 60000UL

#define MICRO_ESP_SERIAL 115200
#define NODE_MCU_SERIAL 9600

// ESP8266-01
//#define DEVICE_SERIAL MICRO_ESP_SERIAL
#define DEVICE_SERIAL NODE_MCU_SERIAL

// Over-the-air updates: NodeMCU builds only. ESP-01s (1 MB flash) don't have room
// for two copies of the sketch, so OTA is left out of their builds entirely
#if DEVICE_SERIAL == NODE_MCU_SERIAL
  #define OTA_ENABLED 1
  #include <ArduinoOTA.h>
  #define OTA_HOSTNAME "homeapp-fish-tank" // how the device appears under Tools > Port
  #define OTA_PASSWORD "homeapp123321"          // asked for on every upload
#else
  #define OTA_ENABLED 0
#endif


//Web bits
// Test
//#define HOMEAPP_HOST "https://192.168.1.158"
//#define HOMEAPP_HOST "https://192.168.1.230"
// Prod
#define HOMEAPP_HOST "https://klh19901017.asuscomm.com"
#define HOMEAPP_URL "HomeApp"
#define HOMEAPP_PORT "8101"

#define HOMEAPP_LOGIN "api/device/login_check"
#define HOMEAPP_REFRESH_TOKEN "api/device/token/refresh"
#define HOMEAPP_IP_UPDATE "api/device/ipupdate"
#define HOME_APP_CURRENT_READING "api/device/esp/update/current-reading"
#define HOME_APP_REGISTER_DEVICE "api/device/register"

#define EXTERNAL_IP_URL "http://api.ipify.org/?format=json"

const char fingerprint[] PROGMEM = "60ee151bee994d6ca826a69abce1e724173721ca";

char ipAddress[16];
char publicIpAddress[16] = "";
// Keep retrying the public IP lookup, but only every few minutes
#define PUBLIC_IP_RETRY_INTERVAL 300000UL
unsigned long lastPublicIpAttemptAt = 0;
char token[512];
char refreshToken[512];
bool deviceRegistered = false;

// Timers store when something last happened (0 = never) and compare elapsed time,
// which keeps working when millis() wraps back to 0 after ~49.7 days
#define WIFI_RETRY_INTERVAL 60000UL
#define IP_UPDATE_INTERVAL 3600000UL
unsigned long lastWifiAttemptAt = 0;
unsigned long lastIpUpdateAt = 0;

bool isDue(unsigned long lastAt, unsigned long interval, unsigned long now) {
  return lastAt == 0 || now - lastAt >= interval;
}

unsigned long msUntilDue(unsigned long lastAt, unsigned long interval, unsigned long now) {
  return isDue(lastAt, interval, now) ? 0UL : interval - (now - lastAt);
}

bool deviceLoggedIn = false;

// Access ponint network bits
#define ACCESSPOINT_SSID "HomeApp-D-A-D-AP"
#define ACCESSPOINT_PASSWORD "HomeApp1234"

ESP8266WebServer server;
IPAddress local_ip(192, 168, 1, 254);
IPAddress gateway(192, 168, 1, 1);
IPAddress netmask(255, 255, 255, 0);

//LEDS
#define DEVICE_ON_LED_PIN 16
#define WIFI_OFF_LED_PIN 0

#define DEVICE_LED_PIN_SANCTIONED 2

int ledPins[DEVICE_LED_PIN_SANCTIONED] = {WIFI_OFF_LED_PIN, DEVICE_ON_LED_PIN};

#define SENSOR_NAME_MAX_LENGTH 25

// DHT
#define DHTNAME "Dht"
#define DHTS_ASSINGED_TO_DEVICE 1
#define DHTTYPE DHT22
DHT* dhtSensors[DHTS_ASSINGED_TO_DEVICE];

struct DhtSensor {
  char sensorName[DHTS_ASSINGED_TO_DEVICE][SENSOR_NAME_MAX_LENGTH];
//  char*[DHTS_ASSINGED_TO_DEVICE] sensorName;
  float tempReading[DHTS_ASSINGED_TO_DEVICE];
  float humidReading[DHTS_ASSINGED_TO_DEVICE];
  unsigned long interval[DHTS_ASSINGED_TO_DEVICE];
  unsigned long lastSentAt[DHTS_ASSINGED_TO_DEVICE];
  int pinNumber[DHTS_ASSINGED_TO_DEVICE];
  int failedReads[DHTS_ASSINGED_TO_DEVICE];
  int sensorCount = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
DhtSensor dhtSensor;

// DHT22s can lock up after hours of running (often from relay switching noise);
// after this many failed reads in a row the sensor is reset
#define DHT_MAX_FAILED_READS 5
#define DHT_RETRY_INTERVAL 5000UL

// Dallas
#define DALLASNNAME "Dallas"
#define MAX_DALLAS_SENSORS 3

// No pin until the Dallas settings are loaded, so it doesn't claim GPIO0 (the WiFi LED)
OneWire oneWire;
DallasTemperature sensors(&oneWire);

// Remembers which physical sensor (by its built-in address) belongs to which name,
// so names don't swap if the order on the wire changes
#define DALLAS_MAP_PATH "/dallas_map.json"

//Dallas Bus Temperature
struct DallasTempData {
  char sensorName[MAX_DALLAS_SENSORS][SENSOR_NAME_MAX_LENGTH];
  DeviceAddress address[MAX_DALLAS_SENSORS];
  bool hasAddress[MAX_DALLAS_SENSORS];
  float tempReading[MAX_DALLAS_SENSORS];
  unsigned long lastSentAt[MAX_DALLAS_SENSORS];
  unsigned long interval[MAX_DALLAS_SENSORS];
  int nameCount = 0;   // names in the settings
  int sensorCount = 0; // names matched to a sensor on the wire
  int pinNumber = -1;
  bool conversionPending = false;
  unsigned long conversionStartedAt = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
DallasTempData dallasTempData;

//Relay
#define RELAYNAME "GenericRelay"
#define MAX_RELAYS 8
struct RelayData {
  char sensorName[MAX_RELAYS][SENSOR_NAME_MAX_LENGTH];
//  char*[MAX_RELAYS] sensorName;
  bool currentReading[MAX_RELAYS];
  int pinNumber[MAX_RELAYS] = {-1, -1, -1, -1, -1, -1, -1, -1};
  unsigned long lastSentAt[MAX_RELAYS];
  unsigned long interval[MAX_RELAYS];
  int sensorCount = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
RelayData relayData;

// Last on/off state of each relay, by name, so it survives a restart
#define RELAY_STATE_PATH "/relay_state.json"

#define LDRNAME "Ldr"
#define MAX_LDRS 1

struct LdrData {
  char sensorName[MAX_LDRS][SENSOR_NAME_MAX_LENGTH];
//  char*[MAX_LDRS] sensorName;
  int currentReading[MAX_LDRS];
  unsigned long lastSentAt[MAX_LDRS];
  unsigned long interval[MAX_LDRS];
  int pinNumber[MAX_LDRS];
  int sensorCount = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
LdrData ldrData;

#define SHTNAME "Sht"
#define MAX_SHTS 1
Adafruit_SHT31* sht31[MAX_SHTS];

struct ShtData {
  char sensorName[MAX_SHTS][SENSOR_NAME_MAX_LENGTH];
  float tempReading[MAX_SHTS];
  float humidReading[MAX_SHTS];
  unsigned long lastSentAt[MAX_SHTS];
  unsigned long interval[MAX_SHTS];
  int sensorCount = 0;
  int pinNumber[MAX_SHTS];
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;  
};
ShtData shtData;

// How long to wait before retrying setup of a sensor that wasn't found
#define SENSOR_SETUP_RETRY_INTERVAL 30000UL
unsigned long shtLastSetupAttempt = 0;
unsigned long dallasLastSetupAttempt = 0;
unsigned long dhtLastSetupAttempt = 0;
unsigned long relayLastSetupAttempt = 0;
unsigned long ldrLastSetupAttempt = 0;

// Pause between login/register attempts so a down server isn't hammered every loop
#define LOGIN_RETRY_INTERVAL 30000UL
unsigned long lastLoginAttemptAt = 0;

// Free memory check: restart before memory gets too low for HTTPS to work
#define HEAP_CHECK_INTERVAL 60000UL
#define LOW_HEAP_THRESHOLD 8192
unsigned long lastHeapCheckAt = 0;

bool pinUsedBySensor(int pin) {
  if (dallasTempData.pinNumber == pin) return true;
  for (int i = 0; i < dhtSensor.sensorCount; ++i) {
    if (dhtSensor.pinNumber[i] == pin) return true;
  }
  for (int i = 0; i < MAX_RELAYS; ++i) {
    if (relayData.pinNumber[i] == pin) return true;
  }
  return false;
}

// The WiFi LED shares GPIO0; leave the pin alone if a sensor is wired to it
void setWifiLed(int state) {
  if (pinUsedBySensor(WIFI_OFF_LED_PIN)) {
    return;
  }
  digitalWrite(WIFI_OFF_LED_PIN, state);
}

const char* deviceSpiffs[] = {"dallas", "dht", "relay", "ldr", "sht"};

// ============================================================
// Web configuration page (AP mode)
// Served from flash rather than SPIFFS so older devices without
// an uploaded data/index.html still get the page
// ============================================================
const char webpage[] PROGMEM = R"=====(
<html>
  <body>
    <div id="background-wrap">
        <div class="bubble x1"></div>
        <div class="bubble x2"></div>
        <div class="bubble x3"></div>
        <div class="bubble x4"></div>
        <div class="bubble x5"></div>
        <div class="bubble x6"></div>
        <div class="bubble x7"></div>
        <div class="bubble x8"></div>
        <div class="bubble x9"></div>
        <div class="bubble x10"></div>
    </div>
    <form onsubmit="saveWifiSettings(); return false;">
      <div class="Form-style">
        <h3>Enter Your Wifi Credentials Remeber To Use a 2.4GHZ Signal</h3>
        <a style="font-size:0.65em;" href=""id="help">Help</a>
        <br>
        <br>
        <label for="ssid">SSID/Network Name</label>
        <br>
        <input type="text" value="" id="ssid" placeholder= "Enter Network SSID"/>
      </div>
      <div class="Form-style">
        <label for="password">Password</label>
        <br>
        <input value="" type="password" id="password" placeholder="Enter Network Password"/>
      </div>
      <div class="button-holder">
        <button class="button" type="submit"> Save </button>
      </div>
    </form>
    <div class="button-holder">
      <button class="button-reset" type="button" onclick="resetDeviceSettings()"> Reset Device </button>
    </div>
    <h4 class="h4">Created by Kurtis Hill</h4>
  </body>
  <script>
    function resetDeviceSettings() {
      if (!confirm("This will delete all saved WiFi and sensor settings and restart the device. Continue?")) {
        return;
      }
      var xhr = new XMLHttpRequest();
      xhr.open("GET", "/reset-device", true);
      xhr.send();
      alert("Device is resetting. Reconnect to its WiFi network to set it up again.");
    }

    function saveWifiSettings() {
      var ssid = document.getElementById("ssid").value;
      var password = document.getElementById("password").value;
      if (!ssid) {
        alert("Please enter the network name");
        return;
      }

      var xhr = new XMLHttpRequest();
      xhr.onreadystatechange = function() {
        if (this.readyState == 4) {
          alert(this.status == 200 ? "Saved WiFi settings" : "Failed to save WiFi settings");
        }
      };
      xhr.open("POST", "/settings", true);
      xhr.send(JSON.stringify({wifi: {ssid: ssid, password: password}}));
    }
  </script>
  <style>
  .Form-style{
    font-size: 1.5em;
    text-align: center;
    box-sizing: border-box;
    position: relative;
    margin: 0;
    padding: 12px 20px;
    width: 100%;
    margin: 8px 0;
  }


  input {
    width: 60%;
    padding: 20px;
    margin: 10px 0;
    box-sizing: border-box;
    font-size: 0.4em;
  }

  input[type=text] {
    width: 60%;
    padding: 20px;
    margin: 10px 0;
    box-sizing: border-box;
    font-size: 0.4em;
  }

  .button, .button-reset {
    background-color: white;
    color: black;
    border-radius: 10px;
    padding: 20px 256px;
    text-align: center;
  }

  .button:hover {
    background-color: #1cc88a;
    border: none;
    color: white;
    padding: 26px 268px;
    text-align: center;
    text-decoration: none;
    display: inline-block;
    font-size: 16px;
    margin: 4px 2px;
    -webkit-transition-duration: 0.4s;
    transition-duration: 0.4s;
    cursor: pointer;
  }

  .button-reset:hover {
    background-color: #e93313;
    border: none;
    color: white;
    padding: 26px 268px;
    text-align: center;
    text-decoration: none;
    display: inline-block;
    font-size: 16px;
    margin: 4px 2px;
    -webkit-transition-duration: 0.4s;
    transition-duration: 0.4s;
    cursor: pointer;
  }

  .button-holder {
    text-align: center;
  }

  body {
    background: #00b4ff;
    color: #333;
    font: 100% Lato, Arial, Sans Serif;
    height: 100vh;
    margin: 0;
    padding: 0;
    overflow-x: hidden;
    font-family: Trebuchet MS;
  }


  #background-wrap {
    bottom: 0;
    left: 0;
    position: fixed;
    right: 0;
    top: 0;
    z-index: -1;
  }

  @keyframes animateBubble {
    0%   { margin-top: 1000px; }
    100% { margin-top: -100%; }
  }

  @keyframes sideWays {
    0%   { margin-left: 0px; }
    100% { margin-left: 50px; }
  }

  .x1  { animation: animateBubble 25s linear infinite, sideWays 2s ease-in-out infinite alternate; left: -5%;  top: 5%;  transform: scale(0.6); }
  .x2  { animation: animateBubble 20s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 5%;   top: 80%; transform: scale(0.4); }
  .x3  { animation: animateBubble 28s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 10%;  top: 40%; transform: scale(0.7); }
  .x4  { animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; left: 20%;  top: 0;   transform: scale(0.3); }
  .x5  { animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 30%;  top: 50%; transform: scale(0.5); }
  .x6  { animation: animateBubble 21s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 50%;  top: 0;   transform: scale(0.8); }
  .x7  { animation: animateBubble 20s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 65%;  top: 70%; transform: scale(0.4); }
  .x8  { animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; left: 80%;  top: 10%; transform: scale(0.3); }
  .x9  { animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 90%;  top: 50%; transform: scale(0.6); }
  .x10 { animation: animateBubble 26s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 80%;  top: 80%; transform: scale(0.3); }

  .bubble {
    border-radius: 50%;
    box-shadow: 0 20px 30px rgba(0,0,0,0.2), inset 0px 10px 30px 5px rgba(255,255,255,1);
    height: 200px;
    position: absolute;
    width: 200px;
  }

  .bubble:after {
    background: radial-gradient(ellipse at center, rgba(255,255,255,0.5) 0%, rgba(255,255,255,0) 70%);
    border-radius: 50%;
    box-shadow: inset 0 20px 30px rgba(255,255,255,0.3);
    content: "";
    height: 180px;
    left: 10px;
    position: absolute;
    width: 180px;
  }
  </style>
</html>
)=====";

void handleRoot() {
  server.send_P(200, "text/html", webpage);
}

bool setupNetworkConnection() {
  LOG_PRINTLN("Wifi connecting");
  WiFi.softAPdisconnect(true);
  WiFi.disconnect();
  
  if (connectToNetwork()) {
    return true;
  }
  createAccessPoint();
  
  return false;
}

void createAccessPoint() {
  LOG_PRINTLN("Setting up wireless access point");
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(local_ip, gateway, netmask);
  WiFi.softAP(ACCESSPOINT_SSID, ACCESSPOINT_PASSWORD);
  LOG_PRINTLN("AP MODE Activated");
  LOG_WIFI_DIAG();
}


bool connectToNetwork() {
  if(!SPIFFS.exists("/wifi.json")){
    LOG_PRINT("wifi.json not found");  
    return false;
  }
  LOG_PRINTLN("wifi spiff extits");
  
  String wifiCredentials = getSerializedSpiff("/wifi.json");
  if (wifiCredentials.length() == 0) {
    LOG_PRINTLN("no WIFI spiff data");

    return false;
  }
    
  JsonDocument wifiDoc = getDeserializedJson(wifiCredentials, 1024);

  String ssid = wifiDoc["ssid"].as<String>();
  String pass = wifiDoc["password"].as<String>();
  if (wifiDoc["ssid"].isNull()) {
    LOG_PRINTLN("No network SSID set, not attempting to connect");
    return false;
  }
  
  LOG_PRINTLN(ssid); //@DEV
  LOG_PRINTLN(pass);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);

  const unsigned long connectTimeout = 35000UL;
  unsigned long connectStartedAt = millis();
  LOG_PRINTF("Connecting to wifi with a %lu millisecond timeout\n", connectTimeout);
  while(WiFi.status() != WL_CONNECTED){
    // delay() yields to the ESP8266 background tasks; without it the watchdog resets the device
    delay(100);
    LOG_PRINT(".");
    if (millis() - connectStartedAt >= connectTimeout) {
      LOG_PRINTLN("Failed to connect to wifi network");
      break;
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    LOG_PRINTLN("Wifi connection made");
    LOG_WIFI_DIAG();
    LOG_PRINT("Network IP Address: ");
    LOG_PRINTLN(WiFi.localIP());
    LOG_PRINTLN("saved ip address");
    strlcpy(ipAddress, ipToString(WiFi.localIP()).c_str(), sizeof(ipAddress));
    LOG_PRINTLN(ipAddress);
    setWifiLed(LOW);
    return true;
  }

  LOG_PRINT("wasnt able to connect");
  setWifiLed(HIGH);
  
  return false;
}

void handleWifiReconnectionAttempt() {
  if (!SPIFFS.exists("/wifi.json")) {
    return;
  }
  if (isDue(lastWifiAttemptAt, WIFI_RETRY_INTERVAL, millis())) {
    LOG_PRINTLN("handling wifi re connection");
    bool connectionSuccess = setupNetworkConnection();

    // On success, reset so a later drop-out retries straight away
    lastWifiAttemptAt = connectionSuccess ? 0 : millis();
  }
}


// decode this json string (data) and place different parts in different spiffs, wifi and sensor data
void handleSettingsUpdate(){
  LOG_PRINTLN("Handling settings update!!!!");
  String data = server.arg("plain");

  LOG_PRINTLN("Getting derialized json data from post server args");
  JsonDocument doc = getDeserializedJson(data, 2568);

  if (doc.isNull()) {
    server.send(500, "application/json", "{\"status\":\"failed to deserialize json\"}");
    return;
  }
  
  bool wifiSuccess = true;
  bool deviceCredentialsSuccess = true;
  bool sensorDataSuccess = true;

  bool wifiChanged = false;
  bool deviceCredenatialsChanged = false;
  bool sensorDataChanged = false;


  if (!doc["wifi"].isNull()) {
    LOG_PRINTLN("Wifi credentials found in json setting values");
    wifiChanged = true;
    if (!saveWifiCredentials(doc["wifi"].as<JsonObject>())) {
      LOG_PRINTLN("No wifi crednetials saved");
      wifiSuccess = false;
    }      
  }

  if (!doc["sensorData"].isNull()) {
    LOG_PRINTLN("Sensor data found in json attempting to save data");
    sensorDataChanged = true;
    if (!saveSensorDataToSpiff(doc["sensorData"].as<JsonVariant>())) {
      LOG_PRINTLN("failed to save sensor data spiffs");
      sensorDataSuccess = false;
    }
  }

  if (!doc["deviceCredentials"].isNull()) {
    LOG_PRINTLN("Device credentials found in json attempting to save data");
    deviceCredenatialsChanged = true;
    if (!saveDeviceUserSettings(doc["deviceCredentials"].as<JsonObject>())) {
      deviceCredentialsSuccess = false;
    }  
  }
  
  LOG_PRINTLN("Finished saving credentials");
  if (wifiSuccess == true && deviceCredentialsSuccess == true && sensorDataSuccess == true) {
    LOG_PRINTLN("All SPIFFS saved successfully");
    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else if(wifiSuccess == false && deviceCredentialsSuccess == false && sensorDataSuccess == false) {
    LOG_PRINTLN("Errors detected while saving all SPIFFS");
    server.send(500, "application/json", "{\"status\":\"all updates failed\"}");
  } else {
    server.send(500, "application/json", "{\"status\":\"some updates failed\"}");
  }

  if (wifiChanged == true && wifiSuccess == true) {
    lastPublicIpAttemptAt = 0;
  }  

  if (sensorDataChanged == true) {
    checkSensorSPIFFSExist();
  }
}

bool saveWifiCredentials(JsonObject doc) {
   if (doc["ssid"].isNull()) {
    LOG_PRINTLN("Security is not trying to be set, empty values");
    return false;
  }
  
  const char* ssid = doc["ssid"].as<const char*>();
  const char* password = doc["password"].as<const char*>();
  if (SPIFFS.exists("/wifi.json")) {
    LOG_PRINTLN("wifi json was found removing current json");
    SPIFFS.remove("/wifi.json");
  }
  LOG_PRINTLN("Security values are being set");
  JsonDocument wifiDoc;
  
  wifiDoc["ssid"] = ssid;
  wifiDoc["password"] = password;

  File configFile = SPIFFS.open("/wifi.json", "w");

  if(serializeJson(wifiDoc, configFile)) {
    LOG_PRINTLN("Wifi serialization save success");
  } else {
    LOG_PRINTLN("Serialization failure");
    return false;
  }
  
  configFile.close();
  LOG_PRINTLN("Wifi spiff file saved & closed");
  
  return true;
}

bool saveDeviceUserSettings(JsonObject doc) {
  LOG_PRINTLN("Setting device user setting now with doc:");
  LOG_PRINTLN(doc["username"].as<String>());
  if (doc["username"].isNull()) {
    LOG_PRINTLN("No device user name sent in payload, not setting any values and using defaults");
    return true;
  }

  if (SPIFFS.exists("/device.json")) {
    LOG_PRINTLN("device settings json was found removing current json");
    SPIFFS.remove("/device.json");
  }
  
  File deviceSettingsSPIFF = SPIFFS.open("/device.json", "w");

  if(serializeJson(doc, deviceSettingsSPIFF)) {
    LOG_PRINTLN("Device settings serialization save success");
  } else {
    LOG_PRINTLN("Device settings Serialization failure");
    return false;
  }
  
  deviceSettingsSPIFF.close();
  LOG_PRINTLN("Device settings SPIFF close, sucess");

  return true; 
}

// Wrapper for saving sensor data for each sensor in different SPIFFS
bool saveSensorDataToSpiff(JsonVariant doc) {
  if (!doc["dallas"].isNull()) {
    if (!saveDallasSensorData(doc["dallas"])) {   
      LOG_PRINTLN("failed to set Dallas Spiff");
    }  
  }

  if (!doc["dht"].isNull()) {
    if (!saveDhtSensorData(doc["dht"])) {
      LOG_PRINTLN("No Dht data");
    }  
  }

  if (!doc["relay"].isNull()) {
    if (!saveRelaySensorData(doc["relay"])) {
      LOG_PRINTLN("No relay data");
    }  
  }

  if (!doc["ldr"].isNull()) {
    if (!saveLdrSensorData(doc["ldr"])) {
      LOG_PRINTLN("No LDR data");
    }  
  }

  if (!doc["sht"].isNull()) {
    if (!saveShtSensorData(doc["sht"])) {
      LOG_PRINTLN("No SHT data");
    }    
  }
  
  return true;
}

bool saveJsonToSpiff(const char* path, JsonVariant data) {
  if (SPIFFS.exists(path)) SPIFFS.remove(path);
  File f = SPIFFS.open(path, "w");
  if (!serializeJson(data, f)) {
    f.close();
    LOG_PRINTF("Failed to serialize to %s\n", path);
    return false;
  }
  f.close();
  LOG_PRINTF("Saved %s\n", path);
  return true;
}

bool saveLdrSensorData(JsonVariant ldrDoc) {
  if (ldrDoc[0]["sensorName"].isNull()) {
    LOG_PRINTLN("LDR: sensor name not set");
    return false;
  }
  ldrData.valuesAreSet = false;
  ldrLastSetupAttempt = 0;
  return saveJsonToSpiff("/ldr.json", ldrDoc);
}

bool saveRelaySensorData(JsonVariant relayDoc) {
  if (relayDoc[0]["sensorName"].isNull()) {
    LOG_PRINTLN("Relay: sensor name not set");
    return false;
  }
  relayData.valuesAreSet = false;
  relayLastSetupAttempt = 0;
  return saveJsonToSpiff("/relay.json", relayDoc);
}

bool setRelayValues() {
  LOG_PRINTLN("Attempting to set relay values");
  if (!SPIFFS.exists("/relay.json")) {
    LOG_PRINT("No relay json found");
    return false;
  }

  String relaySensorData = getSerializedSpiff("/relay.json");

  JsonDocument relayDoc = getDeserializedJson(relaySensorData, 1024);
  JsonDocument savedStates = getDeserializedJson(getSerializedSpiff(RELAY_STATE_PATH), 512);

  // Clear relays from any previous settings so removed ones aren't still matched
  for (int i = 0; i < MAX_RELAYS; ++i) {
    relayData.pinNumber[i] = -1;
    relayData.sensorName[i][0] = '\0';
  }

  relayData.sensorCount = 0;
  for(int i = 0; i < MAX_RELAYS; ++i) {
    if (relayDoc[i]["sensorName"].isNull()) {
      if (i == 0) {
        LOG_PRINTLN("Name check failed on first relay failed to set relay");    
        return false;           
      }
      LOG_PRINTLN("Name check failed skipping relay this sensor");          
      continue;
    }

    String relaySensorName = relayDoc[i]["sensorName"];
    int pinNumber = relayDoc[i]["pinNumber"].as<int>();

    int readingInterval = relayDoc[i]["readingInterval"].as<int>();
    if (readingInterval) {
      relayData.interval[i] = readingInterval;  
    } else {
      relayData.interval[i] = DEFAULT_READING_INTERVAL;
    }

    strlcpy(relayData.sensorName[i], relayDoc[i]["sensorName"].as<const char*>(), sizeof(relayData.sensorName[i]));  
    LOG_PRINT("relay sensor name: ");
    LOG_PRINTLN(relayData.sensorName[i]);      

    relayData.pinNumber[i] = pinNumber;
    LOG_PRINTF("relay pin is: %d\n", relayData.pinNumber[i]);
    pinMode(pinNumber, OUTPUT);

    // Put the relay back how it was before the restart (off if never set)
    relayData.currentReading[i] = savedStates[relayData.sensorName[i]] | false;
    digitalWrite(pinNumber, relayData.currentReading[i] ? HIGH : LOW);
    LOG_PRINTF("relay restored to: %s\n", relayData.currentReading[i] ? "on" : "off");

    LOG_PRINTF("relay interval is: %lu\n", relayData.interval[i]);
    
    relayData.sensorCount++;
    LOG_PRINT("Is relay set and active: ");
    relayData.valuesAreSet = true;
    LOG_PRINTLN(relayData.activeSensor);
  }

  return true;
}

bool saveDhtSensorData(JsonVariant dhtData) {
  if (dhtData[0]["sensorName"].isNull()) {
    LOG_PRINTLN("DHT: sensor name not set");
    return false;
  }
  dhtSensor.valuesAreSet = false;
  dhtLastSetupAttempt = 0;
  return saveJsonToSpiff("/dht.json", dhtData);
}

bool saveDallasSensorData(JsonVariant dallasData) {
  if (dallasData[0]["sensorName"].isNull()) {
    LOG_PRINTLN("Dallas: sensor name not set");
    return false;
  }
  dallasTempData.valuesAreSet = false;
  dallasLastSetupAttempt = 0;
  return saveJsonToSpiff("/dallas.json", dallasData);
}

bool saveShtSensorData(JsonVariant shtDoc) {
  if (shtDoc[0].isNull()) {
    LOG_PRINTLN("SHT: sensor data not set");
    return false;
  }
  shtData.valuesAreSet = false;
  shtLastSetupAttempt = 0; // try the new settings straight away
  return saveJsonToSpiff("/sht.json", shtDoc);
}
// End of saving sensor data


String ipToString(IPAddress ip){
  String stringIP = "";
  for (int i=0; i < 4; i++) {
    stringIP += i  ? "." + String(ip[i]) : String(ip[i]);
  }

  return stringIP;
}

void getExternalIP() {
  if (!isDue(lastPublicIpAttemptAt, PUBLIC_IP_RETRY_INTERVAL, millis())) {
    return;
  }
  lastPublicIpAttemptAt = millis();

  WiFiClient client;
  HTTPClient http;
  LOG_PRINTF("[HTTP] begin connecting to: %s \n", EXTERNAL_IP_URL);

  if (!http.begin(client, EXTERNAL_IP_URL)) {
    LOG_PRINTLN("[HTTP] Unable to connect");
    return;
  }

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK || httpCode == HTTP_CODE_MOVED_PERMANENTLY) {
    JsonDocument externalIP = getDeserializedJson(http.getString(), 512);
    const char* extIp = externalIP["ip"].as<const char*>();
    strlcpy(publicIpAddress, extIp ? extIp : "", sizeof(publicIpAddress));
    LOG_PRINTF("Public IP: %s\n", publicIpAddress);
  } else {
    LOG_PRINTF("[HTTP] public IP lookup failed: %s (%d)\n", http.errorToString(httpCode).c_str(), httpCode);
  }
  http.end();
}


String buildHomeAppUrl(String endpoint) {
  String url = HOMEAPP_HOST;
  url += ":";
  url += HOMEAPP_PORT;
  url += "/";
  url += HOMEAPP_URL;
  url += "/";
  url += endpoint;

  LOG_PRINT("url built: ");
  LOG_PRINTLN(url);
  
  return url;
}


String sendHomeAppHttpsRequest(
  String url,
  String jsonData,
  bool addAuthHeader
) {
  LOG_PRINT("JSON data to send: ");
  LOG_PRINTLN(jsonData);
  LOG_PRINTLN("Building Https conn ection");
  std::unique_ptr<BearSSL::WiFiClientSecure>client(new BearSSL::WiFiClientSecure);
  client->setFingerprint(fingerprint);
  HTTPClient https;
  LOG_PRINT("[HTTPS] begin connecting to: ");
  LOG_PRINTLN(url);
  
  https.begin(*client, url);
  https.addHeader("Content-Type", "application/json");

  if (addAuthHeader == true) {
    LOG_PRINTLN("adding auth header with token");
    char authHeader[520];
    snprintf(authHeader, sizeof(authHeader), "Bearer %s", token);
    https.addHeader("Authorization", authHeader);
  }

  LOG_PRINTLN("[HTTP] POST...");
  int httpCode = https.POST(jsonData);

  // cannnot try to re-login on 401 here because of a bug that is in the library so have to do it on next loop
  if (httpCode > 0) {
    LOG_PRINTF("[HTTP] POST... code: %d\n", httpCode);
    if (httpCode == HTTP_CODE_OK) {
      const String payload = https.getString();
      LOG_PRINT("received payload: ");
      LOG_PRINTLN(payload);
      
      return payload;
    }
    if (httpCode == 401) {
      LOG_PRINTLN("device has failed to authenticate");
      deviceLoggedIn = false;
      const String payload = https.getString();
      LOG_PRINT("received payload: ");
      LOG_PRINTLN(payload);
    }
  } else {
      LOG_PRINTF("[HTTP] POST... failed, error: %s%d\n", https.errorToString(httpCode).c_str(), httpCode);
  }
  https.end();
  
  return "";
}

bool registerDevice() {
  LOG_PRINTLN("Begining To Register Device");

  JsonDocument registerDoc;
  registerDoc["ipAddress"] = ipAddress;

  if (registerDoc["ipAddress"].isNull()) {
    LOG_PRINTLN("ip address is null not sending request");
    return false;
  }

  String jsonData;

  serializeJson(registerDoc, jsonData);

  LOG_PRINT("serialized refresh token data to send");//@dev
  LOG_PRINT(jsonData);

  String url = buildHomeAppUrl(HOME_APP_REGISTER_DEVICE);
  LOG_PRINT("refresh token url: "); //@DEV
  LOG_PRINTLN(url);

  String response = sendHomeAppHttpsRequest(url, jsonData, false);
  if (response == "" || response == "null") {
    return false;
  }

  deviceRegistered = true;
  
  return true;
}


bool deviceLogin() {
  LOG_PRINTLN("Logging device in");

  bool refreshTokenSuccess = handleRefreshTokens();
  if (refreshTokenSuccess == true) {
    return true;
  }
  
  if (!SPIFFS.exists("/device.json")) {    
    LOG_PRINTLN("Device json does not exist no longer attempting to login");
    
    return false;
  }
  
  String deviceData = getSerializedSpiff("/device.json");

  JsonDocument loginDoc = getDeserializedJson(deviceData, 512);

  if (loginDoc["username"].isNull()) {
    LOG_PRINTLN("device json username is empty failing login");
    return false;
  }
  
  loginDoc["ipAddress"] = ipAddress;

  if (publicIpAddress[0] != '\0') {
    LOG_PRINTF("addinng external ip to request: %s \n", publicIpAddress);
    loginDoc["externalIpAddress"] = publicIpAddress;
  }

  String jsonData;
  serializeJson(loginDoc, jsonData);

  String url = buildHomeAppUrl(HOMEAPP_LOGIN);
  String payload = sendHomeAppHttpsRequest(url, jsonData, false);

  if (payload == "" || payload == "null") {
    LOG_PRINTLN("payload empty device has failed to login");
    return false;
  }
  
  return saveTokensFromLogin(payload);
}

 bool handleRefreshTokens() {
  if (refreshToken[0] == '\0') {
    LOG_PRINTLN("refresh token was empty not attempting to refresh");
    return false;
  }

  JsonDocument refreshTokenDoc;
  refreshTokenDoc["refreshToken"] = refreshToken;

  if (refreshTokenDoc["refreshToken"].isNull()) {
    LOG_PRINTLN("Refresh token to be sent it null");
    
    return false;
  }
  
  String jsonData;
  serializeJson(refreshTokenDoc, jsonData);

  LOG_PRINTF("serialized refresh token data to send: %s \n", jsonData.c_str());//@dev

  String url = buildHomeAppUrl(HOMEAPP_REFRESH_TOKEN);
  LOG_PRINTF("refresh token url: %s \n", url.c_str()); //@DEV
  
  String tokens = sendHomeAppHttpsRequest(url, jsonData, false);

  if (tokens == "" || tokens == "null") {
    return false;
  }
  
  return saveTokensFromLogin(tokens);
}


bool saveTokensFromLogin(String payload) {  
  LOG_PRINTLN("saving payload into tokens: ");

  JsonDocument responseTokens = getDeserializedJson(payload, 2048);
  LOG_PRINTLN("token json"); // @DEV
  LOG_PRINTLN(responseTokens["token"].as<const char*>());
  
  const char* tkn = responseTokens["token"].as<const char*>();
  const char* rtkn = responseTokens["refreshToken"].as<const char*>();
  strlcpy(token, tkn ? tkn : "", sizeof(token));
  strlcpy(refreshToken, rtkn ? rtkn : "", sizeof(refreshToken));

  if (strcmp(token, "null") == 0 || token[0] == '\0' || strcmp(refreshToken, "null") == 0 || refreshToken[0] == '\0') {
    return false;
  }
  LOG_PRINTLN("Token: "); //@DEBUG
  LOG_PRINTLN(token);
  LOG_PRINTLN("refreshToken");
  LOG_PRINTLN(refreshToken);

  return true;
}

String buildIpAddressUpdateRequest() {
  LOG_PRINTLN("Building IP update request");
  JsonDocument ipUpdateRequest;

  ipUpdateRequest["ipAddress"] = ipAddress;

  String jsonData;
  serializeJson(ipUpdateRequest, jsonData);

  LOG_PRINTLN("serialized json data");
  LOG_PRINTLN(jsonData);

  return jsonData;
}

bool updateDeviceIPAddress() {
  LOG_PRINTLN("device ip address updating");
  String url = buildHomeAppUrl(HOMEAPP_IP_UPDATE);
  String payload = buildIpAddressUpdateRequest();
  String response = sendHomeAppHttpsRequest(url, payload, true);

  if (response == "") {
    LOG_PRINTLN("response empty, failed to update IP Address");
    return false;
  }

  LOG_PRINTLN("device update success");
  return true;
}


bool setLdrValues() {
  LOG_PRINTLN("Checking to see if ldr values are set");
  if (!SPIFFS.exists("/ldr.json")) {
    LOG_PRINTLN("No ldr json found");
    return false;
  }
  
  String ldrSensorSpiff = getSerializedSpiff("/ldr.json");
  
  LOG_PRINTLN("LDR SPIFF found");
  JsonDocument ldrDoc = getDeserializedJson(ldrSensorSpiff, 1024);

  ldrData.sensorCount = 0;
  for(int i = 0; i < MAX_LDRS; ++i) {
    String ldrSensorName = ldrDoc[i]["sensorName"];  
    int pinNumber = ldrDoc[i]["pinNumber"].as<int>();   
    int readingInterval = ldrDoc[i]["readingInterval"].as<int>();

    if(
      ldrSensorName == "null"
      || ldrDoc[i]["sensorName"].isNull()
    ) {        
      if (i == 0) {
        LOG_PRINTLN("Name check failed on first ldr failed to set ldr");    
        return false;           
      }
      LOG_PRINTLN("Name check failed skipping ldr this sensor");          
      continue;
    }

    if (readingInterval) {
      ldrData.interval[i] = readingInterval;  
    } else {
      ldrData.interval[i] = DEFAULT_READING_INTERVAL;
    }

    strlcpy(ldrData.sensorName[i], ldrDoc[i]["sensorName"].as<const char*>(), sizeof(ldrData.sensorName[i]));
    LOG_PRINT("ldr sensor name ");
    LOG_PRINTLN(ldrData.sensorName[i]);      

    ldrData.pinNumber[i] = pinNumber;
    LOG_PRINTF("LDR pin is: %d\n", ldrData.pinNumber[i]);

    LOG_PRINTF("LDR interval is: %lu\n", ldrData.interval[i]);

    ++ldrData.sensorCount;
    ldrData.activeSensor = true;
  }
    LOG_PRINTF("Total amount of ldr sensor found: %d\n", ldrData.sensorCount);
    
    LOG_PRINTLN("marking LDR as active");
    ldrData.valuesAreSet = true;
    
    return true;
}

bool setShtValues() {
  LOG_PRINTLN("Checking to see if sht values are set");
  if (!SPIFFS.exists("/sht.json")) {
    LOG_PRINTLN("No sht json found");
    return false;
  }
  
  String shtSensorSpiff = getSerializedSpiff("/sht.json");
  
  LOG_PRINTLN("Sht SPIFF found");
  JsonDocument shtDoc = getDeserializedJson(shtSensorSpiff, 1024);

  shtData.sensorCount = 0;
  for(int i = 0; i < MAX_SHTS; ++i) {
    String shtSensorName = shtDoc[i]["sensorName"];  
    int pinNumber = shtDoc[i]["pinNumber"].as<int>();
    int readingInterval = shtDoc[i]["readingInterval"].as<int>();

    if(
      shtSensorName == "null"
      || shtDoc[i]["sensorName"].isNull()
    ) {        
      if (i == 0) {
        LOG_PRINTLN("Name check failed on first sht failed to set dht");    
        return false;           
      }
      LOG_PRINTLN("Name check failed skipping sht this sensor");          
      continue;
    }

    if (readingInterval) {
      shtData.interval[i] = readingInterval;  
    } else {
      shtData.interval[i] = DEFAULT_READING_INTERVAL;
    }

    strlcpy(shtData.sensorName[i], shtDoc[i]["sensorName"].as<const char*>(), sizeof(shtData.sensorName[i]));
    LOG_PRINT("sht sensor name ");
    LOG_PRINTLN(shtData.sensorName[i]);      

    shtData.pinNumber[i] = pinNumber;
    LOG_PRINTF("Sht pin is: %d\n", shtData.pinNumber[i]);

    LOG_PRINTF("Sht interval is: %lu\n", shtData.interval[i]);

    //Wire.begin(D1, D2);
    Wire.begin(5, 4);

    // Create the sensor object once and reuse it on retries, otherwise each retry leaks memory
    if (sht31[i] == nullptr) {
      sht31[i] = new Adafruit_SHT31();
    }

    if (!sht31[i]->begin(0x44)) {
      LOG_PRINTLN("Couldn't find SHT31");
    } else {
      shtData.activeSensor = true;  
      shtData.sensorCount++;
      shtData.activeSensor = true;
      LOG_PRINTLN("marking SHT as active");
      shtData.valuesAreSet = true;
    }
  }
    LOG_PRINTF("Total amount of sht sensor found: %d\n", shtData.sensorCount);  
    if (shtData.sensorCount > 0 ) {
      return true;  
    }

    return false;
}

//<!------------- DHT Functions --------------!>
bool setDhtValues() {
  LOG_PRINTLN("Checking to see if dht values are set");
  if (!SPIFFS.exists("/dht.json")) {
    LOG_PRINTLN("No dht json found");
    return false;
  }
  
  String dhtSensorSpiff = getSerializedSpiff("/dht.json");
  
  LOG_PRINTLN("Dht SPIFF found");
  JsonDocument dhtDoc = getDeserializedJson(dhtSensorSpiff, 1024);
//  deserializeJson(dhtDoc, dhtSensorSpiff);

  dhtSensor.sensorCount = 0;
  for(int i = 0; i < DHTS_ASSINGED_TO_DEVICE; ++i) {
    String dhtSensorName = dhtDoc[i]["sensorName"];  
    int pinNumber = dhtDoc[i]["pinNumber"].as<int>();
    int readingInterval = dhtDoc[i]["readingInterval"].as<int>();

    if(
      dhtSensorName == "null"
      || dhtDoc[i]["sensorName"].isNull()
    ) {        
      if (i == 0) {
        LOG_PRINTLN("Name check failed on first dht failed to set dht");    
        return false;           
      }
      LOG_PRINTLN("Name check failed skipping dht this sensor");          
      continue;
    }

    if (readingInterval) {
      dhtSensor.interval[i] = readingInterval;  
    } else {
      dhtSensor.interval[i] = DEFAULT_READING_INTERVAL;
    }

    
    strlcpy(dhtSensor.sensorName[i], dhtDoc[i]["sensorName"].as<const char*>(), sizeof(dhtSensor.sensorName[i]));  
    LOG_PRINT("dht sensor name ");
    LOG_PRINTLN(dhtSensor.sensorName[i]);      

    dhtSensor.pinNumber[i] = pinNumber;
    LOG_PRINTF("Dht pin is: %d\n", dhtSensor.pinNumber[i]);

    LOG_PRINTF("Dht interval is: %lu\n", dhtSensor.interval[i]);

    // Free any previous sensor object (e.g. after settings are re-saved) before creating a new one
    delete dhtSensors[i];
    dhtSensors[i] = new DHT(pinNumber, DHTTYPE);
    dhtSensors[i]->begin();
    dhtSensor.failedReads[i] = 0;

    dhtSensor.sensorCount++;
    dhtSensor.activeSensor = true;
  }
    LOG_PRINTF("Total amount of dht sensor found: %d\n", dhtSensor.sensorCount);
    
    LOG_PRINTLN("marking DHT as active");
    dhtSensor.valuesAreSet = true;
    
    return true;
}

// <!------------- Readings --------------!>
// Every sensor type adds its due readings to one shared list, which is sent in a
// single HTTPS request (one handshake instead of one per sensor type)

JsonObject addReading(JsonArray readings, const char* sensorType, const char* sensorName) {
  JsonObject reading = readings.add<JsonObject>();
  reading["sensorType"] = sensorType;
  reading["sensorName"] = sensorName;
  return reading["currentReadings"].to<JsonObject>();
}

void addLdrReadings(JsonArray readings, unsigned long now, bool force) {
  for (int i = 0; i < ldrData.sensorCount; ++i) {
    if (!force && !isDue(ldrData.lastSentAt[i], ldrData.interval[i], now)) continue;

    ldrData.currentReading[i] = analogRead(ldrData.pinNumber[i]);
    LOG_PRINTF("LDR %s: %d\n", ldrData.sensorName[i], ldrData.currentReading[i]);
    addReading(readings, LDRNAME, ldrData.sensorName[i])["analog"] = String(ldrData.currentReading[i]);
    ldrData.lastSentAt[i] = now;
  }
}

void resetDhtSensor(int i) {
  LOG_PRINTF("Resetting DHT on pin %d after repeated failed reads\n", dhtSensor.pinNumber[i]);
  delete dhtSensors[i];
  // Hold the data line low then release it so the sensor drops out of a stuck state
  pinMode(dhtSensor.pinNumber[i], OUTPUT);
  digitalWrite(dhtSensor.pinNumber[i], LOW);
  delay(50);
  pinMode(dhtSensor.pinNumber[i], INPUT_PULLUP);
  delay(1000);
  dhtSensors[i] = new DHT(dhtSensor.pinNumber[i], DHTTYPE);
  dhtSensors[i]->begin();
  dhtSensor.failedReads[i] = 0;
}

void addDhtReadings(JsonArray readings, unsigned long now, bool force) {
  for (int i = 0; i < dhtSensor.sensorCount; ++i) {
    if (!force && !isDue(dhtSensor.lastSentAt[i], dhtSensor.interval[i], now)) continue;

    dhtSensor.tempReading[i] = dhtSensors[i]->readTemperature();
    dhtSensor.humidReading[i] = dhtSensors[i]->readHumidity();
    LOG_PRINTF("DHT %s: %.2f C, %.2f%%\n", dhtSensor.sensorName[i], dhtSensor.tempReading[i], dhtSensor.humidReading[i]);

    if (!isnan(dhtSensor.tempReading[i]) && !isnan(dhtSensor.humidReading[i])) {
      JsonObject values = addReading(readings, DHTNAME, dhtSensor.sensorName[i]);
      values["temperature"] = String(dhtSensor.tempReading[i]);
      values["humidity"] = String(dhtSensor.humidReading[i]);
      dhtSensor.lastSentAt[i] = now;
      dhtSensor.failedReads[i] = 0;
      continue;
    }

    ++dhtSensor.failedReads[i];
    LOG_PRINTF("DHT read failed (%d in a row)\n", dhtSensor.failedReads[i]);
    // Back off a few seconds rather than hammering the sensor every loop
    dhtSensor.lastSentAt[i] = dhtSensor.interval[i] > DHT_RETRY_INTERVAL
      ? now - dhtSensor.interval[i] + DHT_RETRY_INTERVAL
      : now;
    if (dhtSensor.failedReads[i] >= DHT_MAX_FAILED_READS) {
      resetDhtSensor(i);
    }
  }
}

void addShtReadings(JsonArray readings, unsigned long now, bool force) {
  for (int i = 0; i < shtData.sensorCount; ++i) {
    if (!force && !isDue(shtData.lastSentAt[i], shtData.interval[i], now)) continue;

    shtData.tempReading[i] = sht31[i]->readTemperature();
    shtData.humidReading[i] = sht31[i]->readHumidity();
    LOG_PRINTF("SHT %s: %.2f C, %.2f%%\n", shtData.sensorName[i], shtData.tempReading[i], shtData.humidReading[i]);

    if (!isnan(shtData.tempReading[i])) {
      JsonObject values = addReading(readings, SHTNAME, shtData.sensorName[i]);
      values["temperature"] = String(shtData.tempReading[i]);
      values["humidity"] = String(shtData.humidReading[i]);
      shtData.lastSentAt[i] = now;
    }
  }
}

void addRelayReadings(JsonArray readings, unsigned long now, bool force) {
  for (int i = 0; i < relayData.sensorCount; ++i) {
    if (!force && !isDue(relayData.lastSentAt[i], relayData.interval[i], now)) continue;

    addReading(readings, RELAYNAME, relayData.sensorName[i])["relay"] = relayData.currentReading[i];
    relayData.lastSentAt[i] = now;
  }
}

// Dallas sensors take up to 750 ms to measure. Rather than waiting, the measurement is
// started on one loop and collected on a later one, so the device stays responsive.
// A forced reading (ping) still waits, so it reports fresh values straight away.
void addDallasReadings(JsonArray readings, unsigned long now, bool force) {
  bool anyDue = force;
  for (int i = 0; i < dallasTempData.nameCount && !anyDue; ++i) {
    if (dallasTempData.hasAddress[i] && isDue(dallasTempData.lastSentAt[i], dallasTempData.interval[i], now)) {
      anyDue = true;
    }
  }
  if (!anyDue) return;

  if (force) {
    sensors.setWaitForConversion(true);
    sensors.requestTemperatures();
    sensors.setWaitForConversion(false);
  } else if (!dallasTempData.conversionPending) {
    sensors.requestTemperatures();
    dallasTempData.conversionPending = true;
    dallasTempData.conversionStartedAt = now;
    return;
  } else if (now - dallasTempData.conversionStartedAt < sensors.millisToWaitForConversion(sensors.getResolution())) {
    return;
  }
  dallasTempData.conversionPending = false;

  for (int i = 0; i < dallasTempData.nameCount; ++i) {
    if (!dallasTempData.hasAddress[i]) continue;
    if (!force && !isDue(dallasTempData.lastSentAt[i], dallasTempData.interval[i], now)) continue;

    float temp = sensors.getTempC(dallasTempData.address[i]);
    LOG_PRINTF("Dallas %s: %.2f C\n", dallasTempData.sensorName[i], temp);
    if (temp == DEVICE_DISCONNECTED_C) continue;

    dallasTempData.tempReading[i] = temp;
    addReading(readings, DALLASNNAME, dallasTempData.sensorName[i])["temperature"] = String(temp);
    dallasTempData.lastSentAt[i] = now;
  }
}

void sendAllActiveSensorData(bool force = false) {
  JsonDocument request;
  JsonArray readings = request["sensorData"].to<JsonArray>();
  unsigned long now = millis();

  if (dallasTempData.activeSensor) addDallasReadings(readings, now, force);
  if (dhtSensor.activeSensor) addDhtReadings(readings, now, force);
  if (relayData.activeSensor) addRelayReadings(readings, now, force);
  if (ldrData.activeSensor) addLdrReadings(readings, now, force);
  if (shtData.activeSensor) addShtReadings(readings, now, force);

  if (readings.size() == 0) return;

  String payload;
  serializeJson(request, payload);
  String response = sendHomeAppHttpsRequest(buildHomeAppUrl(HOME_APP_CURRENT_READING), payload, true);
  LOG_PRINTF("Readings response: %s\n", response.c_str());
}

//<------- Dallas Sensor Functions -------------->
bool setDallasValues() {
  if (!SPIFFS.exists("/dallas.json")) {
    LOG_PRINTLN("No dallas settings found");
    dallasTempData.settingsJsonExists = false;
    return false;
  }

  JsonDocument dallasDoc = getDeserializedJson(getSerializedSpiff("/dallas.json"), 1256);

  dallasTempData.nameCount = 0;
  for (int i = 0; i < MAX_DALLAS_SENSORS; ++i) {
    if (dallasDoc[i]["sensorName"].isNull()) break;

    strlcpy(dallasTempData.sensorName[i], dallasDoc[i]["sensorName"].as<const char*>(), sizeof(dallasTempData.sensorName[i]));
    int readingInterval = dallasDoc[i]["readingInterval"].as<int>();
    dallasTempData.interval[i] = readingInterval ? readingInterval : DEFAULT_READING_INTERVAL;
    dallasTempData.hasAddress[i] = false;
    ++dallasTempData.nameCount;
    LOG_PRINTF("Dallas %s, interval %lu\n", dallasTempData.sensorName[i], dallasTempData.interval[i]);
  }

  if (dallasTempData.nameCount == 0) {
    LOG_PRINTLN("No Dallas sensor names in settings");
    return false;
  }

  dallasTempData.pinNumber = dallasDoc[0]["pinNumber"].as<int>();
  LOG_PRINTF("Dallas pin %d\n", dallasTempData.pinNumber);

  return true;
}

String dallasAddressToHex(const DeviceAddress address) {
  char hex[17];
  for (int i = 0; i < 8; ++i) {
    snprintf(hex + i * 2, 3, "%02X", address[i]);
  }
  return String(hex);
}

// Matches each configured name to a physical sensor. A name keeps the sensor it had
// before (saved in DALLAS_MAP_PATH) if that sensor is still on the wire; any names
// left over take the remaining sensors in wire order (e.g. after a sensor is replaced)
bool findDallasSensors() {
  oneWire.begin(dallasTempData.pinNumber);
  sensors.begin();
  sensors.setWaitForConversion(false);
  dallasTempData.conversionPending = false;

  DeviceAddress found[MAX_DALLAS_SENSORS];
  bool claimed[MAX_DALLAS_SENSORS] = {false};
  int foundCount = 0;
  int onWire = sensors.getDeviceCount();
  for (int i = 0; i < onWire && foundCount < MAX_DALLAS_SENSORS; ++i) {
    if (sensors.getAddress(found[foundCount], i)) {
      LOG_PRINTF("Dallas found on wire: %s\n", dallasAddressToHex(found[foundCount]).c_str());
      ++foundCount;
    }
  }
  if (foundCount == 0) {
    LOG_PRINTLN("No Dallas sensors found on the wire");
    return false;
  }

  JsonDocument savedMap = getDeserializedJson(getSerializedSpiff(DALLAS_MAP_PATH), 512);

  // First pass: names whose saved sensor is still connected
  for (int n = 0; n < dallasTempData.nameCount; ++n) {
    dallasTempData.hasAddress[n] = false;
    const char* savedHex = savedMap[dallasTempData.sensorName[n]].as<const char*>();
    if (savedHex == nullptr) continue;
    for (int f = 0; f < foundCount; ++f) {
      if (!claimed[f] && dallasAddressToHex(found[f]) == savedHex) {
        memcpy(dallasTempData.address[n], found[f], sizeof(DeviceAddress));
        dallasTempData.hasAddress[n] = true;
        claimed[f] = true;
        break;
      }
    }
  }

  // Second pass: everything else, in wire order
  for (int n = 0; n < dallasTempData.nameCount; ++n) {
    if (dallasTempData.hasAddress[n]) continue;
    for (int f = 0; f < foundCount; ++f) {
      if (!claimed[f]) {
        memcpy(dallasTempData.address[n], found[f], sizeof(DeviceAddress));
        dallasTempData.hasAddress[n] = true;
        claimed[f] = true;
        break;
      }
    }
  }

  JsonDocument newMap;
  dallasTempData.sensorCount = 0;
  for (int n = 0; n < dallasTempData.nameCount; ++n) {
    if (!dallasTempData.hasAddress[n]) {
      LOG_PRINTF("No sensor on the wire for Dallas %s\n", dallasTempData.sensorName[n]);
      continue;
    }
    newMap[dallasTempData.sensorName[n]] = dallasAddressToHex(dallasTempData.address[n]);
    ++dallasTempData.sensorCount;
  }
  saveJsonToSpiff(DALLAS_MAP_PATH, newMap.as<JsonVariant>());

  return dallasTempData.sensorCount > 0;
}
/////<!---END OF Dallas Sensor Methods ---!>//////


// Web Functions
void resetDevice() {
  const char* files[] = {
    "/device.json", "/wifi.json", "/dallas.json", "/dht.json", "/relay.json", "/sht.json", "/ldr.json",
    DALLAS_MAP_PATH, RELAY_STATE_PATH
  };
  for (const char* f : files) SPIFFS.remove(f);
  server.send(200, "application/json", "{\"status\":\"device reset\"}");
  ESP.restart();
}

void restartDevice() {
  server.send(200, "application/json", "{\"status\":\"ok\"}");
  ESP.restart();
}

void handleDeleteSensor() {
  String body = server.arg("plain");
  JsonDocument doc = getDeserializedJson(body, 256);

  if (doc["sensorType"].isNull()) {
    server.send(400, "application/json", "{\"status\":\"sensorType required\"}");
    return;
  }

  const char* sensorType = doc["sensorType"].as<const char*>();

  struct {
    const char* name;
    const char* path;
    bool* settingsJsonExists;
    bool* valuesAreSet;
    bool* activeSensor;
    int*  sensorCount;
  } sensorEntries[] = {
    {"dallas", "/dallas.json", &dallasTempData.settingsJsonExists, &dallasTempData.valuesAreSet, &dallasTempData.activeSensor, &dallasTempData.sensorCount},
    {"dht",    "/dht.json",    &dhtSensor.settingsJsonExists,      &dhtSensor.valuesAreSet,      &dhtSensor.activeSensor,      &dhtSensor.sensorCount},
    {"relay",  "/relay.json",  &relayData.settingsJsonExists,      &relayData.valuesAreSet,      &relayData.activeSensor,      &relayData.sensorCount},
    {"ldr",    "/ldr.json",    &ldrData.settingsJsonExists,        &ldrData.valuesAreSet,        &ldrData.activeSensor,        &ldrData.sensorCount},
    {"sht",    "/sht.json",    &shtData.settingsJsonExists,        &shtData.valuesAreSet,        &shtData.activeSensor,        &shtData.sensorCount},
  };

  for (auto& s : sensorEntries) {
    if (strcmp(sensorType, s.name) == 0) {
      SPIFFS.remove(s.path);
      if (strcmp(s.name, "dallas") == 0) {
        SPIFFS.remove(DALLAS_MAP_PATH);
        dallasTempData.pinNumber = -1;
      }
      if (strcmp(s.name, "relay") == 0) {
        SPIFFS.remove(RELAY_STATE_PATH);
        for (int i = 0; i < MAX_RELAYS; ++i) relayData.pinNumber[i] = -1;
      }
      *s.settingsJsonExists = false;
      *s.valuesAreSet = false;
      *s.activeSensor = false;
      *s.sensorCount = 0;
      LOG_PRINTF("Deleted sensor: %s\n", sensorType);
      server.send(200, "application/json", "{\"status\":\"ok\"}");
      return;
    }
  }

  server.send(400, "application/json", "{\"status\":\"unknown sensorType\"}");
}

void sendAllSensorData() {
  server.send(200, "application/json", "{\"status\":\"pong\"}");
  sendAllActiveSensorData(true);
}

// Common Functions
JsonDocument getDeserializedJson(String serializedJson, int jsonBuffSize) {
  LOG_PRINTLN("serialized json to deserialize: ");
  LOG_PRINTLN(serializedJson);
  LOG_PRINTLN("Deseriazing Json");
  //const char* jsonData[jsonBuffSize];
  //strcpy(jsonData, serializedJson.c_str());

  JsonDocument deserializedJson;
  DeserializationError error = deserializeJson(deserializedJson, serializedJson);
  if (error) {
    LOG_PRINTLN("deserialization error");
    LOG_PRINTLN(error.c_str());
  }
//  LOG_PRINTLN("deserialization success");
  
  return deserializedJson;
}

//<---------- SPIFF MEthods ------------------>
String getSerializedSpiff(String spiff) {
  if (!SPIFFS.exists(spiff)) {
    LOG_PRINTF("No spiff exists for %s\n", spiff.c_str());
    return "";
  }
  LOG_PRINT("accessing spiff: ");
  LOG_PRINTLN(spiff);
  File deviceFile = SPIFFS.open(spiff, "r");
  String deviceJson = deviceFile.readString();
  deviceFile.close();
  LOG_PRINTLN(deviceJson);

  return deviceJson;
}

void checkSensorSPIFFSExist() {
  struct { const char* path; bool* flag; } entries[] = {
    {"/dallas.json", &dallasTempData.settingsJsonExists},
    {"/dht.json",    &dhtSensor.settingsJsonExists},
    {"/relay.json",  &relayData.settingsJsonExists},
    {"/ldr.json",    &ldrData.settingsJsonExists},
    {"/sht.json",    &shtData.settingsJsonExists}
  };
  for (auto& e : entries) {
    if (SPIFFS.exists(e.path)) *e.flag = true;
  }
}

//<---------- END OF SPIFF MEthods ------------------>

void saveRelayStates() {
  JsonDocument states;
  for (int i = 0; i < MAX_RELAYS; ++i) {
    if (relayData.pinNumber[i] >= 0 && relayData.sensorName[i][0] != '\0') {
      states[relayData.sensorName[i]] = relayData.currentReading[i];
    }
  }
  saveJsonToSpiff(RELAY_STATE_PATH, states.as<JsonVariant>());
}

void handleSwitchSensor() {
  LOG_PRINTLN("Handling SWITCH");
  String sensorSwitchRequest = server.arg("plain");

  LOG_PRINTLN("Deserialzing Request");
  JsonDocument sensorSwitchJson = getDeserializedJson(sensorSwitchRequest, 512);

  if (sensorSwitchJson["sensorName"].isNull() || sensorSwitchJson["pinNumber"].isNull()) {
    server.send(400, "application/json", "{\"status\":\"sensorName and pinNumber are required\"}");
    return;
  }
  
  int pinNumber = sensorSwitchJson["pinNumber"].as<int>();
  bool requestedReading = sensorSwitchJson["requestedReading"].as<boolean>();

  bool passed = false;
  for(int i = 0; i < MAX_RELAYS; ++i) {
    if (relayData.pinNumber[i] == pinNumber && strcmp(relayData.sensorName[i], sensorSwitchJson["sensorName"].as<const char*>()) == 0) {
      LOG_PRINTLN("Sensor and pin matched marking as passed");
      passed = true;
      relayData.currentReading[i] = requestedReading;
    }          
  }
  if (passed == false) {
    LOG_PRINTLN("FAILED to find correct pin for sensor name");
    server.send(404, "application/json", "{\"status\":\"no relay configured with that name and pin\"}");
    return;
  }

  LOG_PRINT("Sensor Name: ");
  LOG_PRINTLN(sensorSwitchJson["sensorName"].as<String>());
  LOG_PRINT("pinNumber: ");
  LOG_PRINTLN(pinNumber);
  LOG_PRINT("requested reading: ");
  LOG_PRINTLN(requestedReading);
  if (requestedReading == 0) {
    LOG_PRINTLN("Going Low");
    digitalWrite(pinNumber, LOW);        
  } else {
    LOG_PRINTLN("Going High");
    digitalWrite(pinNumber, HIGH);  
  }
  saveRelayStates();
  
  server.send(200, "application/json", "{\"status\":\"completed\"}");     
}

void setup() {
  LOG_BEGIN(DEVICE_SERIAL);
  LOG_PRINTLN("Searial started");

  LOG_PRINTLN("SPIFFS starting...");
  if (!SPIFFS.begin()) {
    LOG_PRINTLN("SPIFFS failed to start");
    ESP.restart();
  }
  LOG_PRINTLN("...SPIFFS started");

  if (DEVICE_SERIAL != 115200) {
    for (int i = 0; i < DEVICE_LED_PIN_SANCTIONED; i++) {
      pinMode(ledPins[i], OUTPUT); 
      digitalWrite(ledPins[i], HIGH);
    }  
  } else {
    pinMode(1, OUTPUT); // TX (GPIO1) as output
    pinMode(3, OUTPUT); // RX (GPIO3) as input
  }
  
 
  LOG_PRINT("Starting web servers...");
  server.on("/", HTTP_GET, handleRoot);
  server.on("/settings", HTTP_POST, handleSettingsUpdate);

  server.on("/switch", HTTP_POST, handleSwitchSensor);
  // The server sends these as POST; the AP config page uses GET, so accept both
  server.on("/ping", HTTP_ANY, sendAllSensorData);

  server.on("/reset-device", HTTP_ANY, resetDevice);
  server.on("/restart-device", HTTP_ANY, restartDevice);
  server.on("/delete-sensor", HTTP_POST, handleDeleteSensor);
  server.begin();
  LOG_PRINTLN("Servers Begun");

  delay(2000);
  LOG_PRINTLN("Begining device setup");
  
  if (setupNetworkConnection()) {
    LOG_PRINT("Getting external IP... ");
    getExternalIP();
    deviceLoggedIn = deviceLogin();  
  }
  
  checkSensorSPIFFSExist();

#if OTA_ENABLED
  // Listens on whatever network the device is on, so it also works once WiFi reconnects
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { LOG_PRINTLN("OTA update starting"); });
  ArduinoOTA.onEnd([]() { LOG_PRINTLN("OTA update done, restarting"); });
  ArduinoOTA.onError([](ota_error_t error) { LOG_PRINTF("OTA error %u\n", error); });
  ArduinoOTA.begin();
  LOG_PRINTLN("OTA ready");
#endif

  LOG_PRINTLN("End of Setup");
}



// A sensor type is set up from its saved settings when they change. If setup fails
// (e.g. sensor not connected) it is retried every SENSOR_SETUP_RETRY_INTERVAL
bool sensorSetupDue(bool settingsJsonExists, bool valuesAreSet, unsigned long& lastAttemptAt) {
  if (!settingsJsonExists || valuesAreSet || !isDue(lastAttemptAt, SENSOR_SETUP_RETRY_INTERVAL, millis())) {
    return false;
  }
  lastAttemptAt = millis();
  return true;
}

void setUpSensors() {
  if (sensorSetupDue(dallasTempData.settingsJsonExists, dallasTempData.valuesAreSet, dallasLastSetupAttempt)) {
    bool ok = setDallasValues() && findDallasSensors();
    dallasTempData.valuesAreSet = ok;
    dallasTempData.activeSensor = ok;
    LOG_PRINTLN(ok ? "Dallas ready" : "Dallas setup failed, will retry");
  }
  if (sensorSetupDue(dhtSensor.settingsJsonExists, dhtSensor.valuesAreSet, dhtLastSetupAttempt)) {
    bool ok = setDhtValues();
    dhtSensor.valuesAreSet = ok;
    dhtSensor.activeSensor = ok;
    LOG_PRINTLN(ok ? "DHT ready" : "DHT setup failed, will retry");
  }
  if (sensorSetupDue(relayData.settingsJsonExists, relayData.valuesAreSet, relayLastSetupAttempt)) {
    bool ok = setRelayValues();
    relayData.valuesAreSet = ok;
    relayData.activeSensor = ok;
    LOG_PRINTLN(ok ? "Relays ready" : "Relay setup failed, will retry");
  }
  if (sensorSetupDue(ldrData.settingsJsonExists, ldrData.valuesAreSet, ldrLastSetupAttempt)) {
    bool ok = setLdrValues();
    ldrData.valuesAreSet = ok;
    ldrData.activeSensor = ok;
    LOG_PRINTLN(ok ? "LDR ready" : "LDR setup failed, will retry");
  }
  if (sensorSetupDue(shtData.settingsJsonExists, shtData.valuesAreSet, shtLastSetupAttempt)) {
    bool ok = setShtValues();
    shtData.valuesAreSet = ok;
    shtData.activeSensor = ok;
    LOG_PRINTLN(ok ? "SHT ready" : "SHT setup failed, will retry");
  }
}

// Restart if free memory runs low, before HTTPS requests start failing
void checkFreeHeap() {
  if (!isDue(lastHeapCheckAt, HEAP_CHECK_INTERVAL, millis())) {
    return;
  }
  lastHeapCheckAt = millis();

  uint32_t freeHeap = ESP.getFreeHeap();
  LOG_PRINTF("Free memory: %u bytes (largest block %u, fragmentation %u%%)\n",
    freeHeap, ESP.getMaxFreeBlockSize(), ESP.getHeapFragmentation());

  if (freeHeap < LOW_HEAP_THRESHOLD) {
    LOG_PRINTLN("Free memory low, restarting");
    delay(100);
    ESP.restart();
  }
}

void loop() {
  server.handleClient();
#if OTA_ENABLED
  ArduinoOTA.handle();
#endif

  if (WiFi.status() == WL_CONNECTED) {
    if (deviceLoggedIn) {
      sendAllActiveSensorData();
      if (isDue(lastIpUpdateAt, IP_UPDATE_INTERVAL, millis())) {
        updateDeviceIPAddress();
        lastIpUpdateAt = millis();
      }
    } else if (isDue(lastLoginAttemptAt, LOGIN_RETRY_INTERVAL, millis())) {
      lastLoginAttemptAt = millis();
      LOG_PRINTLN("Device not logged in, attempting login");
      deviceLoggedIn = deviceLogin();
      if (!deviceLoggedIn && !deviceRegistered) {
        registerDevice();
      }
      if (deviceLoggedIn) {
        // So that if the token later expires, the next login is tried straight away
        lastLoginAttemptAt = 0;
      }
    }
    if (publicIpAddress[0] == '\0') {
      getExternalIP();
    }
  } else {
    handleWifiReconnectionAttempt();
  }

  setUpSensors();
  checkFreeHeap();
}
