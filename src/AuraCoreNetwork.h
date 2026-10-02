#ifndef AURA_CORE_NETWORK_H
#define AURA_CORE_NETWORK_H

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

namespace aura {

enum class NetworkState : uint8_t {
  Idle,
  Connecting,
  Provisioning,
  Connected,
  Error,
};

struct NetworkConfig {
  const char* portalSsid = "AuraCore-Setup";
  const char* portalPassword = nullptr;
  const char* hostname = nullptr;
  uint32_t connectTimeoutMs = 15000;
};

/**
 * ESP32 Wi-Fi station connection with a password-protected browser provisioning portal.
 * Store one instance for the lifetime of the sketch and call loop() from Arduino loop().
 * Only one NetworkProvisioner may be active because the portal listens on port 80.
 */
class NetworkProvisioner {
 public:
  NetworkProvisioner();

  /**
   * Scans at startup and connects to the strongest matching Wi-Fi profile retained in ESP32 NVS.
   * Hold the sketch's provisioning button to open the portal and add or replace a profile.
   * portalPassword must contain at least 8 characters; invalid configuration returns false.
   */
  bool begin(const NetworkConfig& config = NetworkConfig());

  /// Drives the non-blocking connection state machine and provisioning HTTP server.
  void loop();

  NetworkState state() const;
  bool isConnected() const;
  bool isProvisioned();
  IPAddress localIp() const;
  IPAddress portalIp() const;
  String portalSsid() const;
  String runtimeHost();
  uint16_t runtimePort();

  /// Deletes every stored Wi-Fi profile without changing the current connection state.
  bool resetCredentials();

  /// Deletes stored credentials and starts the provisioning portal.
  bool resetAndStartProvisioning();

 private:
  static NetworkProvisioner* activeInstance_;
  static void handleWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info);

  void connectSavedNetwork(bool usePreferredBssid = true);
  bool hasSavedProfiles();
  bool loadProfile(uint8_t index, String& ssid, String& auth, String& password, String& username, String& identity, String* runtimeHost = nullptr, uint16_t* runtimePort = nullptr, String* bssid = nullptr, uint8_t* channel = nullptr);
  bool saveProfile(const String& ssid, const String& auth, const String& password, const String& username, const String& identity, const String& runtimeHost, uint16_t runtimePort, const String& bssid, uint8_t channel);
  void startSavedNetworkScan();
  void connectBestSavedNetwork(int16_t scanResult);
  bool startPortal();
  String buildPortalPage();
  void handlePortalRoot();
  void handlePortalRescan();
  void handlePortalSave();
  void setState(NetworkState state);

  WebServer server_;
  DNSServer dnsServer_;
  Preferences preferences_;
  NetworkConfig config_;
  NetworkState state_;
  bool started_;
  bool portalRunning_;
  bool routesConfigured_;
  bool eventsConfigured_;
  bool preferencesOpen_;
  bool savedNetworkScanPending_;
  uint8_t activeProfileIndex_;
  uint8_t preferredBssid_[6];
  uint8_t preferredChannel_;
  bool preferredBssidAvailable_;
  bool bssidFallbackAttempted_;
  uint32_t connectStartedAt_;
};

}  // namespace aura

#endif