#pragma once
#include <Arduino.h>
#include <vector>

struct netif;

// Discovers LAN devices via a cooperative non-blocking ARP sweep and sends Wake-on-LAN packets.
class LanScanner {
 public:
  struct Device {
    uint32_t ipNetworkOrder;
    uint8_t mac[6];
  };

  void startScan();
  void loop();

  bool isScanning() const { return phase_ != Phase::Idle; }
  const std::vector<Device> &foundDevices() const { return devices_; }

  static bool sendWakePacket(const String &macText);
  static bool parseMac(const String &macText, uint8_t out[6]);
  static String formatMac(const uint8_t mac[6]);

 private:
  enum class Phase : uint8_t { Idle, SendBatch, WaitBatch };

  static constexpr uint8_t ARP_BATCH_SIZE = 6;
  static constexpr unsigned long ARP_WAIT_MS = 350;
  static constexpr size_t MAX_DEVICES = 48;

  static netif *findStationNetif();
  void sendBatch(netif *staNetif);
  void collectEntries(netif *staNetif);
  void recordDevice(uint32_t ipNetworkOrder, const uint8_t mac[6]);

  Phase phase_ = Phase::Idle;
  uint32_t nextHost_ = 0;
  uint32_t lastHost_ = 0;
  unsigned long batchSentAtMs_ = 0;
  std::vector<Device> devices_;
};
