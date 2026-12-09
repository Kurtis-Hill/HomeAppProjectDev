// ============================================================
// HomeApp ESP8266 Device Firmware
// ============================================================

#include <Wire.h>
#include <Adafruit_Sensor.h>

#include <SPIFFSReadServer.h>
#include <SPIFFSIniFile.h>

#include <ESP8266WiFi.h>
#include <ESP8266WiFiAP.h>
#include <ESP8266WiFiGeneric.h>
#include <ESP8266WiFiMulti.h>
#include <ESP8266WiFiScan.h>
#include <ESP8266WiFiSTA.h>
#include <ESP8266WiFiType.h>
#include <WiFiClient.h>
#include <WiFiServer.h>
#include <WiFiServerSecure.h>
#include <ESP8266HTTPClient.h>

#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <FS.h>

#include <ArduinoJson.h>

#include <OneWire.h>
#include <DallasTemperature.h>

#include <DHT.h>

#define MICRO_ESP_SERIAL 115200
#define NODE_MCU_SERIAL 9600

// ESP8266-01
//#define DEVICE_SERIAL MICRO_ESP_SERIAL
#define DEVICE_SERIAL NODE_MCU_SERIAL

// ---- Web / HomeApp configuration ----
#define HOMEAPP_HOST "https://192.168.1.158"
#define HOMEAPP_URL "HomeApp"
#define HOMEAPP_PORT "8101"

#define HOMEAPP_LOGIN "api/device/login_check"
#define HOMEAPP_REFRESH_TOKEN "api/device/token/refresh"
#define HOMEAPP_IP_UPDATE "api/device/ipupdate"
#define HOME_APP_CURRENT_READING "api/device/esp/update/current-reading"
#define HOME_APP_REGISTER_DEVICE "api/device/register"

#define EXTERNAL_IP_URL "http://api.ipify.org/?format=json"

const char fingerprint[] PROGMEM = "60ee151bee994d6ca826a69abce1e724173721ca";

// ---- Global state ----
String ipAddress;
String publicIpAddress;
int publicIpAddressRequestAttempts = 0;
String token;
String refreshToken;
bool deviceRegistered = false;

int wifiRetryTimer = 0;
int wifiRetryCounter = 0;

bool deviceLoggedIn = false;

// ---- Access Point ----
#define ACCESSPOINT_SSID "HomeApp-D-A-D-AP"
#define ACCESSPOINT_PASSWORD "HomeApp1234"

ESP8266WiFiMulti WiFiMulti;
ESP8266WebServer server;
IPAddress local_ip(192, 168, 1, 254);
IPAddress gateway(192, 168, 1, 1);
IPAddress netmask(255, 255, 255, 0);

// ---- LED pins ----
#define WIFI_OFF_LED_PIN 5
#define DEVICE_ON_LED_PIN 16

int ledPins[4] = {WIFI_OFF_LED_PIN, DEVICE_ON_LED_PIN, 4, 0};

// ---- DHT sensors ----
#define DHTNAME "Dht"
#define DHTS_ASSIGNED_TO_DEVICE 4
#define DHTPIN 2
#define DHTTYPE DHT22

DHT* dhtSensors[DHTS_ASSIGNED_TO_DEVICE];

struct DhtSensor {
  char sensorName[DHTS_ASSIGNED_TO_DEVICE][25];
  float tempReading[DHTS_ASSIGNED_TO_DEVICE];
  float humidReading[DHTS_ASSIGNED_TO_DEVICE];
  int interval[DHTS_ASSIGNED_TO_DEVICE];
  int sendNextReadingAt[DHTS_ASSIGNED_TO_DEVICE];
  int pinNumber[DHTS_ASSIGNED_TO_DEVICE];
  int sensorCount = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
DhtSensor dhtSensor;

// ---- Dallas (1-Wire) sensors ----
#define DALLASNAME "Dallas"
#define MAX_DALLAS_SENSORS 3

OneWire oneWire(0);
DallasTemperature sensors(&oneWire);

struct DallasTempData {
  char sensorName[MAX_DALLAS_SENSORS][25];
  float tempReading[MAX_DALLAS_SENSORS];
  int sendNextReadingAt[MAX_DALLAS_SENSORS];
  int interval[MAX_DALLAS_SENSORS];
  int sensorCount = 0;
  int pinNumber;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};
DallasTempData dallasTempData;

// ---- Relays ----
#define RELAYNAME "GenericRelay"
#define MAX_RELAYS 5

struct RelayData {
  char sensorName[MAX_RELAYS][25];
  bool currentReading[MAX_RELAYS];
  int pinNumber[MAX_RELAYS];
  int sendNextReadingAt[MAX_RELAYS];
  int interval[MAX_RELAYS];
  int sensorCount = 0;
  bool activeSensor = false;
  bool valuesAreSet = false;
  bool settingsJsonExists = false;
};

RelayData relayData;

const char* deviceSpiffs[3] = {"dallas", "dht", "relay"};

// ============================================================
// Web configuration page (AP mode)
// ============================================================
char webpage[] PROGMEM = R"=====(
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
        <form>
          <div class="Form-style">
            <h3>Enter Your Wifi Credentials Remeber To Use a 2.4GHZ Signal</h3>
            <a style="font-size:0.65em;" href="" id="help">Help</a>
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
            <div class="Form-style" style="display: none">
              <h3>Enter Device Information</h3>
              <label for="groupName">Device Name</label>
              <br>
              <input value="" type="text" id="deviceName" placeholder="Enter Your Account GroupName"/>
            </div>

            <div class="Form-style" style="display: none">
              <label for="sensorName">Device Password</label>
              <br>
                <input value="" type="password" id="deviceSecret" placeholder="Enter The Secret Given To You By The App"/>
            </div>
            <br>
            <div class="Form-style" style="display: none">
              <h2>Enter Sensor Information</h2>
              <label class="heading">Temperature and Humidity Sensor</label>
              <br>
              <input type="radio" class="checkmark" name="tempHumidRadio" value="Yes" onchange="hiddenDisplay('tempDisplay')">Yes<br></input>
              <input type="radio" class="checkmark" name="tempHumidRadio" value="No" onchange="hiddenDisplay('tempDisplay')" checked>No<br></input>
            </div>
            <div class="Form-style" id="tempDisplay" style="display: none;">
              <input value="" type="number"  id="dhtSensorInterval" placeholder="Enter The interval for the reading to be taken in seconds"/>
              <br><br>
              <input value="" type="text" id="dhtSensor" placeholder="Enter The Name of the Sensor"/>
              <br>
            </div>


            <div class="Form-style" style="display: none">
              <label class="heading">Temperature Bus Sensor</label>
              <br>
                <input type="radio" class="checkmark" name="busTempRadio" value="Yes" onchange="hiddenDisplay('other')">Yes</input><br>
                <input type="radio" class="checkmark" name="busTempRadio" value="No" onchange="hiddenDisplay('other')" checked>No</input>
            </div>
            <div class="Form-style" id="other" style="display: none;">
              <input value="" type="number"  id="busTempPinNumber" placeholder="Enter The Pin number for the sensor"/>
              <br><br>
              <input value="" type="number"  id="busTempInterval" placeholder="Enter The interval for the reading to be taken in seconds"/>
              <br><br>
              <input value="" type="text"  id="busTemp1" placeholder="Enter The First Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp2" placeholder="Enter The Second Sensor Name"/>
              <br><br>
              <input value="" type="text" id="busTemp3" placeholder="Enter The Third Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp4" placeholder="Enter The Fourth Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp5" placeholder="Enter The Fifth Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp6" placeholder="Enter The Sixth Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp7" placeholder="Enter The Seventh Sensor Name"/>
              <br><br>
              <input value="" type="text"  id="busTemp8" placeholder="Enter The Eighth Sensor Name"/>
              <br><br>
            </div>

            <div class="Form-style" style="display: none">
              <label for="Analog">Analog Sensor</label>
              <br>
                <input type="radio" class="checkmark" name="AnalogCheck" value="Yes" onchange="hiddenDisplay('Analog')">Yes<br>
                <input type="radio" class="checkmark" name="AnalogCheck" value="No" checked onchange="hiddenDisplay('Analog')">No<br>
            </div>
            <div class="Form-style" id="Analog" style="display: none;">
              <label for="AnalogSensorNames" class="heading">Analog Sensors Names</label>
              <br>
              <input value="" type="number"  id="analogPinNumber" placeholder="Enter The Pin number for the analog"/>
              <br><br>
              <input value="" type="number"  id="analogInterval" placeholder="Enter The interval for the reading to be taken in seconds"/>
              <br><br>
              <input value="" type="text" id="AnalogName1" placeholder="Enter The First Sensor Name"/>
              <br><br>
              <input value="" type="text" id="AnalogName2" placeholder="Enter The Second Sensor Name"/>
              <br><br>
              <input value="" type="text" id="AnalogName3" placeholder="Enter The Third Sensor Name"/>
              <br><br>
              <input value="" type="text" id="AnalogName4" placeholder="Enter The Fourth Sensor Name"/>
              <br><br>
            </div>

            <div class="Form-style" style="display: none">
                <label for="Relay">Relay Sensor</label>
                <br>
                  <input type="radio" class="checkmark" name="relayCheck" value="Yes" onchange="hiddenDisplay('Relay')">Yes<br>
                  <input type="radio" class="checkmark" name="relayCheck" value="No" checked onchange="hiddenDisplay('Relay')">No<br>
            </div>
            <div class="Form-style" id="Relay" style="display: none;">
                <label for="RelaySensorNames" class="heading">Relay Sensors Names</label>
                <br>
                <input value="" type="text" id="RelayName1" placeholder="Enter The First Sensor Name"/>
                <input value="" type="number"  id="RelayName1PinNumber" placeholder="Enter The Pin number for the sensor"/>
                <br><br>
                <input value="" type="text" id="RelayName2" placeholder="Enter The Second Sensor Name"/>
                <input value="" type="number"  id="RelayName2PinNumber" placeholder="Enter The Pin number for the sensor"/>
                <br><br>
                <input value="" type="text" id="RelayName3" placeholder="Enter The Third Sensor Name"/>
                <input value="" type="number"  id="RelayName3PinNumber" placeholder="Enter The Pin number for the sensor"/>
                <br><br>
                <input value="" type="text" id="RelayName4" placeholder="Enter The Fourth Sensor Name"/>
                <input value="" type="number"  id="RelayName4PinNumber" placeholder="Enter The Pin number for the sensor"/>
                <br><br>
            </div>

            <div class="button-holder">
              <button class="button" onclick="saveDataToSpiff()"> Save </button>
           </div>
        </form>
        <div class="button-holder">
          <button class="button-reset" href="/reset-device"> Reset Device </button>
        </div>
        <h4 class="h4">Created by Kurtis Hill</h4>
      </body>
      <script name="config" src="config"></script>
      <script>
        function hiddenDisplay(name) {
            var displayItem = document.getElementById(name);
            if (displayItem.style.display === "none") {
              displayItem.style.display = "block";
            } else {
              displayItem.style.display = "none";
            }
        }

        function saveDataToSpiff() {
          console.log("save button was clicked");
            //Vital Info
          var ssid = document.getElementById("ssid").value;
          var password = document.getElementById("password").value;
          var deviceName = document.getElementById("deviceName").value;
          var deviceSecret = document.getElementById("deviceSecret").value;
          var jsonData = {};

          if (ssid) {
            jsonData.wifi = {'ssid': ssid, 'password': password};
          }
          var sensorData = {};
          function buildBusSensorObject(sensorCount, sensorNames, pinNumber, readingInterval) {
            return {
              'sensorCount': sensorCount,
              'sensorNames': sensorNames,
              'pinNumber': pinNumber,
              'readingInterval': readingInterval
            };
          }

          function buildRegularSensorObject(sensorName, readingInterval) {
            return {
              'sensorName': sensorName,
              'readingInterval': readingInterval
            };
          }

          function prepareMultiSensorObject(sensorNames, pinNumbers) {
            return {
              'sensorNames': sensorNames,
              'pinNumbers': pinNumbers
            };
          }

          var busTempPinNumber = parseInt(document.getElementById("busTempPinNumber").value);

          if (busTempPinNumber) {
              var busTemp1 =  document.getElementById("busTemp1").value;
              var busTemp2 =  document.getElementById("busTemp2").value;
              var busTemp3 =  document.getElementById("busTemp3").value;
              var busTemp4 =  document.getElementById("busTemp4").value;
              var busTemp5 =  document.getElementById("busTemp5").value;
              var busTemp6 =  document.getElementById("busTemp6").value;
              var busTemp7 =  document.getElementById("busTemp7").value;
              var busTemp8 =  document.getElementById("busTemp8").value;

              var busTempNames = [busTemp1, busTemp2, busTemp3, busTemp4, busTemp5, busTemp6, busTemp7, busTemp8],
              busTempNameArray = busTempNames.filter(Boolean);

              var busTempCount = busTempNameArray.length;

              var busTempInterval = document.getElementById("busTempInterval").value ? parseInt(document.getElementById("busTempInterval").value) : 60;
              busTempInterval = busTempInterval * 1000;

              sensorData.dallas = buildBusSensorObject(busTempCount, busTempNameArray, busTempPinNumber, busTempInterval);
          }

          var analogPinNumber = parseInt(document.getElementById("analogPinNumber").value);
          if (analogPinNumber) {
            var analogName1 =  document.getElementById("AnalogName1").value;
            var analogName2 =  document.getElementById("AnalogName2").value;
            var analogName3 =  document.getElementById("AnalogName3").value;
            var analogName4 =  document.getElementById("AnalogName4").value;
            var analogNames = [analogName1, analogName2, analogName3, analogName4];

            analogNamesArray = analogNames.filter(Boolean);
            var analogCount = analogNamesArray.length;

            var analogInterval = document.getElementById("analogInterval").value ? parseInt(document.getElementById("analogInterval").value) : 60;
            analogInterval = analogInterval * 1000;

            sensorData.soil = buildBusSensorObject(analogCount, analogNamesArray, analogPinNumber, analogInterval);
          }

          // DHT Sensor
          var dhtSensor = document.getElementById("dhtSensor").value;
          if (dhtSensor) {
            var dhtSensorInterval = document.getElementById("dhtSensorInterval").value ? parseInt(document.getElementById("dhtSensorInterval").value) : 60;
            dhtSensorInterval = dhtSensorInterval * 1000;
            sensorData.dht = buildRegularSensorObject(dhtSensor, dhtSensorInterval);
          }

          var relaySensorPinNumber1 = parseInt(document.getElementById("RelayName1PinNumber").value);
          if (relaySensorPinNumber1) {
            var relaySensorName1 = document.getElementById("RelayName1").value;
            var relaySensorName2 = document.getElementById("RelayName2").value;
            var relaySensorName3 = document.getElementById("RelayName3").value;
            var relaySensorName4 = document.getElementById("RelayName4").value;
            var relaySensorNames = [relaySensorName1, relaySensorName2, relaySensorName3, relaySensorName4];

            var relaySensorPinNumber2 = parseInt(document.getElementById("RelayName2PinNumber").value);
            var relaySensorPinNumber3 = parseInt(document.getElementById("RelayName3PinNumber").value);
            var relaySensorPinNumber4 = parseInt(document.getElementById("RelayName4PinNumber").value);
            var relaySensorPinNumbers = [relaySensorPinNumber1, relaySensorPinNumber2, relaySensorPinNumber3, relaySensorPinNumber4];

            relaySensorNamesArray = relaySensorNames.filter(Boolean);
            relaySensorPinNumbersArray = relaySensorPinNumbers.filter(Boolean);
            var relayCount = relaySensorNamesArray.length;

            sensorData.relay = [];
            for (var i = 0; i < relayCount; i++) {
              sensorData.relay.push(buildRegularSensorObject(relaySensorNamesArray[i], relaySensorPinNumbersArray[i]));
            }
          }

          if (sensorData.soil || sensorData.dallas || sensorData.dht || sensorData.relay) {
            jsonData.sensorData = sensorData;
          }

          var xhr = new XMLHttpRequest();
          var url = "/settings";

          xhr.onreadystatechange = function() {
            if (this.readyState == 4 && this.status == 200) {
              alert('Saved device settings');
              console.log(xhr.responseText);
            }
          }

          console.log(JSON.stringify(jsonData));

          xhr.open("POST", url, true);
          xhr.send(JSON.stringify(jsonData));
        }
      </script>
      <style>
      .Form-style{
        font-size: 1.5em;
        text-align: center;
        box-sizing: border-box;
        position: relative;
        margin: 0;
        padding: 0;
        width: 100%;
        padding: 12px 20px;
        margin: 8px 0;
        box-sizing: border-box;
      }

      .checkmark {
        top: 0;
        left: 0;
        height: 2%;
        width: 2%;
        background-color: #eee;
      }

      input {
        width: 60%;
        padding: 20px 20px;
        margin: 10px 0;
        box-sizing: border-box;
        font-size: 0.4em;
      }
      .button {
        text-align: center;
      }
      .button-reset {
        text-align: center;
      }
      input[type=text] {
        width: 60%;
        padding: 20px 20px;
        margin: 10px 0;
        box-sizing: border-box;
        font-size: 0.4em;
      }
      .button {
        background-color: white;
        color: black;
        border-radius: 10px;
        padding: 20px 256px;
        text-align: center;
      }
      .button-reset {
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
        height: 100%;
        font-family: Trebuchet MS;
      }

      .container {
        background-color: white;
        border-radius: 25px;
        border: 1px solid black;
        padding: 20px;
        width: 60%;
        margin-left: 20%;
        margin-right: 20%;
      }

      #background-wrap {
          bottom: 0;
        left: 0;
        position: fixed;
        right: 0;
        top: 0;
        z-index: -1;
      }

      @-webkit-keyframes animateBubble {
          0% { margin-top: 1000px; }
          100% { margin-top: -100%; }
      }
      @keyframes animateBubble {
          0% { margin-top: 1000px; }
          100% { margin-top: -100%; }
      }

      @-webkit-keyframes sideWays {
          0% { margin-left: 0px; }
          100% { margin-left: 50px; }
      }
      @keyframes sideWays {
          0% { margin-left: 0px; }
          100% { margin-left: 50px; }
      }

      .x1 { -webkit-animation: animateBubble 25s linear infinite, sideWays 2s ease-in-out infinite alternate; animation: animateBubble 25s linear infinite, sideWays 2s ease-in-out infinite alternate; left: -5%; top: 5%; -webkit-transform: scale(0.6); transform: scale(0.6); }
      .x2 { -webkit-animation: animateBubble 20s linear infinite, sideWays 4s ease-in-out infinite alternate; animation: animateBubble 20s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 5%; top: 80%; -webkit-transform: scale(0.4); transform: scale(0.4); }
      .x3 { -webkit-animation: animateBubble 28s linear infinite, sideWays 2s ease-in-out infinite alternate; animation: animateBubble 28s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 10%; top: 40%; -webkit-transform: scale(0.7); transform: scale(0.7); }
      .x4 { -webkit-animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; left: 20%; top: 0; -webkit-transform: scale(0.3); transform: scale(0.3); }
      .x5 { -webkit-animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 30%; top: 50%; -webkit-transform: scale(0.5); transform: scale(0.5); }
      .x6 { -webkit-animation: animateBubble 21s linear infinite, sideWays 2s ease-in-out infinite alternate; animation: animateBubble 21s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 50%; top: 0; -webkit-transform: scale(0.8); transform: scale(0.8); }
      .x7 { -webkit-animation: animateBubble 20s linear infinite, sideWays 2s ease-in-out infinite alternate; animation: animateBubble 20s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 65%; top: 70%; -webkit-transform: scale(0.4); transform: scale(0.4); }
      .x8 { -webkit-animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; animation: animateBubble 22s linear infinite, sideWays 3s ease-in-out infinite alternate; left: 80%; top: 10%; -webkit-transform: scale(0.3); transform: scale(0.3); }
      .x9 { -webkit-animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; animation: animateBubble 29s linear infinite, sideWays 4s ease-in-out infinite alternate; left: 90%; top: 50%; -webkit-transform: scale(0.6); transform: scale(0.6); }
      .x10 { -webkit-animation: animateBubble 26s linear infinite, sideWays 2s ease-in-out infinite alternate; animation: animateBubble 26s linear infinite, sideWays 2s ease-in-out infinite alternate; left: 80%; top: 80%; -webkit-transform: scale(0.3); transform: scale(0.3); }

      .bubble {
          -webkit-border-radius: 50%;
          border-radius: 50%;
          -webkit-box-shadow: 0 20px 30px rgba(0, 0, 0, 0.2), inset 0px 10px 30px 5px rgba(255, 255, 255, 1);
          box-shadow: 0 20px 30px rgba(0, 0, 0, 0.2), inset 0px 10px 30px 5px rgba(255, 255, 255, 1);
          height: 200px;
          position: absolute;
          width: 200px;
      }

      .bubble:after {
          background: radial-gradient(ellipse at center, rgba(255,255,255,0.5) 0%, rgba(255,255,255,0) 70%);
          -webkit-border-radius: 50%;
          border-radius: 50%;
          -webkit-box-shadow: inset 0 20px 30px rgba(255, 255, 255, 0.3);
          box-shadow: inset 0 20px 30px rgba(255, 255, 255, 0.3);
          content: "";
          height: 180px;
          left: 10px;
          position: absolute;
          width: 180px;
      }
      </style>
    </html>


    )=====";

// ============================================================
// Network helpers
// ============================================================

String ipToString(IPAddress ip) {
  String result = String(ip[0]);
  for (int i = 1; i < 4; i++) {
    result += "." + String(ip[i]);
  }
  return result;
}

void createAccessPoint() {
  Serial.println("Setting up wireless access point");
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(local_ip, gateway, netmask);
  WiFi.softAP(ACCESSPOINT_SSID, ACCESSPOINT_PASSWORD);
  Serial.println("AP MODE Activated");
  WiFi.printDiag(Serial);
}

bool connectToNetwork() {
  if (!SPIFFS.exists("/wifi.json")) {
    Serial.println("wifi.json not found");
    return false;
  }

  String wifiCredentials = getSerializedSpiff("/wifi.json");
  if (wifiCredentials.length() == 0) {
    Serial.println("No WIFI spiff data");
    return false;
  }

  DynamicJsonDocument wifiDoc(1024);
  if (deserializeJson(wifiDoc, wifiCredentials) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize wifi.json");
    return false;
  }

  if (wifiDoc["ssid"].isNull()) {
    Serial.println("No network SSID set, not attempting to connect");
    return false;
  }

  String ssid = wifiDoc["ssid"].as<String>();
  String pass = wifiDoc["password"].as<String>();

  Serial.println("Attempting to connect to: " + ssid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);

  const int connectTimeoutMs = 35000;
  Serial.printf("Connecting to wifi with a %d ms timeout\n", connectTimeoutMs);

  int startTime = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print(".");
    if ((millis() - startTime) > connectTimeoutMs) {
      Serial.println("\nFailed to connect to wifi network");
      break;
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWifi connection made");
    WiFi.printDiag(Serial);
    Serial.print("Network IP Address: ");
    Serial.println(WiFi.localIP());
    ipAddress = ipToString(WiFi.localIP());
    Serial.println("Saved IP: " + ipAddress);
    digitalWrite(WIFI_OFF_LED_PIN, LOW);
    return true;
  }

  Serial.println("Was not able to connect");
  digitalWrite(WIFI_OFF_LED_PIN, HIGH);
  return false;
}

bool setupNetworkConnection() {
  Serial.println("Wifi connecting");
  WiFi.softAPdisconnect(true);
  WiFi.disconnect();

  if (connectToNetwork()) {
    return true;
  }
  createAccessPoint();
  return false;
}

void handleWifiReconnectionAttempt() {
  if (!SPIFFS.exists("/wifi.json")) {
    return;
  }
  int currentTime = millis();
  if (wifiRetryTimer - currentTime <= 0) {
    Serial.println("Handling wifi reconnection");
    bool connectionSuccess = setupNetworkConnection();
    if (!connectionSuccess) {
      wifiRetryTimer = millis() + 60000;
    }
  }
}

// ============================================================
// HTTP / HomeApp helpers
// ============================================================

String buildHomeAppUrl(const char* endpoint) {
  String url = HOMEAPP_HOST;
  url += ":";
  url += HOMEAPP_PORT;
  url += "/";
  url += HOMEAPP_URL;
  url += "/";
  url += endpoint;
  Serial.print("URL built: ");
  Serial.println(url);
  return url;
}

String sendHomeAppHttpsRequest(String url, String jsonData, bool addAuthHeader) {
  Serial.println("JSON data to send: " + jsonData);
  Serial.println("Building HTTPS connection");

  BearSSL::WiFiClientSecure client;
  client.setFingerprint(fingerprint);

  HTTPClient https;
  Serial.print("[HTTPS] Connecting to... ");
  Serial.println(url);

  https.begin(client, url);
  https.addHeader("Content-Type", "application/json");

  if (addAuthHeader) {
    Serial.println("Adding auth header with token");
    https.addHeader("Authorization", "Bearer " + token);
  }

  Serial.println("[HTTP] POST...");
  int httpCode = https.POST(jsonData);

  if (httpCode > 0) {
    Serial.printf("[HTTP] POST... code: %d\n", httpCode);
    if (httpCode == HTTP_CODE_OK) {
      String payload = https.getString();
      Serial.print("Received payload: ");
      Serial.println(payload);
      https.end();
      return payload;
    }
    if (httpCode == 401) {
      Serial.println("Device failed to authenticate (401)");
      deviceLoggedIn = false;
      String payload = https.getString();
      Serial.print("Received payload: ");
      Serial.println(payload);
    }
  } else {
    Serial.printf("[HTTP] POST... failed, error: %s\n", https.errorToString(httpCode).c_str());
  }

  https.end();
  return "";
}

void getExternalIP() {
  if (publicIpAddressRequestAttempts >= 5) {
    Serial.printf("Public IP request attempts exceeded maximum of %d\n", publicIpAddressRequestAttempts);
    return;
  }

  WiFiClient client;
  HTTPClient http;
  Serial.print("[HTTP] Connecting to... ");
  Serial.println(EXTERNAL_IP_URL);

  if (http.begin(client, EXTERNAL_IP_URL)) {
    Serial.println("[HTTP] GET...");
    int httpCode = http.GET();
    publicIpAddressRequestAttempts++;

    if (httpCode > 0) {
      Serial.printf("[HTTP] GET... code: %d\n", httpCode);
      if (httpCode == HTTP_CODE_OK) {
        String payload = http.getString();
        Serial.println("External IP payload: " + payload);

        DynamicJsonDocument externalIPDoc(512);
        if (deserializeJson(externalIPDoc, payload) == DeserializationError::Ok) {
          publicIpAddress = externalIPDoc["ip"].as<String>();
          Serial.println("Public IP: " + publicIpAddress);
        }
      } else {
        Serial.println("Unexpected response code for external IP request");
      }
    } else {
      Serial.printf("[HTTP] GET... failed, error: %s\n", http.errorToString(httpCode).c_str());
    }
    http.end();
  } else {
    Serial.println("[HTTP] Unable to connect to external IP service");
  }
}

// ============================================================
// Auth / registration
// ============================================================

bool registerDevice() {
  Serial.println("Beginning device registration");

  if (ipAddress.length() == 0) {
    Serial.println("IP address is empty, cannot register");
    return false;
  }

  DynamicJsonDocument registerDoc(128);
  registerDoc["ipAddress"] = ipAddress;

  String jsonData;
  serializeJson(registerDoc, jsonData);
  Serial.println("Registration JSON: " + jsonData);

  String url = buildHomeAppUrl(HOME_APP_REGISTER_DEVICE);
  String response = sendHomeAppHttpsRequest(url, jsonData, false);

  if (response.length() == 0) {
    Serial.println("Registration failed - empty response");
    return false;
  }

  deviceRegistered = true;
  Serial.println("Device registered successfully");
  return true;
}

bool deviceLogin() {
  Serial.println("Logging device in");

  if (handleRefreshTokens()) {
    return true;
  }

  if (!SPIFFS.exists("/device.json")) {
    Serial.println("Device json does not exist, cannot login");
    return false;
  }

  String deviceData = getSerializedSpiff("/device.json");
  DynamicJsonDocument loginDoc(512);
  if (deserializeJson(loginDoc, deviceData) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize device.json");
    return false;
  }

  if (loginDoc["username"].isNull()) {
    Serial.println("Device json username is empty, failing login");
    return false;
  }

  loginDoc["ipAddress"] = ipAddress;

  if (publicIpAddress.length() > 0) {
    Serial.println("Adding external IP: " + publicIpAddress);
    loginDoc["externalIpAddress"] = publicIpAddress;
  }

  String jsonData;
  serializeJson(loginDoc, jsonData);

  String url = buildHomeAppUrl(HOMEAPP_LOGIN);
  String payload = sendHomeAppHttpsRequest(url, jsonData, false);

  if (payload.length() == 0) {
    Serial.println("Empty payload - device failed to login");
    return false;
  }

  return saveTokensFromLogin(payload);
}

bool handleRefreshTokens() {
  if (refreshToken.length() == 0) {
    Serial.println("Refresh token is empty, not attempting refresh");
    return false;
  }

  Serial.println("Attempting token refresh...");

  DynamicJsonDocument refreshDoc(256);
  refreshDoc["refreshToken"] = refreshToken;

  String jsonData;
  serializeJson(refreshDoc, jsonData);

  String url = buildHomeAppUrl(HOMEAPP_REFRESH_TOKEN);
  String tokens = sendHomeAppHttpsRequest(url, jsonData, false);

  if (tokens.length() == 0) {
    Serial.println("Token refresh failed - empty response");
    return false;
  }

  return saveTokensFromLogin(tokens);
}

bool saveTokensFromLogin(String payload) {
  Serial.println("Saving tokens from payload");

  DynamicJsonDocument responseDoc(2048);
  if (deserializeJson(responseDoc, payload) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize token response");
    return false;
  }

  token = responseDoc["token"].as<String>();
  refreshToken = responseDoc["refreshToken"].as<String>();

  if (token.length() == 0 || refreshToken.length() == 0) {
    Serial.println("Token or refreshToken was empty in response");
    return false;
  }

  Serial.println("Token saved. Refresh token saved.");
  return true;
}

bool updateDeviceIPAddress() {
  Serial.println("Device IP address updating");

  DynamicJsonDocument ipUpdateDoc(128);
  ipUpdateDoc["ipAddress"] = ipAddress;

  String jsonData;
  serializeJson(ipUpdateDoc, jsonData);

  String url = buildHomeAppUrl(HOMEAPP_IP_UPDATE);
  String response = sendHomeAppHttpsRequest(url, jsonData, true);

  if (response.length() == 0) {
    Serial.println("Empty response - failed to update IP");
    return false;
  }

  Serial.println("Device IP update success");
  return true;
}

// ============================================================
// SPIFFS helpers
// ============================================================

String getSerializedSpiff(const char* path) {
  if (!SPIFFS.exists(path)) {
    return "";
  }
  File file = SPIFFS.open(path, "r");
  if (!file) {
    Serial.println("Failed to open SPIFFS file: " + String(path));
    return "";
  }
  String content = file.readString();
  file.close();
  return content;
}

DynamicJsonDocument getDeserializedJson(const String& json, size_t capacity) {
  DynamicJsonDocument doc(capacity);
  deserializeJson(doc, json);
  return doc;
}

// ============================================================
// Settings save handlers
// ============================================================

bool saveWifiCredentials(JsonObject wifiObj) {
  if (wifiObj["ssid"].isNull()) {
    Serial.println("SSID is null, not saving wifi credentials");
    return false;
  }

  if (SPIFFS.exists("/wifi.json")) {
    Serial.println("Existing wifi.json found, removing");
    SPIFFS.remove("/wifi.json");
  }

  DynamicJsonDocument wifiDoc(128);
  wifiDoc["ssid"] = wifiObj["ssid"];
  wifiDoc["password"] = wifiObj["password"];

  File configFile = SPIFFS.open("/wifi.json", "w");
  if (!configFile) {
    Serial.println("Failed to open /wifi.json for writing");
    return false;
  }

  if (serializeJson(wifiDoc, configFile) > 0) {
    Serial.println("Wifi credentials saved successfully");
  } else {
    Serial.println("Failed to serialize wifi credentials");
    configFile.close();
    return false;
  }

  configFile.close();
  return true;
}

bool saveDeviceUserSettings(JsonObject credsObj) {
  Serial.println("Setting device user settings");

  if (credsObj["username"].isNull()) {
    Serial.println("No device username in payload, skipping");
    return true;
  }

  File deviceFile = SPIFFS.open("/device.json", "w");
  if (!deviceFile) {
    Serial.println("Failed to open /device.json for writing");
    return false;
  }

  if (serializeJson(credsObj, deviceFile) > 0) {
    Serial.println("Device settings saved successfully");
  } else {
    Serial.println("Failed to serialize device settings");
    deviceFile.close();
    return false;
  }

  deviceFile.close();
  return true;
}

bool saveSensorDataToSpiff(JsonObject sensorObj) {
  bool allSuccess = true;

  if (sensorObj.containsKey("dallas")) {
    if (!saveDallasSensorData(sensorObj["dallas"])) {
      Serial.println("Failed to save Dallas sensor data");
      allSuccess = false;
    }
  }

  if (sensorObj.containsKey("dht")) {
    if (!saveDhtSensorData(sensorObj["dht"])) {
      Serial.println("Failed to save DHT sensor data");
      allSuccess = false;
    }
  }

  if (sensorObj.containsKey("relay")) {
    if (!saveRelaySensorData(sensorObj["relay"])) {
      Serial.println("Failed to save relay sensor data");
      allSuccess = false;
    }
  }

  return allSuccess;
}

bool saveRelaySensorData(JsonArray relayArr) {
  for (int i = 0; i < (int)relayArr.size(); i++) {
    if (relayArr[i].as<JsonObject>()["sensorName"].isNull()) {
      if (i == 0) {
        Serial.println("First relay has no sensor name - aborting save");
        return false;
      }
      continue;
    }
    Serial.println("Relay sensor received: " + relayArr[i].as<JsonObject>()["sensorName"].as<String>());
  }

  if (SPIFFS.exists("/relay.json")) {
    Serial.println("Existing relay.json found, removing");
    SPIFFS.remove("/relay.json");
  }

  File relayFile = SPIFFS.open("/relay.json", "w");
  if (!relayFile) {
    Serial.println("Failed to open /relay.json for writing");
    return false;
  }

  if (serializeJson(relayArr, relayFile) > 0) {
    Serial.println("Relay data saved successfully");
  } else {
    Serial.println("Failed to serialize relay data");
    relayFile.close();
    return false;
  }

  relayFile.close();
  return true;
}

bool saveDhtSensorData(JsonObject dhtObj) {
  // DHT is a single object, not an array – validate it has a name
  if (dhtObj["sensorName"].isNull()) {
    Serial.println("DHT sensor name is null - aborting save");
    return false;
  }

  if (SPIFFS.exists("/dht.json")) {
    Serial.println("Existing dht.json found, removing");
    SPIFFS.remove("/dht.json");
  }

  File dhtFile = SPIFFS.open("/dht.json", "w");
  if (!dhtFile) {
    Serial.println("Failed to open /dht.json for writing");
    return false;
  }

  if (serializeJson(dhtObj, dhtFile) > 0) {
    Serial.println("DHT data saved successfully");
  } else {
    Serial.println("Failed to serialize DHT data");
    dhtFile.close();
    return false;
  }

  dhtFile.close();
  return true;
}

bool saveDallasSensorData(JsonObject dallasObj) {
  if (dallasObj["sensorCount"].isNull() && dallasObj["sensorNames"].isNull()) {
    Serial.println("Dallas sensor data is empty - aborting save");
    return false;
  }

  if (SPIFFS.exists("/dallas.json")) {
    Serial.println("Existing dallas.json found, removing");
    SPIFFS.remove("/dallas.json");
  }

  File dallasFile = SPIFFS.open("/dallas.json", "w");
  if (!dallasFile) {
    Serial.println("Failed to open /dallas.json for writing");
    return false;
  }

  if (serializeJson(dallasObj, dallasFile) > 0) {
    Serial.println("Dallas data saved successfully");
  } else {
    Serial.println("Failed to serialize Dallas data");
    dallasFile.close();
    return false;
  }

  dallasFile.close();
  return true;
}

// ============================================================
// Settings HTTP handler
// ============================================================

void handleSettingsUpdate() {
  Serial.println("Handling settings update");
  String data = server.arg("plain");

  DynamicJsonDocument doc(2568);
  if (deserializeJson(doc, data) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize settings JSON");
    server.send(500, "application/json", "{\"status\":\"failed to deserialize json\"}");
    return;
  }

  bool wifiSuccess = true;
  bool deviceCredsSuccess = true;
  bool sensorDataSuccess = true;

  bool wifiChanged = false;
  bool sensorDataChanged = false;

  if (!doc["wifi"].isNull()) {
    Serial.println("Wifi credentials found in payload");
    wifiChanged = true;
    if (!saveWifiCredentials(doc["wifi"].as<JsonObject>())) {
      Serial.println("Failed to save wifi credentials");
      wifiSuccess = false;
    }
  }

  if (!doc["sensorData"].isNull()) {
    sensorDataChanged = true;
    Serial.println("Sensor data found in payload");
    if (!saveSensorDataToSpiff(doc["sensorData"].as<JsonObject>())) {
      Serial.println("Failed to save sensor data");
      sensorDataSuccess = false;
    }
  }

  if (!doc["deviceCredentials"].isNull()) {
    if (!saveDeviceUserSettings(doc["deviceCredentials"].as<JsonObject>())) {
      Serial.println("Failed to save device credentials");
      deviceCredsSuccess = false;
    }
  }

  if (wifiSuccess && deviceCredsSuccess && sensorDataSuccess) {
    Serial.println("All SPIFFS saved successfully");
    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    String status = (wifiSuccess && deviceCredsSuccess && sensorDataSuccess)
      ? "ok" : "some updates failed";
    server.send(500, "application/json", "{\"status\":\"" + String(status) + "\"}");
  }

  if (wifiChanged && wifiSuccess) {
    publicIpAddressRequestAttempts = 0;
    Serial.println("Wifi changed successfully - reconnecting");
    setupNetworkConnection();
  }

  if (sensorDataChanged) {
    checkSensorSPIFFSExist();
  }
}

// ============================================================
// DHT sensor functions
// ============================================================

bool setDhtValues() {
  Serial.println("Checking to see if DHT values are set");
  if (!SPIFFS.exists("/dht.json")) {
    Serial.println("No dht.json found");
    return false;
  }

  String dhtData = getSerializedSpiff("/dht.json");
  DynamicJsonDocument dhtDoc(1024);
  if (deserializeJson(dhtDoc, dhtData) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize dht.json");
    return false;
  }

  dhtSensor.sensorCount = 0;

  // DHT is stored as a single object (not an array)
  if (dhtDoc["sensorName"].isNull()) {
    Serial.println("DHT sensorName is null - cannot set values");
    return false;
  }

  String dhtName = dhtDoc["sensorName"].as<String>();
  int pinNumber = dhtDoc["pinNumber"].as<int>();
  if (pinNumber == 0) {
    pinNumber = DHTPIN; // fallback to default pin
  }
  int readingInterval = dhtDoc["readingInterval"].as<int>();
  if (readingInterval == 0) {
    readingInterval = 60000; // default 60s in ms
  }

  // Copy name safely
  strncpy(dhtSensor.sensorName[0], dhtName.c_str(), sizeof(dhtSensor.sensorName[0]) - 1);
  dhtSensor.sensorName[0][sizeof(dhtSensor.sensorName[0]) - 1] = '\0';
  Serial.print("DHT sensor name: ");
  Serial.println(dhtSensor.sensorName[0]);

  dhtSensor.pinNumber[0] = pinNumber;
  Serial.printf("DHT pin: %d\n", dhtSensor.pinNumber[0]);

  dhtSensor.interval[0] = readingInterval;
  Serial.printf("DHT interval: %d ms\n", dhtSensor.interval[0]);

  dhtSensors[0] = new DHT(pinNumber, DHTTYPE);
  dhtSensors[0]->begin();

  dhtSensor.sensorCount = 1;
  dhtSensor.activeSensor = true;
  dhtSensor.valuesAreSet = true;

  Serial.printf("Total DHT sensors found: %d\n", dhtSensor.sensorCount);
  return true;
}

void takeDhtReadings() {
  Serial.println("Taking DHT readings");
  for (int i = 0; i < dhtSensor.sensorCount; i++) {
    dhtSensor.tempReading[i] = dhtSensors[i]->readTemperature();
    dhtSensor.humidReading[i] = dhtSensors[i]->readHumidity();

    if (isnan(dhtSensor.tempReading[i])) {
      Serial.println("Temperature reading: NaN (sensor error?)");
    } else {
      Serial.print("Temp: ");
      Serial.print(dhtSensor.tempReading[i]);
      Serial.println(" C");
    }

    if (isnan(dhtSensor.humidReading[i])) {
      Serial.println("Humidity reading: NaN (sensor error?)");
    } else {
      Serial.print("Humidity: ");
      Serial.print(dhtSensor.humidReading[i]);
      Serial.println(" %");
    }
  }
}

String buildDhtReadingSensorUpdateRequest(bool force = false) {
  Serial.println("Building DHT request");
  DynamicJsonDocument sensorUpdateDoc(1024);

  int currentTime = millis();
  int jsonIndex = 0;

  for (int i = 0; i < dhtSensor.sensorCount; i++) {
    bool intervalElapsed = (currentTime - dhtSensor.sendNextReadingAt[i]) >= 0;

    if (intervalElapsed || force) {
      if (!isnan(dhtSensor.tempReading[i]) || !isnan(dhtSensor.humidReading[i])) {
        Serial.print("Sending sensor: ");
        Serial.println(dhtSensor.sensorName[i]);

        sensorUpdateDoc["sensorData"][jsonIndex]["sensorType"] = DHTNAME;
        sensorUpdateDoc["sensorData"][jsonIndex]["sensorName"] = dhtSensor.sensorName[i];
        sensorUpdateDoc["sensorData"][jsonIndex]["currentReadings"]["temperature"] = String(dhtSensor.tempReading[i]);
        sensorUpdateDoc["sensorData"][jsonIndex]["currentReadings"]["humidity"] = String(dhtSensor.humidReading[i]);

        dhtSensor.sendNextReadingAt[i] = currentTime + dhtSensor.interval[i];
        jsonIndex++;
      }
    }
  }

  String jsonData;
  serializeJson(sensorUpdateDoc, jsonData);
  Serial.println("DHT JSON to send: " + jsonData);
  return jsonData;
}

bool sendDhtUpdateRequest(bool force = false) {
  Serial.println("Building DHT readings request");
  String payload = buildDhtReadingSensorUpdateRequest(force);

  if (payload.length() == 0) {
    Serial.println("Aborting - empty payload");
    return false;
  }

  String url = buildHomeAppUrl(HOME_APP_CURRENT_READING);
  String response = sendHomeAppHttpsRequest(url, payload, true);
  Serial.println("DHT response: " + response);
  return true;
}

// ============================================================
// Relay sensor functions
// ============================================================

bool setRelayValues() {
  Serial.println("Attempting to set relay values");
  if (!SPIFFS.exists("/relay.json")) {
    Serial.println("No relay.json found");
    return false;
  }

  String relayData = getSerializedSpiff("/relay.json");
  DynamicJsonDocument relayDoc(1024);
  if (deserializeJson(relayDoc, relayData) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize relay.json");
    return false;
  }

  relayData.sensorCount = 0;

  for (int i = 0; i < MAX_RELAYS; i++) {
    if (relayDoc[i]["sensorName"].isNull()) {
      if (i == 0) {
        Serial.println("First relay has no sensor name - failed to set relays");
        return false;
      }
      Serial.println("Relay slot has no name, skipping");
      continue;
    }

    String relayName = relayDoc[i]["sensorName"].as<String>();

    // The web form stores the pin number under "readingInterval" key
    // (buildRegularSensorObject uses 'readingInterval' as the second param)
    int pinNumber = relayDoc[i]["readingInterval"].as<int>();
    if (pinNumber == 0) {
      pinNumber = relayDoc[i]["pinNumber"].as<int>(); // fallback if key was renamed
    }

    int readingInterval = 60000; // default 60s
    // If a separate interval key exists, use it
    if (!relayDoc[i]["interval"].isNull()) {
      readingInterval = relayDoc[i]["interval"].as<int>();
    }

    strncpy(relayData.sensorName[i], relayName.c_str(), sizeof(relayData.sensorName[i]) - 1);
    relayData.sensorName[i][sizeof(relayData.sensorName[i]) - 1] = '\0';
    Serial.print("Relay sensor name: ");
    Serial.println(relayData.sensorName[i]);

    relayData.pinNumber[i] = pinNumber;
    Serial.printf("Relay pin: %d\n", relayData.pinNumber[i]);

    relayData.interval[i] = readingInterval;
    Serial.printf("Relay interval: %d ms\n", relayData.interval[i]);

    pinMode(pinNumber, OUTPUT);
    digitalWrite(pinNumber, LOW);

    relayData.sensorCount++;
  }

  if (relayData.sensorCount > 0) {
    relayData.activeSensor = true;
    relayData.valuesAreSet = true;
  }

  Serial.printf("Total relays configured: %d\n", relayData.sensorCount);
  return true;
}

// ============================================================
// Dallas sensor functions
// ============================================================

bool setDallasValues() {
  Serial.println("Attempting to set Dallas values");
  if (!SPIFFS.exists("/dallas.json")) {
    Serial.println("No dallas.json found");
    return false;
  }

  String dallasData = getSerializedSpiff("/dallas.json");
  DynamicJsonDocument dallasDoc(1024);
  if (deserializeJson(dallasDoc, dallasData) != DeserializationError::Ok) {
    Serial.println("Failed to deserialize dallas.json");
    return false;
  }

  dallasTempData.sensorCount = 0;

  int pinNumber = dallasDoc["pinNumber"].as<int>();
  if (pinNumber != 0) {
    dallasTempData.pinNumber = pinNumber;
  }

  int readingInterval = dallasDoc["readingInterval"].as<int>();
  if (readingInterval == 0) {
    readingInterval = 60000;
  }

  // Dallas sensor names are stored as an array "sensorNames"
  JsonArray namesArr = dallasDoc["sensorNames"].as<JsonArray>();
  if (namesArr.isNull()) {
    Serial.println("No sensor names array in dallas.json");
    return false;
  }

  for (int i = 0; i < (int)namesArr.size() && i < MAX_DALLAS_SENSORS; i++) {
    String name = namesArr[i].as<String>();
    if (name.length() == 0) continue;

    strncpy(dallasTempData.sensorName[i], name.c_str(), sizeof(dallasTempData.sensorName[i]) - 1);
    dallasTempData.sensorName[i][sizeof(dallasTempData.sensorName[i]) - 1] = '\0';
    dallasTempData.interval[i] = readingInterval;
    Serial.print("Dallas sensor name: ");
    Serial.println(dallasTempData.sensorName[i]);
    dallasTempData.sensorCount++;
  }

  if (dallasTempData.sensorCount > 0) {
    dallasTempData.activeSensor = true;
    dallasTempData.valuesAreSet = true;
  }

  Serial.printf("Total Dallas sensors found: %d\n", dallasTempData.sensorCount);
  return true;
}

void takeDallasReadings() {
  Serial.println("Taking Dallas readings");
  sensors.requestTemperatures();

  for (int i = 0; i < dallasTempData.sensorCount; i++) {
    dallasTempData.tempReading[i] = sensors.getTempCByIndex(i);
    Serial.print("Dallas sensor [");
    Serial.print(i);
    Serial.print("] (");
    Serial.print(dallasTempData.sensorName[i]);
    Serial.print("): ");
    Serial.print(dallasTempData.tempReading[i]);
    Serial.println(" C");
  }
}

String buildDallasReadingSensorUpdateRequest(bool force = false) {
  Serial.println("Building Dallas request");
  DynamicJsonDocument sensorUpdateDoc(1024);

  int currentTime = millis();
  int jsonIndex = 0;

  for (int i = 0; i < dallasTempData.sensorCount; i++) {
    bool intervalElapsed = (currentTime - dallasTempData.sendNextReadingAt[i]) >= 0;

    if (intervalElapsed || force) {
      sensorUpdateDoc["sensorData"][jsonIndex]["sensorType"] = DALLASNAME;
      sensorUpdateDoc["sensorData"][jsonIndex]["sensorName"] = dallasTempData.sensorName[i];
      sensorUpdateDoc["sensorData"][jsonIndex]["currentReadings"]["temperature"] = String(dallasTempData.tempReading[i]);

      dallasTempData.sendNextReadingAt[i] = currentTime + dallasTempData.interval[i];
      jsonIndex++;
    }
  }

  String jsonData;
  serializeJson(sensorUpdateDoc, jsonData);
  Serial.println("Dallas JSON to send: " + jsonData);
  return jsonData;
}

bool sendDallasUpdateRequest(bool force = false) {
  String payload = buildDallasReadingSensorUpdateRequest(force);
  if (payload.length() == 0) {
    Serial.println("Aborting - empty payload");
    return false;
  }

  String url = buildHomeAppUrl(HOME_APP_CURRENT_READING);
  String response = sendHomeAppHttpsRequest(url, payload, true);
  Serial.println("Dallas response: " + response);
  return true;
}

// ============================================================
// Sensor SPIFFS existence check
// ============================================================

void checkSensorSPIFFSExist() {
  for (int i = 0; i < 3; i++) {
    String path = String("/") + String(deviceSpiffs[i]) + String(".json");
    if (SPIFFS.exists(path)) {
      Serial.println("Found: " + path);
    } else {
      Serial.println("Not found: " + path);
    }
  }
}
