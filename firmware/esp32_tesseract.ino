#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <DHT.h>

// =====================================================================
// SENSORS CONFIGURATION
// =====================================================================
#define DHT_PIN 4
#define DHT_TYPE DHT11

DHT dht(DHT_PIN, DHT_TYPE);

// Placeholders for future sensors
#define ENABLE_DOOR_SENSOR   0 // Set to 1 when Reed switch is connected to PIN 18
#define ENABLE_WEIGHT_SENSOR 0 // Set to 1 when HX711 load cell is connected to DT 32, SCK 33

#if ENABLE_DOOR_SENSOR
  #define DOOR_SENSOR_PIN 18
#endif

#if ENABLE_WEIGHT_SENSOR
  #include "HX711.h"
  #define HX711_DT 32
  #define HX711_SCK 33
  HX711 scale;
  const float medicineThreshold = 10.0;
#endif

// =====================================================================
// GLOBAL CLOUD API CONFIGURATION (Vercel Production)
// =====================================================================
const char* API_URL = "https://tesseract-med-tracker.vercel.app/api/action";

// =====================================================================
// ACCESS POINT & CAPTIVE PORTAL CONFIGURATION
// =====================================================================
const char* AP_SSID = "Tesseract-Medicine";
const char* AP_PASS = "12345678"; // Min 8 chars or leave empty "" for open network

IPAddress ap_IP(192, 168, 4, 1);
IPAddress ap_Gateway(192, 168, 4, 1);
IPAddress ap_Subnet(255, 255, 255, 0);

const byte DNS_PORT = 53;
DNSServer dnsServer;
WebServer server(80);
Preferences preferences;

bool isAPMode = false;
String savedSSID = "";
String savedPassword = "";

// =====================================================================
// SENSOR VARIABLES & TIMERS
// =====================================================================
float temperature = 0.0;
float humidity = 0.0;
float currentWeight = 50.0;
bool doorOpen = false;

unsigned long lastSensorRead = 0;
const unsigned long SENSOR_READ_INTERVAL_MS = 2000;  // Read DHT11 every 2s

unsigned long lastCloudSync = 0;
const unsigned long CLOUD_SYNC_INTERVAL_MS = 10000;  // Push to Vercel every 10s

// =====================================================================
// CLOUD HTTPS DISPATCHER
// =====================================================================
void sendApiAction(String action, String payload) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Cloud Error] Wi-Fi disconnected. Cannot send data.");
    return;
  }

  WiFiClientSecure client;
  client.setInsecure(); // Connect to Vercel HTTPS without hardcoding SSL certs

  HTTPClient http;
  http.setTimeout(8000);

  if (http.begin(client, API_URL)) {
    http.addHeader("Content-Type", "application/json");

    String requestBody = "{\"action\":\"" + action + "\", \"payload\":" + payload + "}";
    Serial.print("[Cloud API] POST " + action + "... ");

    int httpResponseCode = http.POST(requestBody);
    if (httpResponseCode > 0) {
      Serial.println("Code: " + String(httpResponseCode));
      if (httpResponseCode == 200) {
        Serial.println("  Cloud response: " + http.getString());
      } else {
        Serial.println("  Cloud response: " + http.getString());
      }
    } else {
      Serial.println("Error: " + http.errorToString(httpResponseCode));
    }
    http.end();
  } else {
    Serial.println("[Cloud Error] Unable to connect to host: " + String(API_URL));
  }
}

void pushCloudTelemetry(float temp, float hum, float weight, bool door, int battery = 98) {
  String payload = "{";
  payload += "\"temperature\":" + String(temp, 1) + ",";
  payload += "\"humidity\":" + String(hum, 1) + ",";
  payload += "\"weight\":" + String(weight, 1) + ",";
  payload += "\"doorOpen\":" + String(door ? "true" : "false") + ",";
  payload += "\"battery\":" + String(battery);
  payload += "}";

  sendApiAction("REPORT_TELEMETRY", payload);
}

// =====================================================================
// HTML PAGES: CAPTIVE PORTAL (AP MODE) & LOCAL DASHBOARD (ONLINE MODE)
// =====================================================================

// 1. Wi-Fi Configuration Portal (When in AP Mode)
void handlePortalRoot() {
  // Scan for nearby Wi-Fi networks
  int n = WiFi.scanNetworks();
  String options = "";
  if (n == 0) {
    options = "<option disabled>No networks found</option>";
  } else {
    for (int i = 0; i < n; ++i) {
      String ssidName = WiFi.SSID(i);
      int rssi = WiFi.RSSI(i);
      options += "<option value='" + ssidName + "'>" + ssidName + " (" + String(rssi) + " dBm)</option>";
    }
  }

  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Tesseract Wi-Fi Setup</title>
<style>
* { box-sizing: border-box; }
body {
  font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
  background: #0f172a;
  color: #f8fafc;
  margin: 0;
  padding: 24px;
}
.card {
  max-width: 440px;
  margin: 20px auto;
  background: #1e293b;
  border-radius: 16px;
  padding: 28px;
  box-shadow: 0 10px 25px rgba(0,0,0,0.4);
}
h2 { margin: 0 0 8px 0; font-size: 22px; color: #38bdf8; text-align: center; }
p { font-size: 14px; color: #94a3b8; text-align: center; margin-bottom: 24px; }
label { display: block; font-size: 13px; font-weight: 600; margin-bottom: 6px; color: #cbd5e1; }
select, input[type="text"], input[type="password"] {
  width: 100%;
  padding: 12px 14px;
  margin-bottom: 18px;
  background: #0f172a;
  border: 1px solid #334155;
  border-radius: 8px;
  color: white;
  font-size: 15px;
}
select:focus, input:focus { outline: none; border-color: #38bdf8; }
button {
  width: 100%;
  background: #0284c7;
  color: white;
  border: none;
  padding: 14px;
  border-radius: 8px;
  font-size: 16px;
  font-weight: bold;
  cursor: pointer;
  transition: background 0.2s;
}
button:hover { background: #0369a1; }
.note { font-size: 12px; color: #64748b; text-align: center; margin-top: 16px; }
</style>
</head>
<body>
<div class="card">
  <h2>💊 Tesseract IoT Setup</h2>
  <p>Select your Wi-Fi network to connect this device to the global cloud dashboard.</p>
  <form action="/save" method="POST">
    <label for="ssid">Available Wi-Fi Networks:</label>
    <select name="ssid" id="ssid" onchange="checkCustom(this)">
)rawliteral" + options + R"rawliteral(
      <option value="__custom__">+ Enter Hidden / Other Network</option>
    </select>
    
    <div id="customDiv" style="display:none;">
      <label for="custom_ssid">Network Name (SSID):</label>
      <input type="text" name="custom_ssid" id="custom_ssid" placeholder="Enter Wi-Fi name">
    </div>

    <label for="password">Wi-Fi Password:</label>
    <input type="password" name="password" id="password" placeholder="Enter password (leave empty if open)">

    <button type="submit">Connect to Wi-Fi</button>
  </form>
  <div class="note">Device will reboot and connect automatically.</div>
</div>

<script>
function checkCustom(select) {
  var customDiv = document.getElementById("customDiv");
  if (select.value === "__custom__") {
    customDiv.style.display = "block";
  } else {
    customDiv.style.display = "none";
  }
}
</script>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

// 2. Handle Wi-Fi Save Request
void handleSaveWifi() {
  String selectedSSID = server.arg("ssid");
  if (selectedSSID == "__custom__") {
    selectedSSID = server.arg("custom_ssid");
  }
  String enteredPass = server.arg("password");

  if (selectedSSID.length() == 0) {
    server.send(400, "text/html", "<h3>Error: Wi-Fi Name cannot be empty. <a href='/'>Go back</a></h3>");
    return;
  }

  // Save to ESP32 Flash Memory (NVS)
  preferences.begin("tesseract", false);
  preferences.putString("ssid", selectedSSID);
  preferences.putString("password", enteredPass);
  preferences.end();

  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Saved - Connecting...</title>
<style>
body { font-family: sans-serif; background: #0f172a; color: white; text-align: center; padding: 40px 20px; }
.card { max-width: 400px; margin: auto; background: #1e293b; padding: 30px; border-radius: 16px; }
h2 { color: #22c55e; }
p { color: #94a3b8; font-size: 15px; }
.spinner { border: 4px solid #334155; border-top: 4px solid #38bdf8; border-radius: 50%; width: 40px; height: 40px; animation: spin 1s linear infinite; margin: 20px auto; }
@keyframes spin { 0% { transform: rotate(0deg); } 100% { transform: rotate(360deg); } }
</style>
</head>
<body>
<div class="card">
  <h2>Credentials Saved!</h2>
  <div class="spinner"></div>
  <p>Connecting to <strong>)rawliteral" + selectedSSID + R"rawliteral(</strong>...</p>
  <p>The device will now join your Wi-Fi and start streaming live data to the Tesseract Cloud.</p>
</div>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
  delay(2000);

  // Restart ESP32 to connect with new credentials
  ESP.restart();
}

// 3. Online Mode Local Web Dashboard (When connected to Wi-Fi)
void handleOnlineRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Tesseract Smart Medicine Monitor</title>
<style>
body { font-family: Arial, sans-serif; background: #0f172a; color: white; text-align: center; margin: 0; padding: 30px; }
.container { max-width: 700px; margin: auto; }
h1 { margin-bottom: 6px; }
.cloud-link { color: #38bdf8; text-decoration: none; font-weight: bold; }
.cards { display: flex; gap: 20px; justify-content: center; flex-wrap: wrap; margin-top: 25px; }
.card { background: #1e293b; border-radius: 15px; padding: 25px; width: 200px; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }
.title { color: #94a3b8; font-size: 15px; }
.value { font-size: 42px; font-weight: bold; margin-top: 10px; }
.unit { font-size: 20px; color: #94a3b8; }
.status { margin-top: 25px; color: #22c55e; font-size: 17px; }
.reset-btn { margin-top: 30px; background: #dc2626; color: white; border: none; padding: 10px 18px; border-radius: 8px; cursor: pointer; font-size: 14px; }
</style>
</head>
<body>
<div class="container">
<h1>💊 Tesseract Medicine Monitor</h1>
<p style="color:#94a3b8">Connected to <strong>)rawliteral" + WiFi.SSID() + R"rawliteral(</strong> | Global: <a class="cloud-link" href="https://tesseract-med-tracker.vercel.app" target="_blank">Vercel Dashboard</a></p>

<div class="cards">
  <div class="card">
    <div class="title">Temperature</div>
    <div class="value"><span id="temperature">--</span><span class="unit">°C</span></div>
  </div>
  <div class="card">
    <div class="title">Humidity</div>
    <div class="value"><span id="humidity">--</span><span class="unit">%</span></div>
  </div>
  <div class="card">
    <div class="title">Weight (Planned)</div>
    <div class="value"><span id="weight">50.0</span><span class="unit">g</span></div>
  </div>
</div>

<div class="status">🟢 ONLINE &amp; SYNCING WITH CLOUD</div>
<p id="update" style="color:#64748b; font-size:13px">Loading data...</p>

<form action="/reset-wifi" method="POST" onsubmit="return confirm('Forget saved Wi-Fi and return to Access Point setup mode?');">
  <button class="reset-btn" type="submit">Change Wi-Fi Network</button>
</form>
</div>

<script>
function updateData() {
  fetch("/data")
  .then(r => r.json())
  .then(d => {
    document.getElementById("temperature").innerText = d.temperature.toFixed(1);
    document.getElementById("humidity").innerText = d.humidity.toFixed(1);
    document.getElementById("update").innerText = "Last read: " + new Date().toLocaleTimeString();
  });
}
setInterval(updateData, 2000);
updateData();
</script>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

void handleData() {
  String json = "{";
  json += "\"temperature\":" + String(temperature, 1) + ",";
  json += "\"humidity\":" + String(humidity, 1) + ",";
  json += "\"weight\":" + String(currentWeight, 1) + ",";
  json += "\"doorOpen\":" + String(doorOpen ? "true" : "false");
  json += "}";

  server.send(200, "application/json", json);
}

// 4. Reset Wi-Fi Endpoint (Clears flash and opens AP mode again)
void handleResetWifi() {
  preferences.begin("tesseract", false);
  preferences.clear();
  preferences.end();

  server.send(200, "text/html", "<h3>Wi-Fi credentials erased. Restarting into Setup AP mode...</h3>");
  delay(2000);
  ESP.restart();
}

// =====================================================================
// START CAPTIVE PORTAL AP MODE
// =====================================================================
void startAccessPointMode() {
  isAPMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(ap_IP, ap_Gateway, ap_Subnet);
  WiFi.softAP(AP_SSID, AP_PASS);

  Serial.println("\n==================================================");
  Serial.println("   [AP MODE] Tesseract Setup Access Point Started  ");
  Serial.println("==================================================");
  Serial.print("SSID: ");
  Serial.println(AP_SSID);
  Serial.print("Password: ");
  Serial.println(AP_PASS);
  Serial.print("AP IP Address: ");
  Serial.println(WiFi.softAPIP());
  Serial.println("Connect phone and visit: http://192.168.4.1");
  Serial.println("==================================================\n");

  // Captive Portal DNS redirection: redirect all domains (*) to the AP IP
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());

  // Web routes for captive portal and OS detection triggers
  server.on("/", handlePortalRoot);
  server.on("/save", HTTP_POST, handleSaveWifi);

  // Common OS captive portal check endpoints:
  server.on("/generate_204", handlePortalRoot);        // Android
  server.on("/hotspot-detect.html", handlePortalRoot); // iOS / Apple
  server.on("/canonical.html", handlePortalRoot);
  server.on("/ncsi.txt", handlePortalRoot);            // Windows
  server.onNotFound(handlePortalRoot);                 // Any other unknown URL redirects to portal

  server.begin();
  Serial.println("[Web Server] Captive portal running on port 80");
}

// =====================================================================
// WIFI CONNECTION MANAGER
// =====================================================================
bool connectToSavedWifi() {
  preferences.begin("tesseract", true);
  savedSSID = preferences.getString("ssid", "");
  savedPassword = preferences.getString("password", "");
  preferences.end();

  if (savedSSID.length() == 0) {
    Serial.println("\n[WiFi] No saved Wi-Fi credentials found in flash memory.");
    return false;
  }

  Serial.println("\n[WiFi] Found saved credentials for: " + savedSSID);
  Serial.print("[WiFi] Connecting to Wi-Fi");

  WiFi.mode(WIFI_STA);
  WiFi.begin(savedSSID.c_str(), savedPassword.c_str());

  // Try connecting for up to 15 seconds
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] Connected successfully!");
    Serial.print("[WiFi] IP Address: ");
    Serial.println(WiFi.localIP());
    return true;
  } else {
    Serial.println("\n[WiFi] Failed to connect to " + savedSSID + " (Signal out of range or wrong password).");
    return false;
  }
}

// =====================================================================
// SETUP
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("==================================================");
  Serial.println("   TESSERACT SMART MEDICINE MONITOR (GLOBAL IoT)  ");
  Serial.println("==================================================");

  // 1. Initialize Active Sensors (DHT11 on GPIO 4)
  dht.begin();
  Serial.println("[Sensors] DHT11 initialized on GPIO 4");

  // 2. Initialize Planned Sensors (Placeholders)
#if ENABLE_DOOR_SENSOR
  pinMode(DOOR_SENSOR_PIN, INPUT_PULLUP);
  doorOpen = (digitalRead(DOOR_SENSOR_PIN) == HIGH);
  Serial.println("[Sensors] Reed switch active on GPIO 18");
#else
  Serial.println("[Sensors] Reed switch: DISABLED (Placeholder)");
#endif

#if ENABLE_WEIGHT_SENSOR
  scale.begin(HX711_DT, HX711_SCK);
  scale.set_scale(2280.f);
  scale.tare();
  if (scale.is_ready()) currentWeight = scale.get_units(5);
  Serial.println("[Sensors] HX711 load cell active on GPIO 32/33");
#else
  Serial.println("[Sensors] Load cell: DISABLED (Placeholder 50.0g)");
#endif

  // 3. Connect to saved Wi-Fi, or fallback to Captive Portal AP
  if (!connectToSavedWifi()) {
    // If no credentials or connection failed, become an Access Point for configuration
    startAccessPointMode();
  } else {
    // Online mode: Start local diagnostic server & send initial cloud boot telemetry
    server.on("/", handleOnlineRoot);
    server.on("/data", handleData);
    server.on("/reset-wifi", HTTP_POST, handleResetWifi);
    server.begin();
    Serial.println("[Web Server] Local monitor started on port 80");

    // Read initial DHT11 values
    float initT = dht.readTemperature();
    float initH = dht.readHumidity();
    if (!isnan(initT) && !isnan(initH)) {
      temperature = initT;
      humidity = initH;
    }
    pushCloudTelemetry(temperature, humidity, currentWeight, doorOpen, 100);
  }
}

// =====================================================================
// MAIN LOOP
// =====================================================================
void loop() {
  // If in AP Mode, handle DNS and Captive Portal requests exclusively
  if (isAPMode) {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(5);
    return;
  }

  // Handle local dashboard client requests
  server.handleClient();

  // If Wi-Fi drops while running, attempt reconnect
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Connection lost. Attempting reconnect...");
    WiFi.reconnect();
    delay(1000);
    return;
  }

  unsigned long currentMillis = millis();

  // -------------------------------------------------------------------
  // 1. Read DHT11 (Every 2 seconds, non-blocking)
  // -------------------------------------------------------------------
  if (currentMillis - lastSensorRead >= SENSOR_READ_INTERVAL_MS) {
    float newT = dht.readTemperature();
    float newH = dht.readHumidity();

    if (!isnan(newT) && !isnan(newH)) {
      temperature = newT;
      humidity = newH;
      Serial.print("[DHT11] Temp: ");
      Serial.print(temperature, 1);
      Serial.print(" °C | Humidity: ");
      Serial.print(humidity, 1);
      Serial.println(" %");
    } else {
      Serial.println("[DHT11] Warning: Read failed");
    }
    lastSensorRead = currentMillis;
  }

  // -------------------------------------------------------------------
  // 2. Door Sensor Check (Placeholder)
  // -------------------------------------------------------------------
#if ENABLE_DOOR_SENSOR
  bool currentDoorState = (digitalRead(DOOR_SENSOR_PIN) == HIGH);
  if (currentDoorState != doorOpen) {
    doorOpen = currentDoorState;
    sendApiAction(doorOpen ? "OPEN_DOOR" : "CLOSE_DOOR", "{}");
  }
#endif

  // -------------------------------------------------------------------
  // 3. Weight Sensor Check (Placeholder)
  // -------------------------------------------------------------------
#if ENABLE_WEIGHT_SENSOR
  if (scale.is_ready()) {
    currentWeight = scale.get_units(3);
  }
#endif

  // -------------------------------------------------------------------
  // 4. Global Cloud Telemetry Push (Every 10 seconds to Vercel)
  // -------------------------------------------------------------------
  if (currentMillis - lastCloudSync >= CLOUD_SYNC_INTERVAL_MS) {
    if (temperature > 0.0 || humidity > 0.0) {
      Serial.println("[Cloud] Pushing live telemetry to global Vercel API...");
      pushCloudTelemetry(temperature, humidity, currentWeight, doorOpen, 98);
    }
    lastCloudSync = currentMillis;
  }

  delay(10);
}
