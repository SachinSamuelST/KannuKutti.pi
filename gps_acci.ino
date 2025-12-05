#include <Wire.h>
#include <MPU6050_light.h>
#include <TinyGPS++.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>

// ========== WIFI CREDENTIALS ==========
const char* ssid = "pi";
const char* password = "raspberrypi";

// ========== GPS PINS ==========
#define GPS_RX 16
#define GPS_TX 17

// ========== THRESHOLDS ==========
#define SPEED_LIMIT 2.0
#define ACCIDENT_TILT 30
#define ACCEL_THRESHOLD 0.5
#define RASH_SWERVE 80

// ========== FILTERING PARAMETERS ==========
const float alpha = 0.4;

// ========== OBJECTS ==========
TinyGPSPlus gps;
HardwareSerial GPSserial(1);
MPU6050 mpu(Wire);
WebServer server(80);
WiFiUDP udp;

// ========== VARIABLES ==========
float ax, ay, az, gx, gy, gz;
float filteredAx = 0, filteredAy = 0, filteredAz = 0;
float filteredGx = 0, filteredGy = 0, filteredGz = 0;
float pitch = 0, roll = 0;

String lastAlert = "";
String lastUDPMessage = "";
unsigned long lastAlertTime = 0;
const unsigned long alertCooldown = 3000;
const int udpPort = 8888;
char incomingPacket[255];

unsigned long lastTime = 0;
float dt;
unsigned long accidentStartTime = 0;
const unsigned long accidentDetectionDelay = 150;

void sendAlert(const char *alertType, float value);
void setupWebServer();

void setDLPF() {
  Wire.beginTransmission(0x68);
  Wire.write(0x1A);
  Wire.write(0x03);
  Wire.endTransmission();
}

void scanNetworks() {
  Serial.println("Scanning WiFi networks...");
  int n = WiFi.scanNetworks();
  if (n == 0) Serial.println("No networks found");
  else {
    for (int i = 0; i < n; ++i) {
      Serial.print(i + 1);
      Serial.print(": ");
      Serial.print(WiFi.SSID(i));
      Serial.print(" (");
      Serial.print(WiFi.RSSI(i));
      Serial.print(" dBm) ");
      Serial.println((WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? "Open" : "Encrypted");
      delay(10);
    }
  }
}

// ===== Web Server Setup =====
void setupWebServer() {
  server.on("/", []() {
    String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'>";
    html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
    html += "<title>Vehicle Monitoring</title>";
    html += "<style>";

    html += "body{margin:0;font-family:'Segoe UI',sans-serif;background:linear-gradient(135deg,#0f2027,#203a43,#2c5364);color:#fff;text-align:center;}";
    html += "h1{margin-top:25px;font-size:2.2em;text-shadow:0 0 10px #00bfff;}";
    html += ".container{display:flex;flex-direction:column;align-items:center;gap:20px;padding:20px;}";
    html += ".card{background:rgba(255,255,255,0.08);padding:20px;width:85%;max-width:500px;border-radius:15px;box-shadow:0 0 15px rgba(0,0,0,0.5);transition:0.4s ease;}";
    html += ".card:hover{transform:translateY(-5px);box-shadow:0 0 25px rgba(0,191,255,0.7);}";
    html += "h2{margin-bottom:10px;color:#00bfff;}";
    html += "p{font-size:1.3em;margin:0;}";
    html += "#alert{color:#ff4444;font-weight:bold;font-size:1.4em;text-shadow:0 0 10px red;}";
    html += "#udp{color:#1e90ff;font-weight:bold;}";
    html += "#accel{font-family:'Courier New',monospace;font-size:1.3em;color:#00ff99;}";
    html += "#time{color:#ccc;font-size:0.95em;}";
    html += ".status-bar{height:6px;width:100%;border-radius:5px;margin-top:10px;transition:width 0.3s;}";
    html += "</style></head><body>";

    html += "<h1>🚗 Vehicle Monitoring Dashboard</h1>";
    html += "<div class='container'>";
    html += "<div class='card'><h2>⚠️ Latest Alert</h2><p id='alert'>Loading...</p><div id='alertBar' class='status-bar' style='background:red;width:0%'></div></div>";
    html += "<div class='card'><h2>📡 UDP Message</h2><p id='udp'>Waiting...</p></div>";
    html += "<div class='card'><h2>📈 Acceleration</h2><p id='accel'>--</p></div>";
    html += "<div class='card'><h2>🕒 Last Updated</h2><p id='time'>--</p></div>";
    html += "</div>";

    html += "<script>";
    html += "async function updateData(){";
    html += "try{const r=await fetch('/data?nocache='+Date.now());const d=await r.json();";
    html += "document.getElementById('alert').innerHTML=d.alert;";
    html += "document.getElementById('udp').innerHTML=d.udp;";
    html += "document.getElementById('accel').innerHTML=d.accel.toFixed(2)+' g';";
    html += "document.getElementById('time').innerHTML=new Date().toLocaleTimeString();";
    html += "let bar=document.getElementById('alertBar');";
    html += "if(d.alert.includes('Accident')){bar.style.width='100%';bar.style.background='red';}";
    html += "else if(d.alert.includes('Rash')){bar.style.width='70%';bar.style.background='orange';}";
    html += "else{bar.style.width='0%';}";
    html += "}catch(e){console.error(e);}}";
    html += "setInterval(updateData,1000);updateData();";
    html += "</script>";

    html += "</body></html>";
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");
    server.send(200, "text/html", html);
  });

  // JSON endpoint
  server.on("/data", []() {
    String json = "{";
    json += "\"alert\":\"" + lastAlert + "\",";
    json += "\"udp\":\"" + lastUDPMessage + "\",";
    json += "\"accel\":" + String(filteredAz, 2) + ",";
    if (gps.location.isValid()) {
      json += "\"lat\":" + String(gps.location.lat(), 6) + ",";
      json += "\"lng\":" + String(gps.location.lng(), 6);
    } else {
      json += "\"lat\":12.9716,\"lng\":77.5946";  // Bengaluru default
    }
    json += "}";
    server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");
    server.send(200, "application/json", json);
  });
}

void setup() {
  Serial.begin(115200);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  scanNetworks();

  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);

  WiFi.begin(ssid, password);
  unsigned long startAttemptTime = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 15000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi Connected!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nFailed to connect to WiFi");
  }

  udp.begin(udpPort);
  Serial.print("UDP listening on port ");
  Serial.println(udpPort);

  setupWebServer();
  server.begin();
  Serial.println("Web Server started!");

  GPSserial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);

  Wire.begin();
  setDLPF();

  byte status = mpu.begin();
  if (status != 0) {
    Serial.print("MPU6050 init failed! Status: ");
    Serial.println(status);
    while (1);
  }
  Serial.println("MPU6050 ready");

  mpu.calcOffsets(true, true);
  mpu.update();

  filteredAx = mpu.getAccX();
  filteredAy = mpu.getAccY();
  filteredAz = mpu.getAccZ();

  filteredGx = mpu.getGyroX();
  filteredGy = mpu.getGyroY();
  filteredGz = mpu.getGyroZ();

  lastTime = millis();
}

void loop() {
  server.handleClient();

  int packetSize = udp.parsePacket();
  if (packetSize) {
    int len = udp.read(incomingPacket, 255);
    if (len > 0) incomingPacket[len] = 0;
    lastUDPMessage = String(incomingPacket);
    Serial.print("Received UDP Message: ");
    Serial.println(lastUDPMessage);
  }

  while (GPSserial.available()) gps.encode(GPSserial.read());

  mpu.update();
  ax = mpu.getAccX(); ay = mpu.getAccY(); az = mpu.getAccZ();
  gx = mpu.getGyroX(); gy = mpu.getGyroY(); gz = mpu.getGyroZ();

  filteredAx = alpha * ax + (1 - alpha) * filteredAx;
  filteredAy = alpha * ay + (1 - alpha) * filteredAy;
  filteredAz = alpha * az + (1 - alpha) * filteredAz;
  filteredGx = alpha * gx + (1 - alpha) * filteredGx;
  filteredGy = alpha * gy + (1 - alpha) * filteredGy;
  filteredGz = alpha * gz + (1 - alpha) * filteredGz;

  unsigned long currentTime = millis();
  dt = (currentTime - lastTime) / 1000.0;
  lastTime = currentTime;

  float pitchAcc = atan2(filteredAy, sqrt(filteredAx * filteredAx + filteredAz * filteredAz)) * 180 / PI;
  float rollAcc = atan2(-filteredAx, filteredAz) * 180 / PI;
  pitch = 0.98 * (pitch + filteredGx * dt) + 0.02 * pitchAcc;
  roll  = 0.98 * (roll  + filteredGy * dt) + 0.02 * rollAcc;

  float totalAcc = sqrt(filteredAx * filteredAx + filteredAy * filteredAy + filteredAz * filteredAz);
  float accWithoutGravity = abs(totalAcc - 1.0);

  bool accidentCondition = (accWithoutGravity > ACCEL_THRESHOLD) ||
                           (abs(pitch) > ACCIDENT_TILT) ||
                           (abs(roll) > ACCIDENT_TILT);

  if (accidentCondition) {
    if (accidentStartTime == 0) accidentStartTime = millis();
    else if (millis() - accidentStartTime > accidentDetectionDelay) {
      sendAlert("Accident Alert!", totalAcc);
      accidentStartTime = 0;
    }
  } else accidentStartTime = 0;

  float yawRate = abs(filteredGz);
  if (yawRate > RASH_SWERVE) sendAlert("Rash Driving Alert!", yawRate);

  delay(10);
}

void sendAlert(const char *alertType, float value) {
  if (millis() - lastAlertTime > alertCooldown) {
    lastAlert = String(alertType) + " Value: " + String(value, 2);
    Serial.println("** " + lastAlert + " **");

    const char* targetIP = "192.168.1.7";  // Replace with your laptop IP
    const int targetPort = 8888;

    udp.beginPacket(targetIP, targetPort);
    udp.print(lastAlert);
    udp.endPacket();

    if (gps.location.isValid()) {
      Serial.print("Latitude  : "); Serial.println(gps.location.lat(), 6);
      Serial.print("Longitude : "); Serial.println(gps.location.lng(), 6);
    } else {
      Serial.println("GPS location not fixed yet...");
    }

    lastAlertTime = millis();
  }
}
