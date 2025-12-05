#include <Wire.h>
#include <MPU6050_light.h>
#include <TinyGPS++.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>

// ========== WIFI CREDENTIALS ==========
const char* ssid = "pi";          // <--- CHANGE THIS
const char* password = "raspberrypi";  // <--- CHANGE THIS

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

double latitude = 0.0;
double longitude = 0.0;
double gpsSpeed = 0.0;
int satellites = 0;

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

// ===== Forward declaration =====
void setupWebServer();
void setDLPF() {
  Wire.beginTransmission(0x68);
  Wire.write(0x1A);
  Wire.write(0x03);
  Wire.endTransmission();
}

// ===== WiFi scan =====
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
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Vehicle Monitoring Dashboard</title>
<link rel="stylesheet" href="https://unpkg.com/leaflet/dist/leaflet.css"/>
<style>
  body {font-family:'Segoe UI',Arial,sans-serif;background:#0e1117;color:#f5f5f5;margin:0;padding:0;}
  h1 {text-align:center;color:#00c3ff;margin-top:20px;}
  .container {display:flex;flex-wrap:wrap;justify-content:center;padding:10px;}
  .card {
    background:#1c1f26;border-radius:16px;box-shadow:0 0 15px rgba(0,0,0,0.4);
    width:320px;margin:12px;padding:18px;text-align:center;transition:0.3s;
  }
  .card:hover {transform:translateY(-4px);box-shadow:0 0 25px rgba(0,195,255,0.3);}
  h2 {color:#00c3ff;margin-bottom:10px;}
  p {font-size:17px;margin:6px 0;}
  .value {font-weight:bold;font-size:22px;color:#fff;}
  .alert {color:#ff5555;font-weight:bold;font-size:18px;}
  .status {color:#00ff99;font-weight:bold;}
  .footer {text-align:center;margin:20px;font-size:14px;color:#888;}
  @keyframes blink {50%{opacity:0.5;}}
  #alert.blink {animation:blink 1s infinite;}
  button {
    background:#00c3ff;color:#fff;border:none;padding:10px 20px;
    border-radius:10px;cursor:pointer;margin-top:10px;font-size:16px;
  }
  button:hover {background:#0096cc;}
  canvas {background:#1c1f26;border-radius:12px;margin-top:10px;}
  #map {height:300px;width:100%;border-radius:12px;margin-top:10px;}
</style>
<script src="https://cdn.jsdelivr.net/npm/chart.js"></script>
<script src="https://unpkg.com/leaflet/dist/leaflet.js"></script>
</head>
<body>
<h1>🚗 Vehicle Monitoring System</h1>
<div class="container">
  <div class="card">
    <h2>⚠️ Latest Alert</h2>
    <p id="alert" class="alert">Loading...</p>
  </div>
  <div class="card">
    <h2>📡 UDP Message</h2>
    <p id="udp" class="status">Waiting...</p>
  </div>
  <div class="card">
    <h2>📈 Acceleration (Z-Axis)</h2>
    <p id="accel" class="value">-- g</p>
  </div>
  <div class="card">
    <h2>🌍 GPS Data</h2>
    <p>Latitude: <span id="lat" class="value">--</span></p>
    <p>Longitude: <span id="lng" class="value">--</span></p>
    <p>Speed: <span id="speed" class="value">--</span> km/h</p>
    <p>Satellites: <span id="sats" class="value">--</span></p>
  </div>
  <div class="card" style="width:680px;">
    <h2>📊 Live Acceleration Chart (Z-Axis)</h2>
    <canvas id="accelChart" height="150"></canvas>
  </div>
  <div class="card" style="width:680px;">
    <h2>🗺️ Vehicle Location Map</h2>
    <div id="map"></div>
  </div>
  <div class="card">
    <h2>🕒 Last Updated</h2>
    <p id="time" style="font-size:16px;color:#bbb;">--</p>
    <button onclick="updateData()">Refresh Now</button>
  </div>
</div>
<div class="footer">KannuKutti, created by Anagha, Sachin and Agile</div>

<script>
const ctx = document.getElementById('accelChart').getContext('2d');
const accelData = {
    labels: Array(20).fill(''),
    datasets: [{
        label: 'Z-Axis Acceleration (g)',
        data: Array(20).fill(0),
        borderColor: '#00c3ff',
        backgroundColor: 'rgba(0, 195, 255, 0.2)',
        tension: 0.3,
        fill: true,
    }]
};
const accelChart = new Chart(ctx, {
    type: 'line',
    data: accelData,
    options: {
        responsive: true,
        animation: { duration: 0 },
        scales: { y: { min: -2, max: 2 } },
        plugins: { legend: { display: false } }
    }
});

// Leaflet map setup
const map = L.map('map').setView([0,0], 16);
L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png',{maxZoom:19}).addTo(map);
const marker = L.marker([0,0]).addTo(map);

async function updateData(){
  try{
    const r=await fetch('/data?nocache='+Date.now());
    const d=await r.json();
    document.getElementById('alert').innerHTML=d.alert;
    document.getElementById('udp').innerHTML=d.udp;
    document.getElementById('accel').innerHTML=d.accel.toFixed(2)+' g';
    document.getElementById('lat').innerHTML=d.lat.toFixed(6);
    document.getElementById('lng').innerHTML=d.lng.toFixed(6);
    document.getElementById('speed').innerHTML=d.speed.toFixed(2);
    document.getElementById('sats').innerHTML=d.sats;
    document.getElementById('time').innerHTML=new Date().toLocaleTimeString();

    // Update chart
    accelData.datasets[0].data.push(d.accel);
    accelData.datasets[0].data.shift();
    accelChart.update('none');

    // Update map
    marker.setLatLng([d.lat,d.lng]);
    map.setView([d.lat,d.lng]);

    // Blink animation when new alert detected
    const alertBox=document.getElementById('alert');
    alertBox.classList.remove('blink');
    if(d.alert && d.alert!=="") alertBox.classList.add('blink');
  }catch(e){console.error(e);}
}
setInterval(updateData,1000);
updateData();
</script>
</body>
</html>
)rawliteral";

    server.send(200, "text/html", html);
  });

  server.on("/data", []() {
    String json = "{";
    json += "\"alert\":\"" + lastAlert + "\","; 
    json += "\"udp\":\"" + lastUDPMessage + "\","; 
    json += "\"accel\":" + String(filteredAz, 2) + ","; 
    json += "\"lat\":" + String(latitude, 6) + ","; 
    json += "\"lng\":" + String(longitude, 6) + ","; 
    json += "\"speed\":" + String(gpsSpeed, 2) + ","; 
    json += "\"sats\":" + String(satellites); 
    json += "}";
    server.send(200, "application/json", json);
  });
}

// ===== SETUP =====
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

  // GPS setup
  GPSserial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);

  // I2C + MPU6050 setup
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

// ===== MAIN LOOP =====
void loop() {
  server.handleClient();

  // UDP receive
  int packetSize = udp.parsePacket();
  if (packetSize) {
    int len = udp.read(incomingPacket, 255);
    if (len > 0) incomingPacket[len] = 0;
    lastUDPMessage = String(incomingPacket);
    Serial.print("Received UDP Message: ");
    Serial.println(lastUDPMessage);
  }

  // ===== GPS Handling =====
  while (GPSserial.available()) gps.encode(GPSserial.read());
  if (gps.location.isValid()) { latitude = gps.location.lat(); longitude = gps.location.lng(); }
  if (gps.speed.isValid()) gpsSpeed = gps.speed.kmph();
  if (gps.satellites.isValid()) satellites = gps.satellites.value();

  // ===== MPU6050 =====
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
      lastAlert = "Accident Alert! Value: " + String(totalAcc,2);
      accidentStartTime = 0;
    }
  } else accidentStartTime = 0;

  float yawRate = abs(filteredGz);
  if (yawRate > RASH_SWERVE) lastAlert = "Rash Driving Alert! Value: " + String(yawRate,2);
  if (gpsSpeed > SPEED_LIMIT) lastAlert = "Overspeed Alert! Value: " + String(gpsSpeed,2);

  delay(10);
}
