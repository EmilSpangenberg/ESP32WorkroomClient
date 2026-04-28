#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TinyGPSPlus.h>
#include <HardwareSerial.h>
#include <time.h>

// WiFi Configuration
const char *ssid = "";
const char *password = "";

// API Configuration
// NOTE: localhost won't work on ESP32 - use your computer's local IP address instead
// Find your IP: Open PowerShell and run: ipconfig
// Look for "IPv4 Address" under your WiFi adapter (usually 192.168.x.x or 10.0.x.x)
const char *api_host = "";  // CHANGE THIS to your computer's local IP
const int api_port = 8000;
const char *api_base_url = "";  // CHANGE THIS to http://YOUR_IP:8000

// Device Configuration
const int gadget_id = 2;  // Change to your gadget/device ID
const int buttonPin = 0;

// GPS Configuration
const int gps_rx_pin = 17;     // ESP32 RX pin connected to GPS TX
const int gps_tx_pin = 16;     // ESP32 TX pin connected to GPS RX
const int gps_baud_rate = 9600;
const float fallback_latitude = 55.35254;     // Used when GPS has no fix yet
const float fallback_longitude = 10.42624;
const int min_capacity = 1;
const float rooms_query_max_distance_km = 10.0;
const int booking_duration_minutes = 60;

TinyGPSPlus gps;
HardwareSerial GPSSerial(1);
WiFiClient wifiClient;
int buttonState = HIGH;
int buttonStatePrev = HIGH;
unsigned long lastGpsStatusPrintMs = 0;

// Forward declarations
void connectToWiFi();
void pollGPS();
bool getCurrentCoordinates(float &latitude, float &longitude);
void autoBookNearestRoom();
void checkNearestRooms();

void setup() {
  Serial.begin(115200);
  delay(100);
  
  Serial.println("\n\nSDU Workroom Finder - ESP32 Setup");
  Serial.println("==================================");

  GPSSerial.begin(gps_baud_rate, SERIAL_8N1, gps_rx_pin, gps_tx_pin);
  Serial.print("GPS UART started on RX=");
  Serial.print(gps_rx_pin);
  Serial.print(", TX=");
  Serial.println(gps_tx_pin);
  
  pinMode(buttonPin, INPUT);
  
  connectToWiFi();
  
  // Set time for timestamps
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  Serial.println("Waiting for NTP time sync...");
  time_t now = time(nullptr);
  while (now < 24 * 3600) {
    delay(500);
    Serial.print(".");
    now = time(nullptr);
  }
  Serial.println();
  Serial.println("Time synced!");
}

void loop() {
  pollGPS();

  if (!gps.location.isValid() && millis() - lastGpsStatusPrintMs > 2000) {
    lastGpsStatusPrintMs = millis();
    Serial.print("Waiting for GPS fix... chars processed: ");
    Serial.println(gps.charsProcessed());
  }

  if (WiFi.status() == WL_CONNECTED) {
    // Check button press
    buttonState = digitalRead(buttonPin);
    
    if (buttonState == LOW && buttonStatePrev == HIGH) {
      Serial.println("\n--- Button pressed! ---");
      delay(50);  // Debounce
      
      // Try auto-booking the nearest available room
      autoBookNearestRoom();
      
      delay(1000);  // Debounce delay
    }
    
    buttonStatePrev = buttonState;
    delay(100);
  } else {
    Serial.println("WiFi disconnected! Reconnecting...");
    connectToWiFi();
  }
}

void pollGPS() {
  while (GPSSerial.available() > 0) {
    gps.encode(GPSSerial.read());
  }
}

bool getCurrentCoordinates(float &latitude, float &longitude) {
  if (gps.location.isValid()) {
    latitude = gps.location.lat();
    longitude = gps.location.lng();
    return true;
  }

  latitude = fallback_latitude;
  longitude = fallback_longitude;
  return false;
}

void connectToWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected!");
    Serial.print("IP address: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nFailed to connect to WiFi");
  }
}

void autoBookNearestRoom() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected!");
    return;
  }

  float requestLatitude;
  float requestLongitude;
  bool hasGpsFix = getCurrentCoordinates(requestLatitude, requestLongitude);

  if (hasGpsFix) {
    Serial.print("Using GPS fix: ");
    Serial.print(requestLatitude, 6);
    Serial.print(", ");
    Serial.println(requestLongitude, 6);
  } else {
    Serial.print("No GPS fix yet. Using fallback coordinates: ");
    Serial.print(requestLatitude, 6);
    Serial.print(", ");
    Serial.println(requestLongitude, 6);
  }

  HTTPClient http;
  
  // Create JSON request
  JsonDocument doc;
  doc["gadget_id"] = gadget_id;
  doc["gadget_latitude"] = requestLatitude;
  doc["gadget_longitude"] = requestLongitude;
  doc["booking_time"] = booking_duration_minutes;
  doc["min_capacity"] = min_capacity;
  
  String requestBody;
  serializeJson(doc, requestBody);
  
  Serial.println("\n--- Sending Auto-Book Request ---");
  Serial.println("Endpoint: POST /bookings/nearest-auto");
  Serial.println("Request Body:");
  Serial.println(requestBody);
  
  // Make POST request
  String url = String(api_base_url) + "/bookings/nearest-auto";
  http.begin(wifiClient, url);
  http.addHeader("Content-Type", "application/json");
  
  int httpResponseCode = http.POST(requestBody);
  
  Serial.print("HTTP Response Code: ");
  Serial.println(httpResponseCode);
  
  if (httpResponseCode == 200 || httpResponseCode == 201) {
    String response = http.getString();
    Serial.println("Response Body:");
    Serial.println(response);
    
    // Parse response
    JsonDocument responseDoc;
    DeserializationError error = deserializeJson(responseDoc, response);
    
    if (!error) {
      int booking_id = responseDoc["id"];
      int room_id = responseDoc["room_id"];
      const char *status = responseDoc["status"];
      
      Serial.println("\n✓ Booking successful!");
      Serial.print("  Booking ID: ");
      Serial.println(booking_id);
      Serial.print("  Room ID: ");
      Serial.println(room_id);
      Serial.print("  Status: ");
      Serial.println(status);
      Serial.print("  Room Location: ");
      Serial.print(responseDoc["latitude"].as<float>());
      Serial.print(", ");
      Serial.println(responseDoc["longitude"].as<float>());
    } else {
      Serial.print("JSON decode failed: ");
      Serial.println(error.c_str());
    }
  } else {
    Serial.print("Error: ");
    String response = http.getString();
    Serial.println(response);
  }
  
  http.end();
}

void checkNearestRooms() {
  // Optional: Check available rooms before booking
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected!");
    return;
  }

  float requestLatitude;
  float requestLongitude;
  getCurrentCoordinates(requestLatitude, requestLongitude);

  HTTPClient http;
  
  String url = String(api_base_url) + "/rooms/nearest?gadget_latitude=" + 
               String(requestLatitude, 6) + "&gadget_longitude=" + 
               String(requestLongitude, 6) + "&min_capacity=" + 
               String(min_capacity) + "&max_distance_km=" + 
               String(rooms_query_max_distance_km);
  
  Serial.println("\n--- Checking Available Rooms ---");
  Serial.println("Endpoint: GET /rooms/nearest");
  
  http.begin(wifiClient, url);
  
  int httpResponseCode = http.GET();
  
  if (httpResponseCode == 200) {
    String response = http.getString();
    Serial.println("Available rooms near you:");
    Serial.println(response);
  } else {
    Serial.print("Error: ");
    Serial.println(httpResponseCode);
  }
  
  http.end();
}