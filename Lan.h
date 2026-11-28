#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/etharp.h>
#include <lwip/priv/tcpip_priv.h>
#include <atomic>
#include <mutex>
#include <vector>

// The local network, for Wake-on-LAN: finds the devices on it (an ARP sweep of the subnet) and
// sends magic packets. The sweep runs in its own task; lwIP calls run in the TCP/IP thread.
class Lan {
 public:
  struct Device {
    uint32_t ip;  // network order
    uint8_t mac[6];
  };

  void scan() {
    if (scanning_.exchange(true)) return;
    xTaskCreate([](void *self) {
      static_cast<Lan *>(self)->sweep();
      vTaskDelete(nullptr);
    }, "lan-scan", 4096, this, 1, nullptr);
  }

  bool scanning() const { return scanning_; }

  std::vector<Device> found() {
    std::lock_guard<std::mutex> hold(lock_);
    return found_;
  }

  // The magic packet: 6 x 0xff, then the MAC 16 times, to the subnet's broadcast address.
  static bool wake(const String &mac) {
    uint8_t m[6], packet[102];
    if (!parseMac(mac, m)) return false;
    memset(packet, 0xff, 6);
    for (int i = 0; i < 16; i++) memcpy(packet + 6 + i * 6, m, 6);
    WiFiUDP udp;
    bool ok = udp.beginPacket(WiFi.broadcastIP(), 9) && udp.write(packet, sizeof(packet)) == sizeof(packet) && udp.endPacket();
    udp.stop();
    return ok;
  }

  // aa:bb:cc:dd:ee:ff, aa-bb-..., or 12 hex digits.
  static bool parseMac(const String &s, uint8_t out[6]) {
    String hex;
    for (char c : s)
      if (isxdigit(c)) hex += c;
      else if (c != ':' && c != '-') return false;
    if (hex.length() != 12) return false;
    for (int i = 0; i < 6; i++) out[i] = strtoul(hex.substring(i * 2, i * 2 + 2).c_str(), nullptr, 16);
    return true;
  }

  static String formatMac(const uint8_t m[6]) {
    char out[18];
    snprintf(out, sizeof(out), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    return out;
  }

 private:
  // lwIP keeps only ARP_TABLE_SIZE entries, so ask a few addresses at a time and read the table
  // after each batch.
  static constexpr uint8_t BATCH = 6;
  static constexpr uint32_t WAIT_MS = 350;

  struct Call {
    tcpip_api_call_data base;  // first: lwIP casts back to it
    Lan *self;
    netif *nif;
    uint32_t from;  // host order
    uint8_t count;
  };

  std::atomic<bool> scanning_{false};
  std::mutex lock_;
  std::vector<Device> found_;

  void sweep() {
    netif *nif = (netif *)esp_netif_get_netif_impl(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"));
    uint32_t ip = ntohl((uint32_t)WiFi.localIP()), mask = ntohl((uint32_t)WiFi.subnetMask());
    if (nif && ip) {
      if (~mask > 255) mask = 0xffffff00;  // big subnets: only our /24
      uint32_t net = ip & mask, last = (net | ~mask) - 1;
      {
        std::lock_guard<std::mutex> hold(lock_);
        found_.clear();
      }
      for (uint32_t from = net + 1; from <= last; from += BATCH) {
        Call call{{}, this, nif, from, (uint8_t)min<uint32_t>(BATCH, last - from + 1)};
        tcpip_api_call(request, &call.base);
        delay(WAIT_MS);
        tcpip_api_call(collect, &call.base);
      }
    }
    scanning_ = false;
  }

  static err_t request(tcpip_api_call_data *data) {
    Call *call = (Call *)data;
    for (uint8_t i = 0; i < call->count; i++) {
      ip4_addr_t addr;
      addr.addr = htonl(call->from + i);
      etharp_request(call->nif, &addr);
    }
    return ERR_OK;
  }

  static err_t collect(tcpip_api_call_data *data) {
    Call *call = (Call *)data;
    for (size_t i = 0; i < ARP_TABLE_SIZE; i++) {
      ip4_addr_t *ip;
      netif *nif;
      eth_addr *eth;
      if (etharp_get_entry(i, &ip, &nif, &eth) && nif == call->nif) call->self->add(ip->addr, eth->addr);
    }
    return ERR_OK;
  }

  void add(uint32_t ip, const uint8_t mac[6]) {
    std::lock_guard<std::mutex> hold(lock_);
    for (const auto &d : found_)
      if (d.ip == ip) return;
    Device d{ip, {}};
    memcpy(d.mac, mac, 6);
    found_.push_back(d);
  }
};
