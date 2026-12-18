#include "LanScanner.h"
#include <WiFiUdp.h>
#include <lwip/etharp.h>
#include <lwip/netif.h>
#include "../core/Platform.h"
#if defined(ESP32)
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/priv/tcpip_priv.h>
#endif

void LanScanner::startScan() {
  if (phase_ != Phase::Idle) {
    return;
  }

  const uint32_t localIp = ntohl(static_cast<uint32_t>(WiFi.localIP()));
  uint32_t subnetMask = ntohl(static_cast<uint32_t>(WiFi.subnetMask()));
  if (localIp == 0 || !findStationNetif()) {
    return;
  }

  if (~subnetMask > 255) {
    subnetMask = 0xffffff00u;
  }

  const uint32_t networkBase = localIp & subnetMask;
  nextHost_ = networkBase + 1;
  lastHost_ = (networkBase | ~subnetMask) - 1;
  devices_.clear();
  phase_ = Phase::SendBatch;
}

void LanScanner::loop() {
  if (phase_ == Phase::Idle) {
    return;
  }

  netif *staNetif = findStationNetif();
  if (!staNetif) {
    phase_ = Phase::Idle;
    return;
  }

  if (phase_ == Phase::SendBatch) {
    if (nextHost_ > lastHost_) {
      phase_ = Phase::Idle;
      return;
    }
    sendBatch(staNetif);
    batchSentAtMs_ = millis();
    phase_ = Phase::WaitBatch;
    return;
  }

  if (millis() - batchSentAtMs_ >= ARP_WAIT_MS) {
    collectEntries(staNetif);
    phase_ = nextHost_ > lastHost_ ? Phase::Idle : Phase::SendBatch;
  }
}

bool LanScanner::sendWakePacket(const String &macText) {
  uint8_t mac[6];
  if (!parseMac(macText, mac)) {
    return false;
  }

  uint8_t packet[102];
  memset(packet, 0xff, 6);
  for (int repeat = 0; repeat < 16; repeat++) {
    memcpy(packet + 6 + repeat * 6, mac, 6);
  }

  const uint32_t broadcast =
      static_cast<uint32_t>(WiFi.localIP()) | ~static_cast<uint32_t>(WiFi.subnetMask());
  WiFiUDP udp;
  const bool sent = udp.beginPacket(IPAddress(broadcast), 9) &&
                    udp.write(packet, sizeof(packet)) == sizeof(packet) &&
                    udp.endPacket();
  udp.stop();
  return sent;
}

bool LanScanner::parseMac(const String &macText, uint8_t out[6]) {
  String hexDigits;
  hexDigits.reserve(12);

  for (char ch : macText) {
    if (isxdigit(static_cast<unsigned char>(ch))) {
      hexDigits += ch;
    } else if (ch != ':' && ch != '-') {
      return false;
    }
  }

  if (hexDigits.length() != 12) {
    return false;
  }

  for (int index = 0; index < 6; index++) {
    out[index] = static_cast<uint8_t>(
        strtoul(hexDigits.substring(index * 2, index * 2 + 2).c_str(), nullptr, 16));
  }
  return true;
}

String LanScanner::formatMac(const uint8_t mac[6]) {
  char formatted[18];
  snprintf(formatted, sizeof(formatted), "%02x:%02x:%02x:%02x:%02x:%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return formatted;
}

netif *LanScanner::findStationNetif() {
  const uint32_t localIp = static_cast<uint32_t>(WiFi.localIP());
  if (localIp == 0) {
    return nullptr;
  }
#if defined(ESP8266)
  for (netif *iface = netif_list; iface != nullptr; iface = iface->next) {
    if (iface->ip_addr.addr == localIp) {
      return iface;
    }
  }
  return nullptr;
#else
  return static_cast<netif *>(
      esp_netif_get_netif_impl(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")));
#endif
}

void LanScanner::sendBatch(netif *staNetif) {
  const uint8_t batchCount =
      static_cast<uint8_t>(min<uint32_t>(ARP_BATCH_SIZE, lastHost_ - nextHost_ + 1));
#if defined(ESP8266)
  for (uint8_t offset = 0; offset < batchCount; offset++) {
    ip4_addr_t targetAddress;
    targetAddress.addr = htonl(nextHost_ + offset);
    etharp_request(staNetif, &targetAddress);
  }
#else
  struct SendCall {
    tcpip_api_call_data base;
    netif *iface;
    uint32_t startIpHostOrder;
    uint8_t count;
  };
  SendCall call{{}, staNetif, nextHost_, batchCount};
  tcpip_api_call(
      [](tcpip_api_call_data *data) -> err_t {
        auto *ctx = reinterpret_cast<SendCall *>(data);
        for (uint8_t offset = 0; offset < ctx->count; offset++) {
          ip4_addr_t targetAddress;
          targetAddress.addr = htonl(ctx->startIpHostOrder + offset);
          etharp_request(ctx->iface, &targetAddress);
        }
        return ERR_OK;
      },
      &call.base);
#endif
  nextHost_ += batchCount;
}

void LanScanner::collectEntries(netif *staNetif) {
#if defined(ESP8266)
  for (size_t index = 0; index < ARP_TABLE_SIZE; index++) {
    ip4_addr_t *ipAddress = nullptr;
    netif *entryInterface = nullptr;
    eth_addr *macAddress = nullptr;

    if (etharp_get_entry(index, &ipAddress, &entryInterface, &macAddress) &&
        entryInterface == staNetif) {
      recordDevice(ipAddress->addr, macAddress->addr);
    }
  }
#else
  struct CollectCall {
    tcpip_api_call_data base;
    LanScanner *scanner;
    netif *iface;
  };
  CollectCall call{{}, this, staNetif};
  tcpip_api_call(
      [](tcpip_api_call_data *data) -> err_t {
        auto *ctx = reinterpret_cast<CollectCall *>(data);
        for (size_t index = 0; index < ARP_TABLE_SIZE; index++) {
          ip4_addr_t *ipAddress = nullptr;
          netif *entryInterface = nullptr;
          eth_addr *macAddress = nullptr;

          if (etharp_get_entry(index, &ipAddress, &entryInterface, &macAddress) &&
              entryInterface == ctx->iface) {
            ctx->scanner->recordDevice(ipAddress->addr, macAddress->addr);
          }
        }
        return ERR_OK;
      },
      &call.base);
#endif
}

void LanScanner::recordDevice(uint32_t ipNetworkOrder, const uint8_t mac[6]) {
  if (devices_.size() >= MAX_DEVICES) {
    return;
  }
  for (const auto &existing : devices_) {
    if (existing.ipNetworkOrder == ipNetworkOrder) {
      return;
    }
  }

  Device device{ipNetworkOrder, {}};
  memcpy(device.mac, mac, sizeof(device.mac));
  devices_.push_back(device);
}
