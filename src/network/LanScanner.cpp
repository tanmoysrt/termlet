#include "LanScanner.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/etharp.h>

void LanScanner::startScan() {
  if (scanning_.exchange(true)) {
    return;
  }

  xTaskCreate(
      [](void *context) {
        static_cast<LanScanner *>(context)->runSweep();
        vTaskDelete(nullptr);
      },
      "lan-scan", SCAN_TASK_STACK, this, 1, nullptr);
}

std::vector<LanScanner::Device> LanScanner::foundDevices() {
  std::lock_guard<std::mutex> guard(lock_);
  return devices_;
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

  WiFiUDP udp;
  const bool sent = udp.beginPacket(WiFi.broadcastIP(), 9) &&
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
    out[index] = static_cast<uint8_t>(strtoul(hexDigits.substring(index * 2, index * 2 + 2).c_str(), nullptr, 16));
  }
  return true;
}

String LanScanner::formatMac(const uint8_t mac[6]) {
  char formatted[18];
  snprintf(formatted, sizeof(formatted), "%02x:%02x:%02x:%02x:%02x:%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return formatted;
}

void LanScanner::runSweep() {
  auto *staNetif = static_cast<netif *>(
      esp_netif_get_netif_impl(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")));
  const uint32_t localIp = ntohl(static_cast<uint32_t>(WiFi.localIP()));
  uint32_t subnetMask = ntohl(static_cast<uint32_t>(WiFi.subnetMask()));

  if (staNetif && localIp != 0) {
    // Clamp large subnets to our local /24 so the sweep finishes within ~15 seconds.
    if (~subnetMask > 255) {
      subnetMask = 0xffffff00;
    }

    const uint32_t networkBase = localIp & subnetMask;
    const uint32_t lastHost = (networkBase | ~subnetMask) - 1;

    {
      std::lock_guard<std::mutex> guard(lock_);
      devices_.clear();
    }

    for (uint32_t host = networkBase + 1; host <= lastHost; host += ARP_BATCH_SIZE) {
      const uint8_t batchCount = static_cast<uint8_t>(min<uint32_t>(ARP_BATCH_SIZE, lastHost - host + 1));
      ArpCallContext call{{}, this, staNetif, host, batchCount};
      tcpip_api_call(sendArpBatch, &call.base);
      delay(ARP_WAIT_MS);
      tcpip_api_call(collectArpEntries, &call.base);
    }
  }

  scanning_ = false;
}

err_t LanScanner::sendArpBatch(tcpip_api_call_data *data) {
  auto *call = reinterpret_cast<ArpCallContext *>(data);
  for (uint8_t offset = 0; offset < call->count; offset++) {
    ip4_addr_t targetAddress;
    targetAddress.addr = htonl(call->startIpHostOrder + offset);
    etharp_request(call->interface, &targetAddress);
  }
  return ERR_OK;
}

err_t LanScanner::collectArpEntries(tcpip_api_call_data *data) {
  auto *call = reinterpret_cast<ArpCallContext *>(data);
  for (size_t index = 0; index < ARP_TABLE_SIZE; index++) {
    ip4_addr_t *ipAddress = nullptr;
    netif *entryInterface = nullptr;
    eth_addr *macAddress = nullptr;

    if (etharp_get_entry(index, &ipAddress, &entryInterface, &macAddress) &&
        entryInterface == call->interface) {
      call->scanner->recordDevice(ipAddress->addr, macAddress->addr);
    }
  }
  return ERR_OK;
}

void LanScanner::recordDevice(uint32_t ipNetworkOrder, const uint8_t mac[6]) {
  std::lock_guard<std::mutex> guard(lock_);
  for (const auto &existing : devices_) {
    if (existing.ipNetworkOrder == ipNetworkOrder) {
      return;
    }
  }

  Device device{ipNetworkOrder, {}};
  memcpy(device.mac, mac, sizeof(device.mac));
  devices_.push_back(device);
}
