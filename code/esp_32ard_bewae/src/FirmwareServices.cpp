////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This file containes the implementation of the Heleper Classes
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Standard
#include <Arduino.h>
#include <Wire.h>
//external
#include <HTTPClient.h>
#include <WiFi.h>

#include "FirmwareServices.h"
#include "Board.h"
#include "LogFire.h"

#include <connection.h>
#if defined(BEWAE_WIFI_SSID)
static constexpr const char* wifiSsid = BEWAE_WIFI_SSID;
#else
static constexpr const char* wifiSsid = ssid;
#endif
#undef ssid

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//  HELPER     functions
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function description: copy strings
//FUNCTION PARAMETER:
//src         -- source array                                                       int
//dst         -- destiny array                                                      int
//len         -- length of array                                                    int
//------------------------------------------------------------------------------------------------
void FirmwareServices::copy(int* src, int* dst, int len) {
  memcpy(dst, src, sizeof(src[0])*len);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Convert normal decimal numbers to binary coded decimal
uint8_t FirmwareServices::dec_bcd(uint8_t val)
{
  return( (val/10*16) + (val%10) );
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Convert binary coded decimal to normal decimal numbers
uint8_t FirmwareServices::bcd_dec(uint8_t val)
{
  return( (val/16*10) + (val%16) );
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: sets the time on the rtc module (iic)
//FUNCTION PARAMETERS:
//second     --                   seconds -- byte
//minute     --                   minutes -- byte
//hour       --                   hours   -- byte
//dayofweek  --         weekday as number -- byte
//dayofmonrh --    day of month as number -- byte
void FirmwareServices::set_time(uint8_t second, uint8_t minute, uint8_t hour, uint8_t dayOfWeek, uint8_t dayOfMonth, uint8_t month, uint8_t year)
{
  // sets time and date data to DS3231
  Wire.beginTransmission(DS3231_I2C_ADDRESS);
  Wire.write(0); // set next input to start at the seconds register
  Wire.write(dec_bcd(second)); // set seconds
  Wire.write(dec_bcd(minute)); // set minutes
  Wire.write(dec_bcd(hour)); // set hours
  Wire.write(dec_bcd(dayOfWeek)); // set day of week (1=Sunday, 7=Saturday)
  Wire.write(dec_bcd(dayOfMonth)); // set date (1 to 31)
  Wire.write(dec_bcd(month)); // set month
  Wire.write(dec_bcd(year)); // set year (0 to 99)
  Wire.endTransmission();
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: sets the time on the rtc module (iic)
bool FirmwareServices::setTime(struct tm timeinfo)
{
  if(!verifyTM(timeinfo)){
    LogFire.log("setTime: invalid tm struct", 3);
    return false;
  }

  Wire.beginTransmission(DS3231_I2C_ADDRESS);
  uint8_t status = Wire.endTransmission();
  if (status != 0) {
    LogFire.log("setTime: DS3231 not connected", 3);
    return false;
  }
  delay(2);
  // DS3231 ist verbunden, setze Zeit und Datum
  Wire.beginTransmission(DS3231_I2C_ADDRESS);
  Wire.write(0); // set next input to start at the seconds register
  Wire.write(dec_bcd(timeinfo.tm_sec)); // set seconds
  Wire.write(dec_bcd(timeinfo.tm_min)); // set minutes
  Wire.write(dec_bcd(timeinfo.tm_hour)); // set hours
  Wire.write(dec_bcd(timeinfo.tm_wday + 1)); // set day of week (1=Sunday, 7=Saturday)
  Wire.write(dec_bcd(timeinfo.tm_mday)); // set date (1 to 31)
  Wire.write(dec_bcd(timeinfo.tm_mon + 1)); // set month
  Wire.write(dec_bcd(timeinfo.tm_year - 100)); // set year (0 to 99)
  status = Wire.endTransmission();

  if (status != 0) {
    LogFire.log("setTime: DS3231 write failed", 3);
    return false;
  }
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// new implementation using tm struct
bool FirmwareServices::readTime(Board& board, struct tm* timeinfo)
{
#if defined(SIM_CLOCK) || defined(OFFLINE_TEST)
  // Time simulation: SIM_HOUR_MS of wall time = 1 simulated hour. Cycles through full days.
  // Used by the offline bench (no network) and the wifibench (real Pi, fast clock),
  // so neither needs a DS3231. Scheduled hours in plantConfig timetable 8399362: 1, 9, 11, 13, 23
  unsigned long elapsed_hours = millis() / SIM_HOUR_MS;
  memset(timeinfo, 0, sizeof(struct tm));
  timeinfo->tm_hour = elapsed_hours % 24;
  timeinfo->tm_min  = 0;
  timeinfo->tm_sec  = 0;
  timeinfo->tm_mday = 1 + (int)((elapsed_hours / 24) % 28);
  timeinfo->tm_mon  = 2;
  timeinfo->tm_year = 125;
  return true;
#endif
  if (board.hasRtc) {
    *timeinfo = readTimeRTC(board);
    if (verifyTM(*timeinfo)) return true;
  }

  // The ESP32 clock keeps running in light sleep after a successful NTP sync.
  const time_t now = time(nullptr);
  if (localtime_r(&now, timeinfo) && verifyTM(*timeinfo)) return true;

  *timeinfo = readTimeNTP();
  if (verifyTM(*timeinfo)) return true;

  LogFire.log("readTime: no valid clock", 3);
  return false;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Function: get time from RTC module
struct tm FirmwareServices::readTimeRTC(Board& board)
{
  struct tm timeinfo;
  memset(&timeinfo, 0, sizeof(struct tm)); // set all values to zero

  // enable rtc module
  board.enablePeripherals();
  delay(2);

  // set up transmission
  Wire.beginTransmission(DS3231_I2C_ADDRESS);
  Wire.write(0); // set DS3231 register pointer to 00h
  uint8_t status = Wire.endTransmission(); // check if the transmission was successful

  int i = 0;
  while(status != 0){
    Wire.beginTransmission(DS3231_I2C_ADDRESS);
    status = Wire.endTransmission();
    if (i == static_cast<int>(5)) board.enablePeripherals();
    if (i > static_cast<int>(10)) break;
    delay(100);
    i++;
  }

  if (status == 0 && Wire.requestFrom(DS3231_I2C_ADDRESS, 7) == 7) {

    timeinfo.tm_sec = bcd_dec(Wire.read() & 0x7f);
    timeinfo.tm_min = bcd_dec(Wire.read());
    timeinfo.tm_hour = bcd_dec(Wire.read() & 0x3f);
    timeinfo.tm_wday = bcd_dec(Wire.read());
    timeinfo.tm_mday = bcd_dec(Wire.read());
    timeinfo.tm_mon = bcd_dec(Wire.read()) - 1;
    timeinfo.tm_year = 100 + bcd_dec(Wire.read());
    LogFire.log("RTC read: OK", 0);
  } else {
    LogFire.log("readTimeRTC: DS3231 not connected", 2);
  }

  return timeinfo;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Function: get local time from network
struct tm FirmwareServices::readTimeNTP()
{
  // Verbindung zum WLAN herstellen
  connectWifi();

  // Zeitkonfiguration
  configTime(gmtOffset_hours * SECONDS_PER_HOUR, daylightOffset_hours * SECONDS_PER_HOUR, NTP_Server);

  struct tm timeinfo = {};  // zero-initialize so verifyTM() catches failures
  if(!getLocalTime(&timeinfo)){
    LogFire.log("readTimeNTP: failed to get local time", 3);
    return timeinfo;
  }
  return timeinfo;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: give back a timestamp as string
//FUNCTION PARAMETERS:
// struct tm data format
String FirmwareServices::timestamp(struct tm timedata){
  char timestamp[30];
  strftime(timestamp, sizeof(timestamp), "Localtime: %d.%m.%y %H:%M:%S", &timedata);
  return String(timestamp);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// Function: give back timestamp as string
String FirmwareServices::timestampNTP(){
  struct tm timeinfo;
  // retrieve data from DS3231
  timeinfo = readTimeNTP();
  return FirmwareServices::timestamp(timeinfo);
}

// Attempts to enable the WiFi and connect to a specified network.
// Returns true if the connection was successful, false if not.
bool FirmwareServices::connectWifi(){
  static uint8_t consecutive_failures = 0;

  if (WiFi.status() == WL_CONNECTED) {
    LogFire.log("Wifi already connected!", 0);
    consecutive_failures = 0;
    return true;
  }

  // Bring the radio back up from WIFI_OFF properly. disableWiFi() powers it down
  // at the end of every cycle, and re-initialising needs real milliseconds. The
  // previous delayMicroseconds(100) lost that race often enough that begin()
  // reported "config failed" / esp_wifi_get_mac 12289 — after which the driver
  // stayed uninitialised and every later cycle failed too, with no recovery short
  // of a power cycle. Seen live: the device went silent from one wake onward.
  WiFi.persistent(false);          // don't rewrite credentials to flash each time
  // Never started (first boot, offline bench) or already off: disconnect() would only log
  // "STA disconnect failed! ESP_ERR_WIFI_NOT_INIT".
  if (WiFi.getMode() != WIFI_OFF) WiFi.disconnect(true);
  delay(WIFI_MODE_SETTLE_MS);
  WiFi.mode(WIFI_OFF);
  delay(WIFI_MODE_SETTLE_MS);
  if (!WiFi.mode(WIFI_STA)) {
    LogFire.log("connectWifi: STA mode refused, forcing a full radio reset", 2);
    WiFi.mode(WIFI_OFF);
    delay(WIFI_RESET_SETTLE_MS);
    WiFi.mode(WIFI_STA);
  }
  delay(WIFI_MODE_SETTLE_MS);

  LogFire.log("Connecting:", 1);
  WiFi.begin(wifiSsid, wifi_password);

  int tries = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    tries++;
    if(tries > 30){
      consecutive_failures++;
      LogFire.log("connectWifi: failed after " + String(tries) + " attempts ("
                  + String(consecutive_failures) + " cycle(s) in a row)", 3);
      // Leave the radio powered down: an AP that answered "association refused,
      // comeback time" must not be hammered again immediately, and the next call
      // then starts from a clean OFF -> STA transition instead of a half state.
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      return false;
    }
  }

  consecutive_failures = 0;
  LogFire.log("WiFi connected: IP: " + WiFi.localIP().toString() + " RSSI: " + String(WiFi.RSSI()) + " dBm", 1);
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// force modem sleep
void FirmwareServices::setModemSleep() {
  WiFi.setSleep(true);
  if (!setCpuFrequencyMhz(80)){
      LogFire.log("setModemSleep: 80MHz not supported, using default", 2);
  }
  // Use this if 40Mhz is not supported
  // setCpuFrequencyMhz(80); //(40) also possible
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Disables the WiFi on the device.
// Returns true if the WiFi was successfully disabled, false if an error occurred.
bool FirmwareServices::disableWiFi(){
  // Nothing to do if WiFi was never started (offline bench) or is already off; disconnect() would only log
  // "STA disconnect failed! ESP_ERR_WIFI_NOT_INIT".
  if (WiFi.getMode() == WIFI_OFF) return true;
  // Disconnect from the WiFi network.
  WiFi.disconnect(true);
  // Set the WiFi mode to off.
  WiFi.mode(WIFI_OFF);
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// unused
void FirmwareServices::disableBluetooth(){
  btStop();
  LogFire.log("Bluetooth stopped", 0);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// waking up system
void FirmwareServices::wakeModemSleep() {
  if (WiFi.status() == WL_CONNECTED) {
    LogFire.log("Wifi connection already established", 0);
    return;
  }
  LogFire.log("Waking up modem", 0);
  setCpuFrequencyMhz(240);
  FirmwareServices::connectWifi();
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Reads the JSON file at the specified file path and returns the data as a DynamicJsonDocument.
// If the file path is invalid or if there is an error reading or parsing the file, an empty DynamicJsonDocument is returned.
DynamicJsonDocument FirmwareServices::readConfigFile(const char path[PATH_LENGTH]) {
  // create buffer file
  DynamicJsonDocument jsonDoc(CONF_FILE_SIZE); // create JSON doc, if an error occurs it will return an empty jsonDoc
                                     // which can be checked using jsonDoc.isNull()
  if (path == nullptr) {
    LogFire.log("readConfigFile: null path", 3);
    return jsonDoc;
  }

  File configFile = SPIFFS.open(path, "r");
  if (!configFile) {
    LogFire.log("readConfigFile: failed to open " + String(path), 2);
    return jsonDoc;
  }

  DeserializationError error = deserializeJson(jsonDoc, configFile);
  configFile.close();
  if (error) {
    LogFire.log("readConfigFile: parse error in " + String(path), 2);
    jsonDoc.clear();
    return jsonDoc;
  }

  return jsonDoc;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// Writes the specified DynamicJsonDocument to the file at the specified file path as a JSON file.
// Returns true if the file was written successfully, false if the file path is invalid or if there is an error writing the file.
bool FirmwareServices::writeConfigFile(DynamicJsonDocument jsonDoc, const char path[PATH_LENGTH]) {
  if (path == nullptr || jsonDoc.overflowed() || !jsonDoc.is<JsonObject>()) {
    LogFire.log("writeConfigFile: invalid path or document", 3);
    return false;
  }
  // Read the old file only if there is one: running.Json.tmp is new on every write, and reading or
  // checksumming a missing file only logs misleading warnings.
  DynamicJsonDocument oldFile_buff(CONF_FILE_SIZE);
  if (SPIFFS.exists(path)) {
    oldFile_buff = readConfigFile(path);
  } else {
    LogFire.log("writeConfigFile: creating " + String(path), 0);
  }
  // calculate old hash value
  //String oldhash = calculateJSONHash(oldFile_buff);
  String oldhash = oldFile_buff["checksum"].as<String>();
  bool valid_hash = !oldFile_buff.isNull() && verifyChecksum(oldFile_buff);
  /*
  Serial.println("++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++");
  Serial.println("OLD FILE:");
  serializeJson(oldFile_buff, Serial);
  Serial.println();
  Serial.println("NEW FILE:");
  serializeJson(jsonDoc, Serial);
  Serial.println("----------------------------------------------------------------------------------------");
  Serial.print("OLDHash (calc)"); Serial.println(calculateJSONHash(oldFile_buff));*/

  // clear memory before opening new file
  oldFile_buff.clear();

  // Create a new DynamicJsonDocument with the same size as the old file buffer
  //DynamicJsonDocument newFile_buff(CONF_FILE_SIZE);
  //jsonDoc = jsonDoc;
  // At the end of your function, if you need to clear jsonDoc for some reason
  //jsonDoc.clear();

  // calculate new hash
  String newhash = calculateJSONHash(jsonDoc);
  bool changed_hash = !(oldhash == newhash);
  // update & apppend hash
  jsonDoc["checksum"] = newhash;
  if (jsonDoc.overflowed()) return false;

  /*
  Serial.print("OLDHash "); Serial.println(oldhash);
  Serial.print("NEWHash "); Serial.println(newhash);
  Serial.print("Free heap memory: ");
  Serial.println(ESP.getFreeHeap());*/

  // check if file has changed or if old file does not have a checksum
  if(!changed_hash && valid_hash){
    LogFire.log("Not Saving file: File unchanged and checksum present! Path:" + String(path), 0);
    return true;
  }

  fs::File newFile = SPIFFS.open(path, "w");
  if (!newFile) {
    LogFire.log("writeConfigFile: failed to open for writing " + String(path), 3);
    newFile.close();
    return false;
  }
  if (serializeJson(jsonDoc, newFile) != measureJson(jsonDoc)) {
    LogFire.log("writeConfigFile: serialize failed for " + String(path), 3);
    newFile.close();
    return false;
  }
  newFile.close();
  LogFire.log("Updated: " + String(path), 1);
  return true;
}

static const char* const runtimeBackupPath = RUNNING_FILE_PATH ".bak";
static const char* const runtimeTempPath = RUNNING_FILE_PATH ".tmp";

DynamicJsonDocument FirmwareServices::readRuntimeConfig() {
  const char* path = SPIFFS.exists(RUNNING_FILE_PATH) ? RUNNING_FILE_PATH : runtimeBackupPath;
  if (SPIFFS.exists(path)) {
    DynamicJsonDocument doc = readConfigFile(path);
    if (doc.containsKey("checksum") && !verifyChecksum(doc)) doc.clear();
    return doc;
  }

  DynamicJsonDocument doc(CONF_FILE_SIZE);
  doc.to<JsonObject>();
  return doc;
}

bool FirmwareServices::writeRuntimeConfig(const DynamicJsonDocument& jsonDoc) {
  if (jsonDoc.overflowed() || !writeConfigFile(jsonDoc, runtimeTempPath)) return false;

  // Arduino File::close reports no error. Read back the staged bytes before
  // replacing the live file so a partial flash write cannot start a pulse.
  DynamicJsonDocument staged = readConfigFile(runtimeTempPath);
  if (!verifyChecksum(staged)) return false;

  // SPIFFS cannot rename over an existing destination. Keep the old file
  // recoverable until the new one has its final name.
  if (SPIFFS.exists(RUNNING_FILE_PATH)) {
    if (SPIFFS.exists(runtimeBackupPath) && !SPIFFS.remove(runtimeBackupPath)) return false;
    if (!SPIFFS.rename(RUNNING_FILE_PATH, runtimeBackupPath)) return false;
  }
  if (!SPIFFS.rename(runtimeTempPath, RUNNING_FILE_PATH)) return false;
  if (SPIFFS.exists(runtimeBackupPath) && !SPIFFS.remove(runtimeBackupPath)) {
    LogFire.log("runtime: could not remove backup", 2);
  }
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// send data to influxdb, return true when everything is ok
bool FirmwareServices::pubInfluxData(InfluxDBClient* influx_client, String sensor_name, String field_name, float value,
                                     uint64_t timestamp_ns) {
  LogFire.log("influx: publish sensor=" + sensor_name + " field=" + field_name + " val=" + String(value), 0);

  bool cond = FirmwareServices::connectWifi();
  if (!cond) {
    LogFire.log("influx: WiFi unavailable, skipping publish", 3);
    return false;
  }

  Point point(sensor_name);
  point.addField(field_name, value);
  // The client has no write precision set, so the server reads this as nanoseconds.
  if (timestamp_ns != 0) point.setTime((unsigned long long)timestamp_ns);

  if (!influx_client->writePoint(point)) {
    LogFire.log("influx: write failed: " + influx_client->getLastErrorMessage(), 3);
    return false;
  }
  LogFire.log("influx: write OK", 1);
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// blink onboard LED
void FirmwareServices::blinkOnBoard(String howLong, int times) {
   int duration;

   if (howLong == "long") {
     duration = 1000;
   } else if (howLong == "short") {
     duration = 250;
   } else {
     return;
   }

   for (int i = 0; i < times; i++) {
     digitalWrite(2, HIGH);
     delay(duration);
     digitalWrite(2, LOW);
     delay(1500-duration); //1.5 seconds between blinks
   }
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// loads JSON object from file using its key
DynamicJsonDocument FirmwareServices::getJsonDoc(const char* filepath, const char* key) {
  // load the stored file and get all keys
  DynamicJsonDocument doc(CONF_FILE_SIZE);
  doc = readConfigFile(filepath);

  if (doc.isNull()) {
    LogFire.log("getJsonDoc: failed to read " + String(filepath), 2);
    return doc;
  }

  if (key != nullptr) {
    doc = doc[key];
    if (doc.isNull()) {
      LogFire.log("getJsonDoc: key \"" + String(key) + "\" not found in " + String(filepath), 2);
    }
  }
  String objStr;
  serializeJson(doc, objStr);
  LogFire.log("OBJ RETURN: " + objStr, 1);
  return doc;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// HTTP GET request to the Raspberry Pi server
DynamicJsonDocument FirmwareServices::getJSONConfig(const char* server, int serverPort, const char* serverPath) {
  // create buffer file
  int max_retries = 3;
  int retries = 0;
  while (retries < max_retries) {
    DynamicJsonDocument jsonConfdata(CONF_FILE_SIZE);
    HTTPClient http;
    String serverAddress = String("http://") + server + ":" + serverPort + serverPath;
    http.begin(serverAddress);
    int httpCode = http.GET();
    String databuffer = http.getString();

    // Check the status code
    if (httpCode == HTTP_CODE_OK) {
      // Parse the JSON data
      // check for errors
      DeserializationError error = deserializeJson(jsonConfdata, databuffer);
      bool empty = false;
      if (!(databuffer != String(""))) {
        LogFire.log("getJSONConfig: empty response from " + serverAddress, 2);
        empty = true;
      }
      // NOTE: Network-level checksum verification is not used here because ArduinoJson and
      // JavaScript produce different serializations for the same JSON, making cross-platform
      // hashing unreliable. Flash write-avoidance is handled locally by writeConfigFile()
      // which compares hashes using the same serializer on both sides.

      // check problems if all good return data
      if ((bool)error || empty) {
        LogFire.log("getJSONConfig: parse error from " + serverAddress, 2);
      } else {
        // correct return
        return jsonConfdata;
      }

    } else {
      LogFire.log("getJSONConfig: HTTP " + String(httpCode) + " from " + serverAddress, 2);
    }
    http.end();
    retries++;
  }
  LogFire.log("getJSONConfig: all retries failed, returning empty doc", 2);
  DynamicJsonDocument empty(CONF_FILE_SIZE);
  return empty;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// HTTP POST JSON payload to server, returns true on HTTP 200
bool FirmwareServices::postJSON(const char* server, int serverPort, const char* serverPath, const String& payload, String& response) {
  int max_retries = 3;
  int retries = 0;
  while (retries < max_retries) {
    HTTPClient http;
    String serverAddress = String("http://") + server + ":" + serverPort + serverPath;
    http.begin(serverAddress);
    http.addHeader("Content-Type", "application/json");
    int httpCode = http.POST(payload);
    if (httpCode == HTTP_CODE_OK) {
      response = http.getString();
      http.end();
      return true;
    }
    http.end();
    LogFire.log("postJSON: HTTP " + String(httpCode) + " from " + serverAddress, 2);
    retries++;
  }
  LogFire.log("postJSON: all retries failed", 3);
  return false;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// (HEX) This function calculates the SHA-256 hash of the input content and returns the hash as a hexadecimal string.
String FirmwareServices::sha256(String content) {
  // Create an instance of the SHA256 hasher
  SHA256 hasher;
  // Update the hasher with the content's data
  hasher.doUpdate(content.c_str(), content.length());
  // Prepare an array to hold the resulting hash
  uint8_t hash[SHA256_SIZE];
  // Finalize the hash calculation and store it in the 'hash' array
  hasher.doFinal(hash);
  String result = "";
  // Convert each byte of the hash to a two-digit hexadecimal representation
  for (uint8_t i = 0; i < SHA256_SIZE; i++) {
    // If the current byte's value is less than 0x10 (16 in decimal), add a leading '0'
    if (hash[i] < 0x10) {
      result += '0';
    }
    result += String(hash[i], HEX);
  }

  // Return the calculated SHA-256 hash as a hexadecimal string
  return result;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// This function verifies the integrity of received JSON data by comparing its checksum with a calculated checksum.
bool FirmwareServices::verifyChecksum(DynamicJsonDocument& JSONdata) {
  if(!JSONdata.containsKey("checksum")){
    LogFire.log("verifyChecksum: no checksum field found", 2);
    return false;
  }

  // Extract the received checksum from the JSON data
  String receivedChecksum = JSONdata["checksum"].as<String>();

  String calculatedChecksum = calculateJSONHash(JSONdata);

  // Compare the received checksum with the calculated checksum
  if (receivedChecksum != calculatedChecksum) {
    LogFire.log("verifyChecksum: mismatch", 2);
    return false;
  }

  // Return true to indicate successful verification
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Function: check tm struct values
bool FirmwareServices::verifyTM(struct tm timeinfo){
  return timeinfo.tm_year >= 100 && timeinfo.tm_year < 200 &&
         timeinfo.tm_mon >= 0 && timeinfo.tm_mon < 12 &&
         timeinfo.tm_mday >= 1 && timeinfo.tm_mday <= 31 &&
         timeinfo.tm_hour >= 0 && timeinfo.tm_hour < 24 &&
         timeinfo.tm_min >= 0 && timeinfo.tm_min < 60 &&
         timeinfo.tm_sec >= 0 && timeinfo.tm_sec < 60;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Calculate hash of a JSON doc excluding the "checksum" field itself.
// Used by writeConfigFile() to detect changes and avoid unnecessary flash writes.
String FirmwareServices::calculateJSONHash(DynamicJsonDocument& JSONdata) {
  // Create a copy of the JSON data
  DynamicJsonDocument tempDoc(CONF_FILE_SIZE);
  //tempDoc.set(JSONdata);
  tempDoc = JSONdata;

  // Remove the checksum field if it exists
  tempDoc.remove("checksum");

  // Convert JSON to string
  String fileStr;
  serializeJson(tempDoc, fileStr);
  fileStr.trim(); // Remove any whitespace at the start or end

  // Calculate hash
  String hash = sha256(fileStr);

  // Return the calculated hash
  return hash;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// The updateConfig function retrieves new JSON data from a server and updates the config file,
// paths get automatically converted to WEB and LOCAL file path (adding Pre-/Suffix where needed)
// Returns a bool value indicating the success
bool FirmwareServices::updateConfig(const char* fileType){
  if (WiFi.status() == WL_CONNECTED) {
    String fileTypeNoSlash = String(fileType).substring(1); // Remove the first character
    String pt1 = String(WEB_PREFIX) + String(F("?deviceName=")) + String(DEVICE_NAME);
    String pt2 = String(F("&fileType=")) + fileTypeNoSlash; // Use the modified fileType
    String webPath = pt1 + pt2;
    // Retrieve new JSON data from the server
    DynamicJsonDocument newdoc(CONF_FILE_SIZE);
    newdoc = FirmwareServices::getJSONConfig(SERVER, NODERED_PORT, webPath.c_str());
    //DynamicJsonDocument newdoc = FirmwareServices::getJSONData(SERVER, SERVER_PORT, path);
    // Check if the retrieved data is not null
    if(newdoc.isNull()){
      LogFire.log("updateConfig: failed to fetch " + String(fileType) + " from server", 2);
      return false;
    }
    // Older servers answer with "{}" when the device or section is unknown.
    // The current server sends a checksum-only object for an intentionally empty list.
    if(!newdoc.is<JsonObject>() || newdoc.as<JsonObject>().size() == 0){
      LogFire.log("updateConfig: server returned empty config for " + String(fileType)
                  + " (check deviceName \"" + String(DEVICE_NAME) + "\"), keeping local file", 3);
      return false;
    }
    if (newdoc.as<JsonObject>().size() == 1 && newdoc.containsKey("checksum") &&
        (strcmp(fileType, DEVICE_CONFIG_PATH) == 0 || !verifyChecksum(newdoc))) {
      LogFire.log("updateConfig: invalid empty list for " + String(fileType), 3);
      return false;
    }
    // Write the updated JSON data to the config file
    String localPath = String(fileType) + String(JSON_SUFFIX);
    return FirmwareServices::writeConfigFile(newdoc, localPath.c_str());
  }
  else{
    LogFire.log("updateConfig: no WiFi, skipping " + String(fileType), 3);
    return false;
  }
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Lightweight: GET /bewae/get-ts?deviceName=X → "" on any failure.
String FirmwareServices::getRemoteTs(const char* deviceName) {
  if (WiFi.status() != WL_CONNECTED) return String("");
  HTTPClient http;
  String url = String("http://") + SERVER + ":" + NODERED_PORT
             + WEB_TS_PREFIX + "?deviceName=" + deviceName;
  http.begin(url);
  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    LogFire.log("getRemoteTs: HTTP " + String(httpCode), 2);
    http.end();
    return String("");
  }
  String body = http.getString();
  http.end();
  StaticJsonDocument<128> doc;
  if (deserializeJson(doc, body)) return String("");
  const char* ts = doc["_ts"];
  return ts ? String(ts) : String("");
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// True only if all three config slices exist locally and hold usable data.
// Guards the _ts skip path: NVS survives an "Upload Filesystem Image", so a
// matching _ts must never be trusted when SPIFFS was just reset to the
// repo defaults — that would run the device on placeholder groups.
bool FirmwareServices::localConfigUsable() {
  const char* slices[3] = { DEVICE_CONFIG_PATH, IRRIG_CONFIG_PATH, SENS_CONFIG_PATH };
  for (int i = 0; i < 3; i++) {
    String path = String(slices[i]) + String(JSON_SUFFIX);
    if (!SPIFFS.exists(path.c_str())) {
      LogFire.log("localConfig: " + path + " missing", 2);
      return false;
    }
    DynamicJsonDocument doc = FirmwareServices::readConfigFile(path.c_str());
    const size_t size = doc.as<JsonObject>().size();
    const bool emptyList = strcmp(slices[i], DEVICE_CONFIG_PATH) != 0 && size == 1 &&
                           doc["checksum"].is<const char*>() && verifyChecksum(doc);
    if (size < 2 && !emptyList) {
      LogFire.log("localConfig: " + path + " empty/unusable", 2);
      return false;
    }
  }
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// The synced _ts lives on SPIFFS, NOT in NVS: it must be wiped by the same
// "Upload Filesystem Image" that resets the config files. Keeping it in NVS
// would let a freshly uploaded filesystem (repo placeholder groups) still look
// "up to date" and skip the download.
String FirmwareServices::readLocalTs() {
  if (!SPIFFS.exists(CFG_TS_PATH)) return String("");
  File f = SPIFFS.open(CFG_TS_PATH, "r");
  if (!f) return String("");
  String ts = f.readStringUntil('\n');
  f.close();
  ts.trim();
  return ts;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool FirmwareServices::writeLocalTs(const String& ts) {
  File f = SPIFFS.open(CFG_TS_PATH, "w");
  if (!f) {
    LogFire.log("writeLocalTs: cannot open " + String(CFG_TS_PATH), 2);
    return false;
  }
  f.print(ts);
  f.close();
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool FirmwareServices::syncConfig(){
  // Skip download path: ask server for current device _ts; if it matches the
  // value stored alongside the config files, all 3 slices are already up-to-date.
  String remoteTs = FirmwareServices::getRemoteTs(DEVICE_NAME);
  if (remoteTs.length() > 0) {
    String localTs = FirmwareServices::readLocalTs();
    if (remoteTs == localTs) {
      if (FirmwareServices::localConfigUsable()) {
        LogFire.log("syncConfig: skip (ts " + remoteTs + ")", 0);
        return false;
      }
      // ts marker present but the config itself is gone/blank — download anyway
      LogFire.log("syncConfig: ts matches but local config unusable, forcing full sync", 2);
      SPIFFS.remove(CFG_TS_PATH);
    }
  }

  uint8_t count = 0;
  count += !FirmwareServices::updateConfig(DEVICE_CONFIG_PATH);
  count += !FirmwareServices::updateConfig(IRRIG_CONFIG_PATH);
  count += !FirmwareServices::updateConfig(SENS_CONFIG_PATH);
  if (!count) {
    LogFire.log("Successfully synched Config!", 1);
    if (remoteTs.length() > 0) {
      FirmwareServices::writeLocalTs(remoteTs);
    }
  }
  else{
    LogFire.log("syncConfig: " + String(count) + " file(s) failed to sync", 2);
  }
  return count; // return true if a problem occured
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool FirmwareServices::createFile(const char* filePath) {
  File file = SPIFFS.open(filePath, "w");
  bool isSuccess = true;

  if (!file) {
    isSuccess = false;
    LogFire.log("createFile: failed to create " + String(filePath), 3);
  }

  file.close(); // Close the file to ensure no resources are leaked
  return isSuccess;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
