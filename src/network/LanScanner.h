#pragma once
#include <Arduino.h>
#include <lwip/netif.h>
#include <lwip/priv/tcpip_priv.h>
#include <atomic>
#include <mutex>
#include <vector>

// Discovers LAN devices via a background ARP sweep and sends Wake-on-LAN magic packets.
// Thread-safe: scan() runs in its own FreeRTOS task while foundDevices() is read from WebUi.
class LanScanner {
 public:
  struct Device {
    uint32_t ipNetworkOrder;
    uint8_t mac[6];
  };

  void startScan();
  bool isScanning() const { return scanning_; }
  std::vector<Device> foundDevices();

  // Sends a UDP broadcast Wake-on-LAN magic packet (6x 0xFF + 16x MAC) to port 9.
  static bool sendWakePacket(const String &macText);

  // Accepts aa:bb:cc:dd:ee:ff, aa-bb-..., or 12 raw hex digits.
  static bool parseMac(const String &macText, uint8_t out[6]);
  static String formatMac(const uint8_t mac[6]);

 private:
  // lwIP holds only ARP_TABLE_SIZE entries, so probe small batches and drain the table each round.
  static constexpr uint8_t ARP_BATCH_SIZE = 6;
  static constexpr uint32_t ARP_WAIT_MS = 350;
  static constexpr uint32_t SCAN_TASK_STACK = 4096;

  struct ArpCallContext {
    tcpip_api_call_data base;  // Must remain first: lwIP casts tcpip_api_call_data* back to this struct.
    LanScanner *scanner;
    netif *interface;
    uint32_t startIpHostOrder;
    uint8_t count;
  };

  void runSweep();
  void recordDevice(uint32_t ipNetworkOrder, const uint8_t mac[6]);

  static err_t sendArpBatch(tcpip_api_call_data *data);
  static err_t collectArpEntries(tcpip_api_call_data *data);

  std::atomic<bool> scanning_{false};
  std::mutex lock_;
  std::vector<Device> devices_;
};
