#include <Arduino.h>
#include <BLEDevice.h>
#include <esp_bt.h>
#include <esp_gap_ble_api.h>
#include <esp_gattc_api.h>
#include <esp_bt_main.h>
#include <esp_bt_defs.h>
#include <esp_err.h>
#include <vector>

static const char* TAG = "BLE_ATT";
static const uint8_t APP_ID = 0;
static esp_gatt_if_t gattc_if = ESP_GATT_IF_NONE;
static uint16_t conn_id = 0;
static esp_bd_addr_t connectedAddress = {0};
static bool connected = false;
static bool scanning = false;

struct ScanEntry {
  esp_bd_addr_t address;
  String addrString;
  int rssi;
  String name;
};

static std::vector<ScanEntry> scanResults;
static esp_ble_scan_params_t bleScanParams = {
    .scan_type = BLE_SCAN_TYPE_ACTIVE,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL,
    .scan_interval = 0x50,
    .scan_window = 0x30,
    .scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE
};

static String addressToString(const esp_bd_addr_t addr) {
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
  return String(buf);
}

static bool parseHexPair(const String &token, uint8_t &byte) {
  char buf[3] = {0};
  if (token.length() != 2) return false;
  buf[0] = token[0];
  buf[1] = token[1];
  char *endptr;
  long value = strtol(buf, &endptr, 16);
  if (*endptr != '\0' || value < 0 || value > 0xFF) return false;
  byte = (uint8_t)value;
  return true;
}

static bool parseHexValue(String value, std::vector<uint8_t> &out) {
  value.replace(" ", "");
  value.replace(":", "");
  if (value.length() % 2 != 0 || value.length() == 0) return false;
  out.clear();
  for (size_t i = 0; i < value.length(); i += 2) {
    String token = value.substring(i, i + 2);
    uint8_t byte;
    if (!parseHexPair(token, byte)) return false;
    out.push_back(byte);
  }
  return true;
}

static uint16_t parseHandle(const String &token) {
  if (token.startsWith("0x") || token.startsWith("0X")) {
    return (uint16_t) strtol(token.c_str(), nullptr, 16);
  }
  return (uint16_t) token.toInt();
}

static void printHelp() {
  Serial.println("Available commands:");
  Serial.println("  HELP");
  Serial.println("  SCAN");
  Serial.println("  LIST");
  Serial.println("  CONNECT:<index> or CONNECT:<AA:BB:CC:DD:EE:FF>");
  Serial.println("  DISCONNECT");
  Serial.println("  SEND:<handle>:<hex_value>");
  Serial.println("  INFO");
}

static void printScanResults() {
  if (scanResults.empty()) {
    Serial.println("No scan results available. Run SCAN first.");
    return;
  }
  Serial.println("Scan results:");
  for (size_t i = 0; i < scanResults.size(); i++) {
    Serial.printf("[%u] %s RSSI:%d name:%s\n",
                  (unsigned)i,
                  scanResults[i].addrString.c_str(),
                  scanResults[i].rssi,
                  scanResults[i].name.c_str());
  }
}

static void printStatus() {
  Serial.printf("Connected: %s\n", connected ? "yes" : "no");
  if (connected) {
    Serial.printf("  conn_id=%u gatt_if=%u\n", conn_id, gattc_if);
    Serial.printf("  remote=%s\n", addressToString(connectedAddress).c_str());
  }
}

static void gapEventHandler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  switch (event) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
      Serial.println("Starting BLE scan...");
      esp_ble_gap_start_scanning(10);
      scanning = true;
      break;

    case ESP_GAP_BLE_SCAN_RESULT_EVT: {
      esp_ble_gap_cb_param_t::ble_scan_result_evt_param &scanResult = param->scan_rst;
      if (scanResult.search_evt == ESP_GAP_SEARCH_INQ_RES_EVT) {
        ScanEntry entry;
        memcpy(entry.address, scanResult.bda, sizeof(entry.address));
        entry.addrString = addressToString(entry.address);
        entry.rssi = scanResult.rssi;
        entry.name = "<unknown>";
        uint8_t nameLen = 0;
        const uint8_t *advName = esp_ble_resolve_adv_data(scanResult.ble_adv, ESP_BLE_AD_TYPE_NAME_CMPL, &nameLen);
        if (nameLen > 0 && advName != nullptr) {
          entry.name = String((const char*)advName, nameLen);
        } else {
          const uint8_t *shortName = esp_ble_resolve_adv_data(scanResult.ble_adv, ESP_BLE_AD_TYPE_NAME_SHORT, &nameLen);
          if (nameLen > 0 && shortName != nullptr) {
            entry.name = String((const char*)shortName, nameLen);
          }
        }
        bool found = false;
        for (auto &existing : scanResults) {
          if (memcmp(existing.address, entry.address, sizeof(entry.address)) == 0) {
            found = true;
            existing.rssi = entry.rssi;
            existing.name = entry.name;
            break;
          }
        }
        if (!found) {
          scanResults.push_back(entry);
          Serial.printf("[%u] %s RSSI:%d name:%s\n", (unsigned)(scanResults.size() - 1), entry.addrString.c_str(), entry.rssi, entry.name.c_str());
        }
      } else if (scanResult.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT) {
        Serial.println("Scan complete.");
        scanning = false;
      }
      break;
    }

    case ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT:
      scanning = false;
      Serial.println("Scan stopped.");
      break;

    default:
      break;
  }
}

static void gattcEventHandler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if_local, esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_REG_EVT:
      Serial.println("GATTC registered.");
      gattc_if = gattc_if_local;
      break;

    case ESP_GATTC_CONNECT_EVT:
      conn_id = param->connect.conn_id;
      memcpy(connectedAddress, param->connect.remote_bda, sizeof(esp_bd_addr_t));
      connected = true;
      Serial.printf("Connected, conn_id=%u\n", conn_id);
      break;

    case ESP_GATTC_OPEN_EVT:
      if (param->open.status == ESP_GATT_OK) {
        Serial.println("Connection open.");
      } else {
        Serial.printf("Connect failed: %d\n", param->open.status);
      }
      break;

    case ESP_GATTC_CLOSE_EVT:
      connected = false;
      conn_id = 0;
      Serial.println("Disconnected.");
      break;

    case ESP_GATTC_NOTIFY_EVT: {
      Serial.printf("NOTIFY:0x%04X:", param->notify.handle);
      for (int i = 0; i < param->notify.value_len; i++) {
        Serial.printf("%02X", param->notify.value[i]);
      }
      Serial.println();
      break;
    }

    case ESP_GATTC_WRITE_CHAR_EVT:
      if (param->write.status == ESP_GATT_OK) {
        Serial.printf("WRITE OK: handle=0x%04X\n", param->write.handle);
      } else {
        Serial.printf("WRITE FAILED: handle=0x%04X status=%d\n", param->write.handle, param->write.status);
      }
      break;

    default:
      break;
  }
}

static bool openConnectionByAddress(const esp_bd_addr_t address) {
  if (gattc_if == ESP_GATT_IF_NONE) {
    Serial.println("GATT client interface not ready.");
    return false;
  }
  esp_err_t err = esp_ble_gattc_open(gattc_if, const_cast<uint8_t*>(address), BLE_ADDR_TYPE_PUBLIC, true);
  if (err != ESP_OK) {
    Serial.printf("esp_ble_gattc_open error: %d\n", err);
    return false;
  }
  return true;
}

static bool disconnectConnection() {
  if (!connected || gattc_if == ESP_GATT_IF_NONE) {
    Serial.println("No active connection.");
    return false;
  }
  esp_err_t err = esp_ble_gattc_close(gattc_if, conn_id);
  if (err != ESP_OK) {
    Serial.printf("Disconnect failed: %d\n", err);
    return false;
  }
  return true;
}

static void startScan() {
  scanResults.clear();
  Serial.println("Configuring scan...");
  esp_ble_gap_set_scan_params(&bleScanParams);
}

static void handleCommand(const String &line) {
  String cmd = line;
  cmd.trim();
  cmd.toUpperCase();
  if (cmd == "HELP") {
    printHelp();
    return;
  }
  if (cmd == "SCAN") {
    startScan();
    return;
  }
  if (cmd == "LIST") {
    printScanResults();
    return;
  }
  if (cmd == "DISCONNECT") {
    disconnectConnection();
    return;
  }
  if (cmd == "INFO") {
    printStatus();
    return;
  }

  if (cmd.startsWith("CONNECT:")) {
    String payload = line.substring(8);
    payload.trim();
    if (payload.length() == 0) {
      Serial.println("CONNECT requires an index or MAC address.");
      return;
    }
    if (isDigit(payload[0])) {
      int index = payload.toInt();
      if (index < 0 || index >= (int)scanResults.size()) {
        Serial.println("Invalid scan index.");
        return;
      }
      openConnectionByAddress(scanResults[index].address);
      return;
    }
    // Parse MAC address
    esp_bd_addr_t addr = {0};
    int found = sscanf(payload.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                       &addr[0], &addr[1], &addr[2], &addr[3], &addr[4], &addr[5]);
    if (found == 6) {
      openConnectionByAddress(addr);
      return;
    }
    Serial.println("Invalid CONNECT payload.");
    return;
  }

  if (cmd.startsWith("SEND:")) {
    String payload = line.substring(5);
    int firstColon = payload.indexOf(':');
    if (firstColon < 0) {
      Serial.println("SEND command must be SEND:<handle>:<hex_value>");
      return;
    }
    String handleToken = payload.substring(0, firstColon);
    String valueToken = payload.substring(firstColon + 1);
    handleToken.trim();
    valueToken.trim();
    if (handleToken.length() == 0 || valueToken.length() == 0) {
      Serial.println("SEND command missing handle or value.");
      return;
    }
    uint16_t handle = parseHandle(handleToken);
    std::vector<uint8_t> payloadBytes;
    if (!parseHexValue(valueToken, payloadBytes) || payloadBytes.empty()) {
      Serial.println("Invalid hex value.");
      return;
    }
    if (!connected) {
      Serial.println("Not connected.");
      return;
    }
    esp_err_t err = esp_ble_gattc_write_char(gattc_if,
                                             conn_id,
                                             handle,
                                             payloadBytes.size(),
                                             payloadBytes.data(),
                                             ESP_GATT_WRITE_TYPE_RSP,
                                             ESP_GATT_AUTH_REQ_NONE);
    if (err != ESP_OK) {
      Serial.printf("Write request error: %d\n", err);
    }
    return;
  }

  Serial.println("Unknown command. Type HELP.");
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("ESP32 BLE ATT Serial Bridge");
  printHelp();

  BLEDevice::init("");
  esp_ble_gap_register_callback(gapEventHandler);
  esp_ble_gattc_register_callback(gattcEventHandler);
  esp_ble_gattc_app_register(APP_ID);
  scanResults.reserve(16);
}

void loop() {
  static String line = "";
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      if (line.length() > 0) {
        handleCommand(line);
        line = "";
      }
      continue;
    }
    line += c;
  }
  delay(10);
}
