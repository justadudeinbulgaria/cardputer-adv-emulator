#include "Arduino.h"
#include "BleKeyboard.h"
#include "ESPmDNS.h"
#include "FastLED.h"
#include "USB.h"
#include <globals.h>
#include "core/display.h"

/* BleKeyboard host mock methods matching lib/Bad_Usb_Lib/BleKeyboard.h */
BleKeyboard::BleKeyboard(String deviceName, String deviceManufacturer, uint8_t batteryLevel)
    : deviceName(deviceName), deviceManufacturer(deviceManufacturer), batteryLevel(batteryLevel) {}
void BleKeyboard::begin(const uint8_t *layout, uint16_t showAs) { _asciimap = layout; appearance = showAs; }
void BleKeyboard::end(void) {}
void BleKeyboard::sendReport(KeyReport *keys) { (void)keys; }
void BleKeyboard::sendReport(MediaKeyReport *keys) { (void)keys; }
bool BleKeyboard::isConnected(void) { return false; }
void BleKeyboard::setBatteryLevel(uint8_t level) { batteryLevel = level; }
void BleKeyboard::setName(String name) { deviceName = name; }
void BleKeyboard::setDelay(uint32_t ms) { _delay_ms = ms; }
void BleKeyboard::set_vendor_id(uint16_t v) { vid = v; }
void BleKeyboard::set_product_id(uint16_t p) { pid = p; }
void BleKeyboard::set_version(uint16_t ver) { version = ver; }
size_t BleKeyboard::press(uint8_t k) { (void)k; return 1; }
size_t BleKeyboard::press(const MediaKeyReport k) { (void)k; return 1; }
size_t BleKeyboard::release(uint8_t k) { (void)k; return 1; }
size_t BleKeyboard::release(const MediaKeyReport k) { (void)k; return 1; }
size_t BleKeyboard::write(uint8_t c) { (void)c; return 1; }
size_t BleKeyboard::write(const MediaKeyReport c) { (void)c; return 1; }
size_t BleKeyboard::write(const uint8_t *buffer, size_t size) { (void)buffer; return size; }
void BleKeyboard::releaseAll(void) {}

#include "modules/ethernet/ARPScanner.h"
#include "modules/ethernet/DHCPStarvation.h"
#include "modules/ethernet/EthernetHelper.h"
#include "modules/ethernet/MACFlooding.h"
#include "modules/fm/fm.h"
#include "modules/lora/LoRaRF.h"
#include "modules/lora/lora_monitor.h"
#include "modules/rfid/PN532KillerTools.h"
#include "modules/rfid/amiibo.h"
#include "modules/rfid/chameleon.h"
#include "modules/rfid/emv_reader.hpp"
#include "modules/rfid/pn532ble.h"
#include "modules/rfid/rfid125.h"
#include "modules/rfid/srix_tool.h"
#include "modules/rfid/tag_o_matic.h"

CFastLED FastLED;
MDNSResponder MDNS;
ESPUSB USB;

/* Optional external add-on hat stubs (Spec Section 2 Non-Goals: W5500, PN532/MFRC522, SX126x LoRa, Si4713 FM) */

EthernetHelper::EthernetHelper() = default;
EthernetHelper::~EthernetHelper() = default;
bool EthernetHelper::setup() { return false; }
bool EthernetHelper::is_connected() { return false; }
void EthernetHelper::stop() {}
void run_arp_scanner() { displayError("W5500 not found"); }
ARPScanner::ARPScanner(esp_netif_t *esp_net_interface) { (void)esp_net_interface; }
ARPScanner::~ARPScanner() = default;
DHCPStarvation::DHCPStarvation() { displayError("W5500 not found"); }
DHCPStarvation::~DHCPStarvation() = default;
MACFlooding::MACFlooding() { displayError("W5500 not found"); }
MACFlooding::~MACFlooding() = default;

void fm_live_run(bool reserved) { (void)reserved; displayError("Si4713 FM not found"); }
void fm_stop() {}
void fm_spectrum() { displayError("Si4713 FM not found"); }
void fm_ta_run() { displayError("Si4713 FM not found"); }
bool fm_begin() { return false; }

void lorachat() { displayError("LoRa module not found"); }
void loraconf() { displayError("LoRa module not found"); }
void clearLoraRadio() {}
void loraMonitor() { displayError("LoRa module not found"); }
void changeusername() {}
void chfreq() {}

TagOMatic::TagOMatic() { displayError("RFID module not found"); }
TagOMatic::TagOMatic(RFID_State initial_state) { (void)initial_state; displayError("RFID module not found"); }
TagOMatic::TagOMatic(bool headless_mode) { (void)headless_mode; }
TagOMatic::~TagOMatic() = default;
String TagOMatic::read_tag_headless(int timeout_seconds) { (void)timeout_seconds; return ""; }
String TagOMatic::read_uid_headless(int timeout_seconds) { (void)timeout_seconds; return ""; }
int TagOMatic::write_tag_headless(int timeout_seconds) { (void)timeout_seconds; return -1; }
String TagOMatic::save_file_headless(String filename) { (void)filename; return ""; }
int TagOMatic::load_file_headless(String filename) { (void)filename; return -1; }

void EMVReader::setup() { displayError("RFID module not found"); }
RFID125::RFID125() { displayError("RFID 125kHz not found"); }

Amiibolink::Amiibolink(bool debug) { _debug = debug; }
Amiibolink::~Amiibolink() = default;
Amiibo::Amiibo() { displayError("Amiibolink not found"); }
Amiibo::~Amiibo() = default;

ChameleonUltra::ChameleonUltra(bool debug) { _debug = debug; }
ChameleonUltra::~ChameleonUltra() = default;
Chameleon::Chameleon() { displayError("Chameleon not found"); }
Chameleon::~Chameleon() = default;

PN532_BLE::PN532_BLE(bool debug) { _debug = debug; }
PN532_BLE::~PN532_BLE() = default;
Pn532ble::Pn532ble() { displayError("PN532 BLE not found"); }
Pn532ble::~Pn532ble() = default;

PN532_UART::PN532_UART(HardwareSerial &s) : serial(s) {}
PN532_UART::~PN532_UART() = default;
PN532Killer::PN532Killer(HardwareSerial &s) : PN532_UART(s) {}
PN532Killer::~PN532Killer() = default;
PN532KillerTools::PN532KillerTools() { displayError("PN532 Killer not found"); }
PN532KillerTools::~PN532KillerTools() = default;

Arduino_PN532_SRIX::Arduino_PN532_SRIX(uint8_t irq, uint8_t reset) : _irq(irq), _reset(reset) {}
Arduino_PN532_SRIX::Arduino_PN532_SRIX() : _irq(0), _reset(0) {}
SRIXTool::SRIXTool() { displayError("PN532 SRIX not found"); }
SRIXTool::SRIXTool(bool headless_mode) { (void)headless_mode; }
SRIXTool::~SRIXTool() = default;
String SRIXTool::read_tag_headless(int timeout_seconds) { (void)timeout_seconds; return ""; }
int SRIXTool::write_tag_headless(int timeout_seconds) { (void)timeout_seconds; return -1; }
String SRIXTool::save_file_headless(String filename) { (void)filename; return ""; }
int SRIXTool::load_file_headless(String filename) { (void)filename; return -1; }
int SRIXTool::write_single_block_headless(uint8_t block_num, const uint8_t *block_data) {
    (void)block_num; (void)block_data; return -1;
}
void PN532_SRIX() { displayError("PN532 SRIX not found"); }
