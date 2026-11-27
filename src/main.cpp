#include <OneWire.h> 
#include <DallasTemperature.h>
#include <PID_v1.h>
#include <ESP8266WiFi.h> 
#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <PubSubClient.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include "secrets.h"

// ---- WiFi ---- 
ESP8266WebServer server(8080);

// ---- MQTT ----
const char* mqttBroker = "elogbook.duckdns.org";
const uint16_t mqttPrimaryPort = 2000;
const char* mqttFallbackBroker = "192.168.50.3";
const uint16_t mqttFallbackPort = 1883;
const char* mqttStatusTopic = "/esbe/mixer/status";
const char* mqttAvailabilityTopic = "/esbe/mixer/availability";
const char* mqttCommandTopic = "/esbe/mixer/command";
const char* mqttHeartbeatTopic = "/esbe/mixer/heartbeat";

WiFiClient mqttWifiClient;
PubSubClient mqttClient(mqttWifiClient);
void mqttCallback(char* topic, byte* payload, unsigned int length);
unsigned long lastMqttReconnectAttempt = 0;
unsigned long lastWifiReconnectAttempt = 0;
const unsigned long heartbeatInterval = 60000;
unsigned long lastHeartbeat = 0;
bool lastWifiConnected = false;
bool lastMqttConnected = false;
unsigned long lastWifiStatusLog = 0;

String wifiDisconnectReason(uint8_t reason) {
  switch (reason) {
    case 1: return "SSID not found";
    case 2: return "authentication failed";
    case 3: return "deauthentication by AP";
    case 4: return "disassociated";
    case 5: return "4-way handshake timeout";
    case 6: return "group key handshake timeout";
    case 7: return "IE in 4-way handshake";
    case 8: return "invalid pairwise cipher";
    case 15: return "4-way handshake timeout";
    case 200: return "beacon timeout";
    case 201: return "no AP found";
    case 202: return "authentication failed";
    case 203: return "association failed";
    case 204: return "handoff failed";
    case 205: return "connection lost";
    case 206: return "no ack";
    default: return "unknown reason";
  }
}

// ---- Weboldal HTML ---- 
String htmlPage() { 
  String page = R"=====( 
    <!DOCTYPE html> 
    <html> 
    <head> 
    <meta charset="UTF-8"> 
    <title>Keverőszelep szabályzás</title> 
    <style> 
    body { font-family: Arial; background:#f2f2f2; padding:20px; } 
    .box { background:white; padding:20px; border-radius:10px; width:300px; } 
    label { font-weight:bold; } 
    </style> 
    <script> 
    function frissit() { 
      fetch("/status") 
      .then(r => r.json()) 
      .then(d => { 
        // Mindig frissítsük az olvasható adatokat
        const temperatureEntries = d.temperatures ? Object.entries(d.temperatures) : [];
        document.getElementById("sensorList").innerHTML =
          temperatureEntries.length > 0
            ? temperatureEntries.map(([address, value]) =>
                '<div><code>' + address + '</code>: <strong>' + value + ' °C</strong></div>'
              ).join("")
            : "Nincs található hőmérő";
        document.getElementById("sensorRoleButtons").innerHTML =
          temperatureEntries.map(([address]) =>
            '<form action="/sensorRoles" method="POST" style="display:inline-block; margin:2px;">' +
            '<input type="hidden" name="forward" value="' + address + '">' +
            '<button type="submit">' + address + '</button></form>'
          ).join("");
        document.getElementById("forwardSensorAddress").innerHTML = d.forwardSensorAddress;
        document.getElementById("szelep").innerHTML = d.szelep + " %"; 
        document.getElementById("error").innerHTML = d.error + " °C";
        document.getElementById("mode").innerHTML = d.mode;
        document.getElementById("dewpoint").innerHTML = d.dewpoint + " °C";
        document.getElementById("mintemp").innerHTML = d.mintemp + " °C";
        document.getElementById("roomTemperature").innerHTML = d.roomTemperature + " °C";
        document.getElementById("roomHumidity").innerHTML = d.roomHumidity + " %";
        document.getElementById("dewPointSafetyMargin").innerHTML = d.dewPointSafetyMargin + " °C";
        document.getElementById("invertStatus").innerHTML = d.inverted ? "✅ Invertált" : "◽ Normál";
        
        // Figyelmeztetés kondenzációra
        const warnDiv = document.getElementById("warning");
        if (d.warning) {
          warnDiv.style.display = "block";
        } else {
          warnDiv.style.display = "none";
        }
        
        // Beviteli mezőket csak akkor frissítsük, ha nincsenek fókuszban (nem gépel bele)
        if (document.activeElement !== document.getElementById("cel")) {
          document.getElementById("cel").value = d.cel;
        }
        if (document.activeElement !== document.getElementById("kp")) { 
          document.getElementById("kp").value = d.kp; 
        }
        if (document.activeElement !== document.getElementById("ki")) {
          document.getElementById("ki").value = d.ki; 
        }
        if (document.activeElement !== document.getElementById("kd")) {
          document.getElementById("kd").value = d.kd;
        }
      }); 
    } 
    setInterval(frissit, 1000); 
    </script> 
    </head> 
    <body onload="frissit()"> 
    <div class="box"> 
    <h2>🔄 Keverőszelep szimulációs tesztelő</h2> 
    
    <div style="background:#e8f5e8; padding:10px; border-radius:5px; margin-bottom:15px;">
      <strong>📊 Üzemmód:</strong> <span id="mode" style="font-weight:bold;">--</span>
    </div>
    
    <div id="warning" style="display:none; background:#ffebee; padding:10px; border-radius:5px; margin-bottom:15px; border:2px solid #f44336;">
      ⚠️ <strong>KONDENZÁCIÓ VESZÉLY!</strong> Vízhőmérséklet emelve!
    </div>

    <p><label>🌡️ Hőmérsékletek:</label>
    <div id="sensorList" style="font-size:18px; color:#2196F3; font-weight:bold;">--</div>
    <span style="font-size:12px; color:#666;">Előremenő cím: <code id="forwardSensorAddress">--</code></span></p>

    <p><label>🔧 Szelep állása:</label> 
    <span id="szelep" style="font-size:18px; color:#FF9800; font-weight:bold;">--</span></p> 

    <p><label>❌ Hiba (cél-jelenlegi):</label> 
    <span id="error" style="font-size:16px; color:#F44336; font-weight:bold;">--</span></p>
    
    <div style="background:#f5f5f5; padding:10px; border-radius:5px; margin-bottom:15px; font-size:13px;">
      <strong>💧 Harmatpont védelem:</strong><br>
      Harmatpont: <span id="dewpoint" style="color:#2196F3;">--</span> | 
      Min. biztonságos vízhőm.: <span id="mintemp" style="color:#FF9800;">--</span>
      <br>Szobahőmérséklet: <span id="roomTemperature">--</span> |
      Páratartalom: <span id="roomHumidity">--</span> |
      Biztonsági tartalék: <span id="dewPointSafetyMargin">--</span>
    </div>

    <div style="background:#f5f5f5; padding:10px; border-radius:10px; margin-bottom:15px;">
      <strong>🌡️ Előremenő szenzor:</strong><br>
      <div id="sensorRoleButtons">--</div>
    </div>
    
    <div style="margin-bottom:15px;">
      <form action="/mode" method="POST" style="display:inline-block; margin-right:10px;">
        <input type="hidden" name="mode" value="heating">
        <button type="submit" style="background:#FF5722; color:white; padding:8px 16px; border:none; border-radius:5px; cursor:pointer;">🔥 Téli fűtés</button>
      </form>
      <form action="/mode" method="POST" style="display:inline-block;">
        <input type="hidden" name="mode" value="cooling">
        <button type="submit" style="background:#2196F3; color:white; padding:8px 16px; border:none; border-radius:5px; cursor:pointer;">❄️ Nyári hűtés</button>
      </form>
    </div>
    
    <div style="background:#e3f2fd; padding:12px; border-radius:5px; margin-bottom:15px;">
      <strong>🔄 PWM kimenet invertálása:</strong><br>
      <span style="font-size:12px; color:#666;">Normál: 0V=0% / 10V=100% | Invertált: 0V=100% / 10V=0%</span><br>
      <form action="/invert" method="POST" style="margin-top:8px;">
        <button type="submit" id="invertBtn" style="background:#9C27B0; color:white; padding:8px 16px; border:none; border-radius:5px; cursor:pointer;">⇅ Invertálás kapcsoló</button>
        <span id="invertStatus" style="margin-left:10px; font-weight:bold;">--</span>
      </form>
    </div>
    
    <form action="/set" method="POST"> 
      <p><label>🎯 Célhőmérséklet:</label><br> 
      <input type="number" step="0.1" id="cel" name="cel" value="28" style="font-size:16px; padding:8px; width:100px;"></p> 
      <button type="submit" style="background:#4CAF50; color:white; padding:10px 20px; border:none; border-radius:5px; cursor:pointer;">⚙️ Beállít</button> 
    </form>
    
    <hr style="margin:20px 0;">
    
    <h3 style="color:#FF5722;">🔧 PID Paraméter hangolás</h3>
    <form action="/setPID" method="POST">
      <div style="display:grid; grid-template-columns: 1fr 1fr 1fr; gap:10px; margin:15px 0;">
        <div>
          <label>Kp (Arányos):</label><br>
          <input type="number" step="0.1" id="kp" name="kp" value="5.0" style="width:80px; padding:5px;">
        </div>
        <div>
          <label>Ki (Integráló):</label><br>
          <input type="number" step="0.01" id="ki" name="ki" value="0.1" style="width:80px; padding:5px;">
        </div>
        <div>
          <label>Kd (Deriváló):</label><br>
          <input type="number" step="0.1" id="kd" name="kd" value="1.5" style="width:80px; padding:5px;">
        </div>
      </div>
      <button type="submit" style="background:#FF9800; color:white; padding:8px 16px; border:none; border-radius:5px; cursor:pointer;">🎛️ PID Frissítés</button>
    </form>
    
    <div style="background:#fff3e0; padding:10px; border-radius:5px; margin-top:15px; font-size:12px;">
      <strong>💡 Hangolási tippek:</strong><br>
      • <strong>Túllövés:</strong> Csökkentsd Kp-t<br>
      • <strong>Lassú:</strong> Növeld Ki-t<br>
      • <strong>Oszcilláció:</strong> Növeld Kd-t
    </div> 

    </div> 
    </body> 
    </html> 
  )====="; 
  return page; 
}

// ---- DS18B20 ----
#define ONE_WIRE_BUS 4 // GPIO4 - D2 port
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
#define MAX_DS18B20_SENSORS 32
DeviceAddress sensorAddresses[MAX_DS18B20_SENSORS];
bool sensorAddressFound[MAX_DS18B20_SENSORS] = {false};
bool sensorValid[MAX_DS18B20_SENSORS] = {false};
double sensorTemperatures[MAX_DS18B20_SENSORS];
uint8_t sensorCount = 0;

// A régi egyéni hőmérők változói kompatibilitási és PID célokra használhatók.
DeviceAddress sensorAddress1;
DeviceAddress sensorAddress2;
bool sensorAddress1Found = false;
bool sensorAddress2Found = false;
bool sensor1Valid = false;
bool sensor2Valid = false;
byte forwardSensorIndex = 0;

bool isSensorReadingValid(double temperature) {
  return temperature > -55.0 && temperature < 125.0 &&
         temperature != DEVICE_DISCONNECTED_C;
}

String sensorAddressToHex(const DeviceAddress address) {
  String result;
  for (uint8_t i = 0; i < 8; i++) {
    if (address[i] < 16) result += "0";
    result += String(address[i], HEX);
  }
  result.toUpperCase();
  return result;
}

String forwardSensorAddressHex() {
  if (forwardSensorIndex < sensorCount) {
    return sensorAddressToHex(sensorAddresses[forwardSensorIndex]);
  }
  return "not_found";
}

// ---- PWM kimenet a 0-10V modulhoz ---- 
#define PWM_PIN 14 // GPIO14 - D5 port

// Külön célhőmérsékletek téli és nyári üzemhez
float winterTargetTemp = 28.0;  // Téli fűtés célhőmérséklet
float summerTargetTemp = 18.0;  // Nyári hűtés célhőmérséklet

// ---- PID paraméterek ----
double targetTempC = winterTargetTemp; // Cél előremenő hőmérséklet
double measuredTempC; // Mért előremenő hőmérséklet
double measuredTempC2 = DEVICE_DISCONNECTED_C; // Mért második hőmérséklet
double output; // PID kimenet
double Kp = 30.0; // Arányos tag (Ha túllövi a hőmérsékletet csökkentsd)
double Ki = 1.0;  // Integráló tag (Ha lassan halad a célérték felé növeld)
double Kd = 5.0;  // Deriváló tag (Ha ingadozik növeld)
#define minTempC 15.0 // Minimum hőmérséklet (biztonsági határ)
#define maxTempC 40.0 // Maximum hőmérséklet (biztonsági határ)
#define waitTime 15000 // Várakozási idő a következő mérés és MQTT küldés előtt (ms)

PID myPID(&measuredTempC, &output, &targetTempC, Kp, Ki, Kd, DIRECT);

// Nem-blokkoló időzítés változói
unsigned long lastMeasurement = 0;
bool temperatureRequested = false;
const unsigned long temperatureConversionTime = 750;

// PWM tartomány ESP8266-on: 0–1023
int pwmMin = 0; 
int pwmMax = 1023;
bool invertOutput = false; // PWM kimenet invertálása (0V=100%, 10V=0%)

// ---- Harmatpont kompenzáció ----
float roomTemperature = 20.0;  // Helyiség hőmérséklet (külső forrásból kapjuk)
float roomHumidity = 80.0;     // Relatív páratartalom % (külső forrásból kapjuk)
bool isCoolingMode = false;    // true = nyári hűtés, false = téli fűtés
float dewPointSafetyMargin = 2.5; // Biztonsági tartalék a harmatpont felett

// EEPROM címek
#define EEPROM_ADDR_WINTER_TEMP 0
#define EEPROM_ADDR_SUMMER_TEMP 4
#define EEPROM_ADDR_COOLING_MODE 8
#define EEPROM_ADDR_INVERT_OUTPUT 9
#define EEPROM_ADDR_KP 10
#define EEPROM_ADDR_KI 14
#define EEPROM_ADDR_KD 18
#define EEPROM_ADDR_ROOM_TEMPERATURE 22
#define EEPROM_ADDR_ROOM_HUMIDITY 26
#define EEPROM_ADDR_DEWPOINT_SAFETY_MARGIN 30
#define EEPROM_ADDR_FORWARD_SENSOR_INDEX 34

void adaptivePID() {
  double error = abs(targetTempC - measuredTempC);

  if (error > 5) Kp = 15.0;
  else if (error > 2) Kp = 10.0;
  else if (error > 1) Kp = 5.0;
  else Kp = 1.0;

  if (error > 3) Ki = 1;
  else if (error > 1) Ki = 0.4;
  else Ki = 0.1;

  if (error < 0.5) Kd = 5.0;
  else if (error < 1) Kd = 3.5;
  else Kd = 2.0;

  myPID.SetTunings(Kp, Ki, Kd);
}

double appliedValveOutput() {
  return invertOutput ? 100.0 - output : output;
}

void applyValveOutput() {
  int pwmValue = map(appliedValveOutput(), 0, 100, pwmMin, pwmMax);
  analogWrite(PWM_PIN, pwmValue);
}

String createTemperaturesJson() {
  JsonDocument temperatures;
  for (uint8_t i = 0; i < sensorCount; i++) {
    if (sensorAddressFound[i] && sensorValid[i]) {
      temperatures[sensorAddressToHex(sensorAddresses[i])] = sensorTemperatures[i];
    }
  }

  String payload;
  serializeJson(temperatures, payload);
  return payload;
}

// ---- Harmatpont számítás függvények ----
float calculateDewPoint(float temperature, float humidity) {
    // Magnus formula konstansai
    const float a = 17.27;
    const float b = 237.7;
    
    // Segédszámítás
    float gamma = (a * temperature) / (b + temperature) + log(humidity / 100.0);
    
    // Harmatpont számítása
    float dewPoint = (b * gamma) / (a - gamma);
    
    return dewPoint;
}

String createStatusJson() {
  float dewPoint = calculateDewPoint(roomTemperature, roomHumidity);
  float minWaterTemp = dewPoint + dewPointSafetyMargin;
  bool condensationWarning = isCoolingMode && (measuredTempC < minWaterTemp);

  String json = "{";
  json += "\"temperatures\":" + createTemperaturesJson() + ",";
  json += "\"forwardSensorAddress\":\"" + forwardSensorAddressHex() + "\",";
  json += "\"szelep\":" + String(appliedValveOutput(), 1) + ",";
  json += "\"cel\":" + String(targetTempC, 1) + ",";
  json += "\"error\":" + String(targetTempC - measuredTempC, 1) + ",";
  json += "\"mode\":\"" + String(isCoolingMode ? "cooling" : "heating") + "\",";
  json += "\"dewpoint\":" + String(dewPoint, 1) + ",";
  json += "\"mintemp\":" + String(minWaterTemp, 1) + ",";
  json += "\"roomTemperature\":" + String(roomTemperature, 1) + ",";
  json += "\"roomHumidity\":" + String(roomHumidity, 1) + ",";
  json += "\"dewPointSafetyMargin\":" + String(dewPointSafetyMargin, 1) + ",";
  json += "\"warning\":" + String(condensationWarning ? "true" : "false") + ",";
  json += "\"inverted\":" + String(invertOutput ? "true" : "false") + ",";
  json += "\"kp\":" + String(Kp, 1) + ",";
  json += "\"ki\":" + String(Ki, 2) + ",";
  json += "\"kd\":" + String(Kd, 1);
  json += "}";

  return json;
}

void publishHeartbeat() {
  if (!mqttClient.connected()) {
    return;
  }

  JsonDocument heartbeat;
  heartbeat["ip"] = WiFi.localIP().toString();
  heartbeat["rssi"] = WiFi.RSSI();
  heartbeat["mqtt_status"] = "connected";
  JsonObject sensors = heartbeat["sensors"].to<JsonObject>();
  for (uint8_t i = 0; i < sensorCount; i++) {
    if (sensorAddressFound[i]) {
      sensors[sensorAddressToHex(sensorAddresses[i])] =
          sensorValid[i] ? "ok" : "error";
    }
  }

  String payload;
  serializeJson(heartbeat, payload);
  if (!mqttClient.publish(mqttHeartbeatTopic, payload.c_str())) {
    Serial.println("[MQTT] Failed to publish heartbeat");
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, mqttCommandTopic) != 0) {
    return;
  }

  JsonDocument command;
  DeserializationError error = deserializeJson(command, payload, length);
  if (error) {
    Serial.print("[MQTT] Invalid command JSON: ");
    Serial.println(error.c_str());
    return;
  }

  if (!command["id"].is<const char*>() || !command["value"].is<JsonVariant>() ||
      command["value"].isNull()) {
    Serial.println("[MQTT] Command requires id and value");
    return;
  }

  String id = command["id"].as<String>();
  bool changed = false;

  if (id == "cel") {
    float newTemp = command["value"].is<const char*>()
                        ? command["value"].as<String>().toFloat()
                        : command["value"].as<float>();
    if (isfinite(newTemp) && newTemp >= minTempC && newTemp <= maxTempC) {
      targetTempC = newTemp;
      if (isCoolingMode) {
        summerTargetTemp = newTemp;
        EEPROM.put(EEPROM_ADDR_SUMMER_TEMP, summerTargetTemp);
      } else {
        winterTargetTemp = newTemp;
        EEPROM.put(EEPROM_ADDR_WINTER_TEMP, winterTargetTemp);
      }
      EEPROM.commit();
      if (sensor1Valid) {
        myPID.Compute();
        applyValveOutput();
      }
      changed = true;
    }
  } else if (id == "mode") {
    String mode = command["value"].as<String>();
    mode.toLowerCase();
    if (mode == "heating" || mode == "cooling") {
      isCoolingMode = (mode == "cooling");
      targetTempC = isCoolingMode ? summerTargetTemp : winterTargetTemp;
      EEPROM.put(EEPROM_ADDR_COOLING_MODE, (byte)(isCoolingMode ? 1 : 0));
      EEPROM.commit();
      changed = true;
    }
  } else if (id == "inverted") {
    bool newInverted;
    bool validInverted = true;
    if (command["value"].is<bool>()) {
      newInverted = command["value"].as<bool>();
    } else {
      String value = command["value"].as<String>();
      value.toLowerCase();
      if (value == "true" || value == "1") {
        newInverted = true;
      } else if (value == "false" || value == "0") {
        newInverted = false;
      } else {
        validInverted = false;
      }
    }
    if (validInverted) {
      invertOutput = newInverted;
      EEPROM.put(EEPROM_ADDR_INVERT_OUTPUT, (byte)(invertOutput ? 1 : 0));
      EEPROM.commit();
      applyValveOutput();
      changed = true;
    }
  } else if (id == "kp" || id == "ki" || id == "kd") {
    float newValue = command["value"].is<const char*>()
                         ? command["value"].as<String>().toFloat()
                         : command["value"].as<float>();
    if (isfinite(newValue) && newValue >= 0.0 && newValue <= 100.0) {
      // Fontos: float-ként mentjük, mert a double 8 bájt és átírná a szomszédos EEPROM rekeszeket
      if (id == "kp") {
        Kp = newValue;
        EEPROM.put(EEPROM_ADDR_KP, (float)Kp);
      } else if (id == "ki") {
        Ki = newValue;
        EEPROM.put(EEPROM_ADDR_KI, (float)Ki);
      } else {
        Kd = newValue;
        EEPROM.put(EEPROM_ADDR_KD, (float)Kd);
      }
      EEPROM.commit();
      myPID.SetTunings(Kp, Ki, Kd);
      changed = true;
    }
  } else if (id == "roomTemperature") {
    float newValue = command["value"].is<const char*>()
                         ? command["value"].as<String>().toFloat()
                         : command["value"].as<float>();
    if (isfinite(newValue) && newValue >= -40.0 && newValue <= 80.0) {
      roomTemperature = newValue;
      EEPROM.put(EEPROM_ADDR_ROOM_TEMPERATURE, roomTemperature);
      EEPROM.commit();
      changed = true;
    }
  } else if (id == "roomHumidity") {
    float newValue = command["value"].is<const char*>()
                         ? command["value"].as<String>().toFloat()
                         : command["value"].as<float>();
    if (isfinite(newValue) && newValue >= 0.0 && newValue <= 100.0) {
      roomHumidity = newValue;
      EEPROM.put(EEPROM_ADDR_ROOM_HUMIDITY, roomHumidity);
      EEPROM.commit();
      changed = true;
    }
  } else if (id == "dewPointSafetyMargin") {
    float newValue = command["value"].is<const char*>()
                         ? command["value"].as<String>().toFloat()
                         : command["value"].as<float>();
    if (isfinite(newValue) && newValue >= 0.0 && newValue <= 20.0) {
      dewPointSafetyMargin = newValue;
      EEPROM.put(EEPROM_ADDR_DEWPOINT_SAFETY_MARGIN, dewPointSafetyMargin);
      EEPROM.commit();
      changed = true;
    }
  } else if (id == "forwardSensor" || id == "returnSensor" ||
             id == "sensorRoles") {
    String forwardAddress;
    if (id == "sensorRoles") {
      forwardAddress = command["value"]["forward"].as<String>();
    } else {
      forwardAddress = command["value"].as<String>();
    }
    forwardAddress.trim();
    forwardAddress.toUpperCase();

    bool found = false;
    for (uint8_t i = 0; i < sensorCount; i++) {
      if (sensorAddressFound[i] &&
          (forwardAddress == sensorAddressToHex(sensorAddresses[i]) ||
           forwardAddress == String(i + 1))) {
        forwardSensorIndex = i;
        found = true;
        break;
      }
    }

    if (found) {
      EEPROM.put(EEPROM_ADDR_FORWARD_SENSOR_INDEX, forwardSensorIndex);
      EEPROM.commit();
      changed = true;
    }
  }

  if (changed) {
    Serial.print("[MQTT] Command applied: ");
    Serial.print(id);
    Serial.print("=");
    Serial.println(command["value"].as<String>());
    mqttClient.publish(mqttStatusTopic, createStatusJson().c_str(), true);
  } else {
    Serial.print("[MQTT] Invalid or unsupported command: ");
    Serial.println(id);
  }
}

void reconnectMqtt() {
  unsigned long now = millis();
  if (mqttClient.connected() || WiFi.status() != WL_CONNECTED ||
      now - lastMqttReconnectAttempt < 5000) {
    if (mqttClient.connected() && !lastMqttConnected) {
      Serial.println("[MQTT] Connected");
      lastMqttConnected = true;
    }
    return;
  }

  lastMqttReconnectAttempt = now;
  String clientId = "esbe-mixer-" + String(ESP.getChipId(), HEX);

  Serial.print("[MQTT] Connecting to ");
  Serial.print(mqttBroker);
  Serial.print(":");
  Serial.print(mqttPrimaryPort);
  Serial.print(" as ");
  Serial.println(clientId);

  WiFiClient tcpTest;
  tcpTest.setTimeout(5000);

  Serial.print("[Network] Gateway: ");
  Serial.print(WiFi.gatewayIP());
  Serial.print(", DNS: ");
  Serial.print(WiFi.dnsIP(0));
  Serial.print(", RSSI: ");
  Serial.print(WiFi.RSSI());
  Serial.println(" dBm");
  Serial.print("[Network] MAC: ");
  Serial.println(WiFi.macAddress());

  WiFiClient internetTest;
  internetTest.setTimeout(5000);
  Serial.print("[Network] Internet TCP pre-check: ");
  if (internetTest.connect("1.1.1.1", 80)) {
    Serial.println("reachable");
    internetTest.stop();
  } else {
    Serial.println("blocked or timed out");
  }

  Serial.print("[MQTT] TCP pre-check (primary): ");
  mqttClient.setServer(mqttBroker, mqttPrimaryPort);
  if (tcpTest.connect(mqttBroker, mqttPrimaryPort)) {
    Serial.println("port reachable");
    tcpTest.stop();
  } else {
    Serial.println("connection refused or timed out");
  }

  if (mqttClient.connect(clientId.c_str(), mqttUser, mqttPassword,
                         mqttAvailabilityTopic, 1, true, "offline")) {
    mqttClient.publish(mqttAvailabilityTopic, "online", true);
    mqttClient.subscribe(mqttCommandTopic);
    Serial.println("[MQTT] Connected successfully to primary broker");
    lastMqttConnected = true;
  } else {
    Serial.print("[MQTT] Primary connection failed, state=");
    Serial.println(mqttClient.state());

    Serial.print("[MQTT] Trying fallback broker ");
    Serial.print(mqttFallbackBroker);
    Serial.print(":");
    Serial.println(mqttFallbackPort);

    mqttClient.setServer(mqttFallbackBroker, mqttFallbackPort);
    if (mqttClient.connect(clientId.c_str(), mqttUser, mqttPassword,
                           mqttAvailabilityTopic, 1, true, "offline")) {
      mqttClient.publish(mqttAvailabilityTopic, "online", true);
      mqttClient.subscribe(mqttCommandTopic);
      Serial.println("[MQTT] Connected successfully to fallback broker");
      lastMqttConnected = true;
    } else {
      Serial.print("[MQTT] Fallback connection failed, state=");
      Serial.println(mqttClient.state());
      mqttClient.setServer(mqttBroker, mqttPrimaryPort);
      lastMqttConnected = false;
    }
  }
}

void debugWifiStatus() {
  bool wifiConnected = WiFi.status() == WL_CONNECTED;

  if (wifiConnected && !lastWifiConnected) {
    Serial.println("[WiFi] Connected successfully");
    Serial.print("[WiFi] SSID: ");
    Serial.println(WiFi.SSID());
    Serial.print("[WiFi] IP address: ");
    Serial.println(WiFi.localIP());
    Serial.print("[Web] http://");
    Serial.print(WiFi.localIP());
    Serial.println(":8080/");
  } else if (!wifiConnected && lastWifiConnected) {
    Serial.println("[WiFi] Connection lost");
  } else if (!wifiConnected && WiFi.status() != WL_IDLE_STATUS &&
             millis() - lastWifiStatusLog >= 10000) {
    Serial.print("[WiFi] Waiting for connection to ");
    Serial.print(wifi_ssid);
    Serial.print(", status=");
    Serial.println(WiFi.status());
    lastWifiStatusLog = millis();
  }

  lastWifiConnected = wifiConnected;
}

void ensureWifiConnection() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }

  unsigned long now = millis();
  if (now - lastWifiReconnectAttempt < 10000) {
    return;
  }

  lastWifiReconnectAttempt = now;
  WiFi.begin(wifi_ssid, wifi_password);
}

void setup() {
  sensors.begin();
  Serial.begin(115200);

  sensors.setWaitForConversion(false);
  sensorCount = sensors.getDeviceCount();
  if (sensorCount > MAX_DS18B20_SENSORS) {
    sensorCount = MAX_DS18B20_SENSORS;
  }
  for (uint8_t i = 0; i < sensorCount; i++) {
    sensorAddressFound[i] = sensors.getAddress(sensorAddresses[i], i);
  }

  Serial.println("DS18B20 addresses:");
  for (uint8_t i = 0; i < sensorCount; i++) {
    if (sensorAddressFound[i]) {
      Serial.print("Sensor ");
      Serial.print(i + 1);
      Serial.print(": ");
      Serial.println(sensorAddressToHex(sensorAddresses[i]));
    }
  }
  sensorAddress1Found = sensorCount > 0 && sensorAddressFound[0];
  sensorAddress2Found = sensorCount > 1 && sensorAddressFound[1];
  if (sensorAddress1Found) {
    memcpy(sensorAddress1, sensorAddresses[0], sizeof(DeviceAddress));
  }
  if (sensorAddress2Found) {
    memcpy(sensorAddress2, sensorAddresses[1], sizeof(DeviceAddress));
  }
  
  // EEPROM inicializálás
  EEPROM.begin(512);

  byte savedForwardSensorIndex = 255;
  EEPROM.get(EEPROM_ADDR_FORWARD_SENSOR_INDEX, savedForwardSensorIndex);
  if (savedForwardSensorIndex < sensorCount) {
    forwardSensorIndex = savedForwardSensorIndex;
  } else {
    forwardSensorIndex = 0;
    EEPROM.put(EEPROM_ADDR_FORWARD_SENSOR_INDEX, forwardSensorIndex);
  }
  
  // Téli célhőmérséklet betöltése EEPROM-ból
  float savedWinterTemp;
  EEPROM.get(EEPROM_ADDR_WINTER_TEMP, savedWinterTemp);
  if (savedWinterTemp >= minTempC && savedWinterTemp <= maxTempC) {
    winterTargetTemp = savedWinterTemp;
  } else {
    winterTargetTemp = 28.0;
    EEPROM.put(EEPROM_ADDR_WINTER_TEMP, winterTargetTemp);
    EEPROM.commit();
  }
  
  // Nyári célhőmérséklet betöltése EEPROM-ból
  float savedSummerTemp;
  EEPROM.get(EEPROM_ADDR_SUMMER_TEMP, savedSummerTemp);
  if (savedSummerTemp >= minTempC && savedSummerTemp <= maxTempC) {
    summerTargetTemp = savedSummerTemp;
  } else {
    summerTargetTemp = 18.0;
    EEPROM.put(EEPROM_ADDR_SUMMER_TEMP, summerTargetTemp);
    EEPROM.commit();
  }
  
  // Üzemmód betöltése EEPROM-ból
  byte savedMode;
  EEPROM.get(EEPROM_ADDR_COOLING_MODE, savedMode);
  if (savedMode == 0 || savedMode == 1) {
    isCoolingMode = (savedMode == 1);
  } else {
    // Alapértelmezett: téli fűtés
    isCoolingMode = false;
    EEPROM.put(EEPROM_ADDR_COOLING_MODE, (byte)0);
    EEPROM.commit();
  }
  
  // Aktuális célhőmérséklet beállítása az üzemmód szerint
  targetTempC = isCoolingMode ? summerTargetTemp : winterTargetTemp;
  
  // PWM invertálás betöltése EEPROM-ból
  byte savedInvert;
  EEPROM.get(EEPROM_ADDR_INVERT_OUTPUT, savedInvert);
  if (savedInvert == 0 || savedInvert == 1) {
    invertOutput = (savedInvert == 1);
  } else {
    // Alapértelmezett: normál
    invertOutput = false;
    EEPROM.put(EEPROM_ADDR_INVERT_OUTPUT, (byte)0);
    EEPROM.commit();
  }

  float savedKp;
  EEPROM.get(EEPROM_ADDR_KP, savedKp);
  if (isfinite(savedKp) && savedKp >= 0.0 && savedKp <= 100.0) {
    Kp = savedKp;
  } else {
    EEPROM.put(EEPROM_ADDR_KP, (float)Kp);
  }

  float savedKi;
  EEPROM.get(EEPROM_ADDR_KI, savedKi);
  if (isfinite(savedKi) && savedKi >= 0.0 && savedKi <= 100.0) {
    Ki = savedKi;
  } else {
    EEPROM.put(EEPROM_ADDR_KI, (float)Ki);
  }

  float savedKd;
  EEPROM.get(EEPROM_ADDR_KD, savedKd);
  if (isfinite(savedKd) && savedKd >= 0.0 && savedKd <= 100.0) {
    Kd = savedKd;
  } else {
    EEPROM.put(EEPROM_ADDR_KD, (float)Kd);
  }

  float savedRoomTemperature;
  EEPROM.get(EEPROM_ADDR_ROOM_TEMPERATURE, savedRoomTemperature);
  if (isfinite(savedRoomTemperature) && savedRoomTemperature >= -40.0 &&
      savedRoomTemperature <= 80.0) {
    roomTemperature = savedRoomTemperature;
  } else {
    EEPROM.put(EEPROM_ADDR_ROOM_TEMPERATURE, roomTemperature);
  }

  float savedRoomHumidity;
  EEPROM.get(EEPROM_ADDR_ROOM_HUMIDITY, savedRoomHumidity);
  if (isfinite(savedRoomHumidity) && savedRoomHumidity >= 0.0 &&
      savedRoomHumidity <= 100.0) {
    roomHumidity = savedRoomHumidity;
  } else {
    EEPROM.put(EEPROM_ADDR_ROOM_HUMIDITY, roomHumidity);
  }

  float savedDewPointSafetyMargin;
  EEPROM.get(EEPROM_ADDR_DEWPOINT_SAFETY_MARGIN, savedDewPointSafetyMargin);
  if (isfinite(savedDewPointSafetyMargin) && savedDewPointSafetyMargin >= 0.0 &&
      savedDewPointSafetyMargin <= 20.0) {
    dewPointSafetyMargin = savedDewPointSafetyMargin;
  } else {
    EEPROM.put(EEPROM_ADDR_DEWPOINT_SAFETY_MARGIN, dewPointSafetyMargin);
  }
  EEPROM.commit();

  pinMode(PWM_PIN, OUTPUT); 
  analogWriteRange(1023); // PWM tartomány beállítása
  analogWriteFreq(1000); // 1 kHz PWM

  myPID.SetMode(AUTOMATIC);
  myPID.SetOutputLimits(0, 100);
  myPID.SetTunings(Kp, Ki, Kd);

   // ---- WiFi hálózati csatlakozás ----
   WiFi.mode(WIFI_STA);
   WiFi.hostname("MixerControl");
   WiFi.setHostname("MixerControl");
   WiFi.setSleepMode(WIFI_NONE_SLEEP);
   WiFi.setOutputPower(20.5);
   WiFi.setAutoReconnect(true);
   WiFi.persistent(false);
   WiFi.onStationModeDisconnected([](const WiFiEventStationModeDisconnected& event) {
     Serial.print("[WiFi] Disconnected, reason=");
     Serial.print(event.reason);
     Serial.print(" (");
     Serial.print(wifiDisconnectReason(event.reason));
     Serial.println(")");
   });
   WiFi.onStationModeGotIP([](const WiFiEventStationModeGotIP& event) {
     Serial.println("[WiFi] Got IP");
     Serial.print("[WiFi] IP address: ");
     Serial.println(event.ip);
     Serial.print("[WiFi] RSSI: ");
     Serial.print(WiFi.RSSI());
     Serial.println(" dBm");
     Serial.print("[Web] http://");
     Serial.print(event.ip);
     Serial.println(":8080/");
   });
   WiFi.begin(wifi_ssid, wifi_password);

  // ---- MQTT konfiguráció ----
  mqttClient.setServer(mqttBroker, mqttPrimaryPort);
  mqttClient.setBufferSize(512);
  mqttClient.setKeepAlive(30);
  mqttClient.setCallback(mqttCallback);

  // ---- Webszerver útvonalak ---- 
  server.on("/", []() { 
    server.send(200, "text/html", htmlPage()); 
  });

  server.on("/status", []() { 
    float dewPoint = calculateDewPoint(roomTemperature, roomHumidity);
    float minWaterTemp = dewPoint + dewPointSafetyMargin;
    bool condensationWarning = isCoolingMode && (measuredTempC < minWaterTemp);
    
    String json = "{";
    json += "\"temperatures\":" + createTemperaturesJson() + ",";
    json += "\"forwardSensorAddress\":\"" + forwardSensorAddressHex() + "\",";
    json += "\"szelep\":" + String(appliedValveOutput(), 1) + ","; 
    json += "\"cel\":" + String(targetTempC, 1) + ",";
    json += "\"error\":" + String(targetTempC - measuredTempC, 1) + ",";
    json += "\"mode\":\"" + String(isCoolingMode ? "❄️ Nyári hűtés" : "🔥 Téli fűtés") + "\",";
    json += "\"dewpoint\":" + String(dewPoint, 1) + ",";
    json += "\"mintemp\":" + String(minWaterTemp, 1) + ",";
    json += "\"roomTemperature\":" + String(roomTemperature, 1) + ",";
    json += "\"roomHumidity\":" + String(roomHumidity, 1) + ",";
    json += "\"dewPointSafetyMargin\":" + String(dewPointSafetyMargin, 1) + ",";
    json += "\"warning\":" + String(condensationWarning ? "true" : "false") + ",";
    json += "\"inverted\":" + String(invertOutput ? "true" : "false") + ",";
    json += "\"kp\":" + String(Kp, 1) + ",";
    json += "\"ki\":" + String(Ki, 2) + ",";
    json += "\"kd\":" + String(Kd, 1);
    json += "}"; 
    server.send(200, "application/json", json); 
  }); 
  
  server.on("/set", HTTP_POST, []() { 
    if (server.hasArg("cel")) { 
      float newTemp = server.arg("cel").toFloat();
      // Csak akkor változtassuk meg, ha érvényes tartományban van
      if (newTemp >= minTempC && newTemp <= maxTempC) {
        targetTempC = newTemp;
        
        // Az aktuális üzemmódnak megfelelő hőmérséklet mentése
        if (isCoolingMode) {
          summerTargetTemp = newTemp;
          EEPROM.put(EEPROM_ADDR_SUMMER_TEMP, summerTargetTemp);
        } else {
          winterTargetTemp = newTemp;
          EEPROM.put(EEPROM_ADDR_WINTER_TEMP, winterTargetTemp);
        }
        
        EEPROM.commit();
        if (sensor1Valid) {
          myPID.Compute();
          applyValveOutput();
        }
        delay(10); // EEPROM írás befejezésének várakozása
      }
    } 
    server.sendHeader("Location", "/"); 
    server.send(303); 
  }); 
  
  server.on("/setPID", HTTP_POST, []() {
    if (server.hasArg("kp") && server.hasArg("ki") && server.hasArg("kd")) {
      Kp = server.arg("kp").toFloat();
      Ki = server.arg("ki").toFloat();
      Kd = server.arg("kd").toFloat();
      
      // PID paraméterek frissítése
      myPID.SetTunings(Kp, Ki, Kd);
      EEPROM.put(EEPROM_ADDR_KP, (float)Kp);
      EEPROM.put(EEPROM_ADDR_KI, (float)Ki);
      EEPROM.put(EEPROM_ADDR_KD, (float)Kd);
      EEPROM.commit();
    }
    server.sendHeader("Location", "/");
    server.send(303);
  });
  
  server.on("/mode", HTTP_POST, []() {
    if (server.hasArg("mode")) {
      String mode = server.arg("mode");
      if (mode == "heating") {
        isCoolingMode = false;
        targetTempC = winterTargetTemp;  // Automatikus váltás téli hőmérsékletre
      } else if (mode == "cooling") {
        isCoolingMode = true;
        targetTempC = summerTargetTemp;  // Automatikus váltás nyári hőmérsékletre
      }
      // Üzemmód mentése EEPROM-ba
      EEPROM.put(EEPROM_ADDR_COOLING_MODE, (byte)(isCoolingMode ? 1 : 0));
      EEPROM.commit();
      delay(10); // EEPROM írás befejezésének várakozása
    }
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.on("/sensorRoles", HTTP_POST, []() {
    if (server.hasArg("forward")) {
      String forward = server.arg("forward");
      forward.trim();
      forward.toUpperCase();
      for (uint8_t i = 0; i < sensorCount; i++) {
        if (sensorAddressFound[i] &&
            (forward == sensorAddressToHex(sensorAddresses[i]) ||
             forward == String(i + 1))) {
          forwardSensorIndex = i;
          break;
        }
      }
      EEPROM.put(EEPROM_ADDR_FORWARD_SENSOR_INDEX, forwardSensorIndex);
      EEPROM.commit();
    }
    server.sendHeader("Location", "/");
    server.send(303);
  });
  
  server.on("/invert", HTTP_POST, []() {
    // PWM kimenet invertálása
    invertOutput = !invertOutput;
    EEPROM.put(EEPROM_ADDR_INVERT_OUTPUT, (byte)(invertOutput ? 1 : 0));
    EEPROM.commit();
    applyValveOutput();
    delay(10); // EEPROM írás befejezésének várakozása
    
    server.sendHeader("Location", "/");
    server.send(303);
  }); 
  
  // ---- ArduinoOTA konfiguráció ----
  ArduinoOTA.setHostname("HVAC-MixerControl");
  ArduinoOTA.setPassword(ota_password);
  
  ArduinoOTA.onStart([]() {
    String type;
    if (ArduinoOTA.getCommand() == U_FLASH) {
      type = "sketch";
    } else { // U_SPIFFS
      type = "filesystem";
    }
  });
  
  ArduinoOTA.onEnd([]() {
  });
  
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
  });
  
  ArduinoOTA.onError([](ota_error_t error) {
  });
  
  ArduinoOTA.begin();
  
  server.begin();
}

void loop() {
  // OTA frissítés kezelése
  ArduinoOTA.handle();

  ensureWifiConnection();
  debugWifiStatus();
  reconnectMqtt();
  if (!mqttClient.connected() && lastMqttConnected) {
    Serial.println("[MQTT] Connection lost");
    lastMqttConnected = false;
  }
  mqttClient.loop();
  
  // Webszerver kezelése - FOLYAMATOSAN, blokkolás nélkül!
  server.handleClient();
  
  unsigned long currentMillis = millis();

  if (currentMillis - lastHeartbeat >= heartbeatInterval) {
    lastHeartbeat = currentMillis;
    publishHeartbeat();
  }
  
  // Nem-blokkoló hőmérséklet mérés
  if (!temperatureRequested && (currentMillis - lastMeasurement >= waitTime)) {
    // Aszinkron hőmérséklet kérés indítása
    sensors.requestTemperatures();
    temperatureRequested = true;
    lastMeasurement = currentMillis;
  }
  
  // Ha a hőmérséklet olvasás kész (DS18B20 konverzió ~750ms)
  if (temperatureRequested && (currentMillis - lastMeasurement >= temperatureConversionTime)) {
    for (uint8_t i = 0; i < sensorCount; i++) {
      if (sensorAddressFound[i]) {
        sensorTemperatures[i] = sensors.getTempC(sensorAddresses[i]);
        sensorValid[i] = isSensorReadingValid(sensorTemperatures[i]);
      } else {
        sensorTemperatures[i] = DEVICE_DISCONNECTED_C;
        sensorValid[i] = false;
      }
    }

    if (forwardSensorIndex < sensorCount) {
      measuredTempC = sensorValid[forwardSensorIndex]
                          ? sensorTemperatures[forwardSensorIndex]
                          : DEVICE_DISCONNECTED_C;
    } else {
      measuredTempC = DEVICE_DISCONNECTED_C;
    }
    sensor1Valid = isSensorReadingValid(measuredTempC);

    measuredTempC2 = DEVICE_DISCONNECTED_C;
    sensor2Valid = false;
    for (uint8_t i = 0; i < sensorCount; i++) {
      if (i != forwardSensorIndex && sensorValid[i]) {
        measuredTempC2 = sensorTemperatures[i];
        sensor2Valid = true;
        break;
      }
    }
    temperatureRequested = false;

    if (!sensor1Valid) {
      myPID.SetMode(MANUAL);
      output = 0;
      analogWrite(PWM_PIN, pwmMin);
    } else {
      myPID.SetMode(AUTOMATIC);
    }
    
    // Harmatpont számítása
    float dewPoint = calculateDewPoint(roomTemperature, roomHumidity);
    float minSafeWaterTemp = dewPoint + dewPointSafetyMargin;
    
    // Eredeti célhőmérséklet tárolása
    float originalTargetTemp = targetTempC;
    
    // Harmatpont-kompenzált szabályzás nyári üzemben
    if (isCoolingMode) {
      // Nyári hűtés: vízhőmérséklet NEM lehet harmatpont alatt!
      if (targetTempC < minSafeWaterTemp) {
        targetTempC = minSafeWaterTemp;
      }
    }
    // Téli üzemben nincs harmatpont-korlátozás

    // ---- PID számítás ----
    if (sensor1Valid) {
      myPID.Compute();
    }

    // ---- PID -> PWM kiírás ----
    applyValveOutput();

    // Célhőmérséklet visszaállítása az eredeti értékre a következő ciklushoz
    targetTempC = originalTargetTemp;
    
    //adaptivePID(); // Dinamikus PID hangolás

    if (mqttClient.connected()) {
      mqttClient.publish(mqttStatusTopic,
                         createStatusJson().c_str(),
                         true);
    }
  }
}
