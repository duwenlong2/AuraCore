#include "AuraCoreNetwork.h"

#include <esp_wifi.h>
#include <cstring>
#include <vector>

namespace {

const char* kPreferencesNamespace = "auracorenet";
const char* kSsidKey = "ssid";
const char* kPasswordKey = "password";
const char* kAuthKey = "auth";
const char* kUsernameKey = "username";
const char* kIdentityKey = "identity";
const char* kBssidKey = "bssid";
const char* kChannelKey = "channel";
const char* kRuntimeHostKey = "runtime_host";
const char* kRuntimePortKey = "runtime_port";
const uint8_t kPortalChannel = 1;
const uint8_t kMaxSavedProfiles = 5;
// Some ESP32-C3 Super Mini boards cannot reliably advertise or associate at the default TX power.
const wifi_power_t kWifiTxPower = WIFI_POWER_8_5dBm;

String profileKey(uint8_t index, const char* field) {
  return String("wifi") + index + field;
}

String htmlEscape(const String& value) {
  String escaped;
  escaped.reserve(value.length());
  for (size_t index = 0; index < value.length(); ++index) {
    switch (value[index]) {
      case '&': escaped += F("&amp;"); break;
      case '<': escaped += F("&lt;"); break;
      case '>': escaped += F("&gt;"); break;
      case '"': escaped += F("&quot;"); break;
      case '\'': escaped += F("&#39;"); break;
      default: escaped += value[index]; break;
    }
  }
  return escaped;
}

const char* authModeName(wifi_auth_mode_t authMode) {
  if (authMode == WIFI_AUTH_OPEN) return "Open";
  if (authMode == WIFI_AUTH_WPA2_ENTERPRISE) return "Enterprise";
  return "Password required";
}

const char* portalAuthType(wifi_auth_mode_t authMode) {
  if (authMode == WIFI_AUTH_OPEN) return "open";
  if (authMode == WIFI_AUTH_WPA2_ENTERPRISE) return "enterprise";
  return "personal";
}

const char* connectionAuthName(const String& auth) {
  if (auth == "open") return "open network";
  if (auth == "enterprise") return "WPA2-Enterprise (PEAP)";
  return "Wi-Fi password";
}

bool parseBssid(const String& value, uint8_t* bssid) {
  if (value.length() != 17) return false;
  for (int index = 0; index < 6; ++index) {
    if (index > 0 && value[index * 3 - 1] != ':') return false;
    char hex[3] = { value[index * 3], value[index * 3 + 1], '\0' };
    char* end = nullptr;
    const long byteValue = strtol(hex, &end, 16);
    if (!end || *end != '\0' || byteValue < 0 || byteValue > 255) return false;
    bssid[index] = static_cast<uint8_t>(byteValue);
  }
  return true;
}

}  // namespace

namespace aura {

NetworkProvisioner* NetworkProvisioner::activeInstance_ = nullptr;

NetworkProvisioner::NetworkProvisioner()
  : server_(80), state_(NetworkState::Idle), started_(false), portalRunning_(false), routesConfigured_(false), eventsConfigured_(false), preferencesOpen_(false), savedNetworkScanPending_(false), activeProfileIndex_(0), preferredBssid_{}, preferredChannel_(0), preferredBssidAvailable_(false), bssidFallbackAttempted_(true), connectStartedAt_(0) {}

bool NetworkProvisioner::begin(const NetworkConfig& config) {
  if (started_ || (activeInstance_ && activeInstance_ != this)) return false;
  if (!config.portalSsid || !*config.portalSsid || !config.portalPassword || strlen(config.portalPassword) < 8) {
    setState(NetworkState::Error);
    return false;
  }

  config_ = config;
  if (config_.hostname && *config_.hostname) WiFi.setHostname(config_.hostname);
  started_ = true;
  activeInstance_ = this;
  if (!eventsConfigured_) {
    WiFi.onEvent(handleWiFiEvent);
    eventsConfigured_ = true;
  }
  preferencesOpen_ = preferences_.begin(kPreferencesNamespace, false);
  if (!preferencesOpen_) {
    activeInstance_ = nullptr;
    setState(NetworkState::Error);
    Serial.println("AuraCore: could not open Wi-Fi credential storage.");
    return false;
  }

  if (!hasSavedProfiles()) {
    const String legacySsid = preferences_.getString(kSsidKey, "");
    if (!legacySsid.isEmpty()) {
      saveProfile(
        legacySsid,
        preferences_.getString(kAuthKey, "personal"),
        preferences_.getString(kPasswordKey, ""),
        preferences_.getString(kUsernameKey, ""),
        preferences_.getString(kIdentityKey, ""),
        preferences_.getString(kRuntimeHostKey, ""),
        preferences_.getUShort(kRuntimePortKey, 49000),
        preferences_.getString(kBssidKey, ""),
        static_cast<uint8_t>(preferences_.getInt(kChannelKey, 0))
      );
    }
  }
  if (!hasSavedProfiles()) {
    Serial.println("AuraCore: no saved Wi-Fi profiles; hold BOOT for 3000 ms to start setup.");
    return true;
  }
  Serial.println("AuraCore: scanning for saved Wi-Fi profiles.");
  startSavedNetworkScan();
  return true;
}

void NetworkProvisioner::loop() {
  if (!started_) return;
  if (portalRunning_) {
    dnsServer_.processNextRequest();
    server_.handleClient();
  }

  if (savedNetworkScanPending_) {
    const int16_t scanResult = WiFi.scanComplete();
    if (scanResult == WIFI_SCAN_RUNNING) return;
    savedNetworkScanPending_ = false;
    if (scanResult >= 0) {
      connectBestSavedNetwork(scanResult);
      WiFi.scanDelete();
    } else {
      Serial.println("AuraCore: saved Wi-Fi scan failed; hold BOOT for 3000 ms to start setup.");
      setState(NetworkState::Idle);
    }
    return;
  }

  if (state_ == NetworkState::Connecting && WiFi.status() == WL_CONNECTED) {
    String ssid, auth, password, username, identity, runtimeHost;
    uint16_t runtimePort = 49000;
    const String connectedBssid = WiFi.BSSIDstr();
    const uint8_t* connectedBssidBytes = WiFi.BSSID();
    if (loadProfile(activeProfileIndex_, ssid, auth, password, username, identity, &runtimeHost, &runtimePort) && connectedBssid.length() == 17 && connectedBssidBytes) {
      saveProfile(ssid, auth, password, username, identity, runtimeHost, runtimePort, connectedBssid, WiFi.channel());
      memcpy(preferredBssid_, connectedBssidBytes, sizeof(preferredBssid_));
      preferredChannel_ = WiFi.channel();
      preferredBssidAvailable_ = true;
    }
    WiFi.softAPdisconnect(false);
    WiFi.mode(WIFI_STA);
    dnsServer_.stop();
    server_.stop();
    portalRunning_ = false;
    setState(NetworkState::Connected);
    Serial.printf("AuraCore: connected, IP: %s\n", WiFi.localIP().toString().c_str());
    return;
  }

  if (state_ == NetworkState::Connecting && millis() - connectStartedAt_ >= config_.connectTimeoutMs) {
    if (!bssidFallbackAttempted_ && preferredBssidAvailable_) {
      bssidFallbackAttempted_ = true;
      Serial.println("AuraCore: selected AP did not associate; retrying with automatic AP selection for this SSID.");
      connectSavedNetwork(false);
      return;
    }
    Serial.printf("AuraCore: connection timed out after %lu ms; hold BOOT for 3000 ms to start setup.\n", static_cast<unsigned long>(config_.connectTimeoutMs));
    setState(NetworkState::Idle);
  }
}

NetworkState NetworkProvisioner::state() const { return state_; }
bool NetworkProvisioner::isConnected() const { return state_ == NetworkState::Connected; }
bool NetworkProvisioner::isProvisioned() { return preferencesOpen_ && hasSavedProfiles(); }
IPAddress NetworkProvisioner::localIp() const { return isConnected() ? WiFi.localIP() : IPAddress(); }
IPAddress NetworkProvisioner::portalIp() const { return portalRunning_ ? WiFi.softAPIP() : IPAddress(); }
String NetworkProvisioner::portalSsid() const { return config_.portalSsid ? config_.portalSsid : ""; }
String NetworkProvisioner::runtimeHost() {
  return preferencesOpen_ ? preferences_.getString(profileKey(activeProfileIndex_, "rhost").c_str(), "") : "";
}

uint16_t NetworkProvisioner::runtimePort() {
  return preferencesOpen_ ? preferences_.getUShort(profileKey(activeProfileIndex_, "rport").c_str(), 49000) : 49000;
}

bool NetworkProvisioner::hasSavedProfiles() {
  for (uint8_t index = 0; index < kMaxSavedProfiles; ++index) {
    const String ssidKey = profileKey(index, "ssid");
    if (!preferences_.getString(ssidKey.c_str(), "").isEmpty()) return true;
  }
  return false;
}

bool NetworkProvisioner::loadProfile(uint8_t index, String& ssid, String& auth, String& password, String& username, String& identity, String* runtimeHost, uint16_t* runtimePort, String* bssid, uint8_t* channel) {
  const String ssidKey = profileKey(index, "ssid");
  const String authKey = profileKey(index, "auth");
  const String passwordKey = profileKey(index, "pass");
  const String usernameKey = profileKey(index, "user");
  const String identityKey = profileKey(index, "ident");
  ssid = preferences_.getString(ssidKey.c_str(), "");
  if (ssid.isEmpty()) return false;
  auth = preferences_.getString(authKey.c_str(), "personal");
  password = preferences_.getString(passwordKey.c_str(), "");
  username = preferences_.getString(usernameKey.c_str(), "");
  identity = preferences_.getString(identityKey.c_str(), "");
  if (runtimeHost) *runtimeHost = preferences_.getString(profileKey(index, "rhost").c_str(), "");
  if (runtimePort) *runtimePort = preferences_.getUShort(profileKey(index, "rport").c_str(), 49000);
  if (bssid) *bssid = preferences_.getString(profileKey(index, "bssid").c_str(), "");
  if (channel) *channel = preferences_.getUChar(profileKey(index, "channel").c_str(), 0);
  return true;
}

bool NetworkProvisioner::saveProfile(const String& ssid, const String& auth, const String& password, const String& username, const String& identity, const String& runtimeHost, uint16_t runtimePort, const String& bssid, uint8_t channel) {
  uint8_t targetIndex = kMaxSavedProfiles;
  for (uint8_t index = 0; index < kMaxSavedProfiles; ++index) {
    const String profileSsidKey = profileKey(index, "ssid");
    if (preferences_.getString(profileSsidKey.c_str(), "") == ssid) {
      targetIndex = index;
      break;
    }
    if (targetIndex == kMaxSavedProfiles && preferences_.getString(profileSsidKey.c_str(), "").isEmpty()) targetIndex = index;
  }
  if (targetIndex == kMaxSavedProfiles) targetIndex = 0;
  const String ssidKey = profileKey(targetIndex, "ssid");
  const String authKey = profileKey(targetIndex, "auth");
  const String passwordKey = profileKey(targetIndex, "pass");
  const String usernameKey = profileKey(targetIndex, "user");
  const String identityKey = profileKey(targetIndex, "ident");
  const String runtimeHostKey = profileKey(targetIndex, "rhost");
  const String runtimePortKey = profileKey(targetIndex, "rport");
  const String bssidKey = profileKey(targetIndex, "bssid");
  const String channelKey = profileKey(targetIndex, "channel");
  const bool saved =
    preferences_.putString(ssidKey.c_str(), ssid) == ssid.length() &&
    preferences_.putString(authKey.c_str(), auth) == auth.length() &&
    preferences_.putString(passwordKey.c_str(), password) == password.length() &&
    preferences_.putString(usernameKey.c_str(), username) == username.length() &&
    preferences_.putString(identityKey.c_str(), identity) == identity.length() &&
    preferences_.putString(runtimeHostKey.c_str(), runtimeHost) == runtimeHost.length() &&
    preferences_.putUShort(runtimePortKey.c_str(), runtimePort) == sizeof(uint16_t) &&
    preferences_.putString(bssidKey.c_str(), bssid) == bssid.length() &&
    preferences_.putUChar(channelKey.c_str(), channel) == sizeof(uint8_t);
  if (saved) activeProfileIndex_ = targetIndex;
  return saved;
}

void NetworkProvisioner::startSavedNetworkScan() {
  WiFi.mode(WIFI_STA);
  const bool txPowerSet = WiFi.setTxPower(kWifiTxPower);
  Serial.printf("AuraCore: saved Wi-Fi scan TX power: requested 8.5 dBm, applied=%s, reported=%d.\n",
                txPowerSet ? "yes" : "no", static_cast<int>(WiFi.getTxPower()));
  WiFi.setAutoReconnect(false);
  WiFi.scanDelete();
  if (WiFi.scanNetworks(true, true) == WIFI_SCAN_FAILED) {
    Serial.println("AuraCore: could not start saved Wi-Fi scan; hold BOOT for 3000 ms to start setup.");
    setState(NetworkState::Idle);
    return;
  }
  savedNetworkScanPending_ = true;
  setState(NetworkState::Connecting);
}

void NetworkProvisioner::connectBestSavedNetwork(int16_t scanResult) {
  int16_t bestNetworkIndex = -1;
  uint8_t bestProfileIndex = 0;
  for (int16_t networkIndex = 0; networkIndex < scanResult; ++networkIndex) {
    const String scannedSsid = WiFi.SSID(networkIndex);
    const wifi_auth_mode_t scannedAuth = WiFi.encryptionType(networkIndex);
    for (uint8_t profileIndex = 0; profileIndex < kMaxSavedProfiles; ++profileIndex) {
      String ssid, auth, password, username, identity;
      if (!loadProfile(profileIndex, ssid, auth, password, username, identity) || ssid != scannedSsid) continue;
      const bool matchingAuth =
        (auth == "open" && scannedAuth == WIFI_AUTH_OPEN) ||
        (auth == "enterprise" && scannedAuth == WIFI_AUTH_WPA2_ENTERPRISE) ||
        (auth == "personal" && scannedAuth != WIFI_AUTH_OPEN && scannedAuth != WIFI_AUTH_WPA2_ENTERPRISE);
      if (matchingAuth && (bestNetworkIndex < 0 || WiFi.RSSI(networkIndex) > WiFi.RSSI(bestNetworkIndex))) {
        bestNetworkIndex = networkIndex;
        bestProfileIndex = profileIndex;
      }
    }
  }
  if (bestNetworkIndex < 0) {
    Serial.printf("AuraCore: no saved Wi-Fi profile matched %d scanned network(s); hold BOOT for 3000 ms to start setup.\n", scanResult);
    setState(NetworkState::Idle);
    return;
  }
  activeProfileIndex_ = bestProfileIndex;
  String ssid, auth, password, username, identity, runtimeHost, savedBssid;
  uint16_t runtimePort = 49000;
  loadProfile(activeProfileIndex_, ssid, auth, password, username, identity, &runtimeHost, &runtimePort, &savedBssid);
  preferredBssidAvailable_ = false;
  bool storedApVisible = false;
  if (parseBssid(savedBssid, preferredBssid_)) {
    for (int16_t networkIndex = 0; networkIndex < scanResult; ++networkIndex) {
      if (WiFi.SSID(networkIndex) != ssid) continue;
      const wifi_auth_mode_t scannedAuth = WiFi.encryptionType(networkIndex);
      const bool matchingAuth =
        (auth == "open" && scannedAuth == WIFI_AUTH_OPEN) ||
        (auth == "enterprise" && scannedAuth == WIFI_AUTH_WPA2_ENTERPRISE) ||
        (auth == "personal" && scannedAuth != WIFI_AUTH_OPEN && scannedAuth != WIFI_AUTH_WPA2_ENTERPRISE);
      uint8_t scannedBssid[6] = {};
      if (!matchingAuth || !parseBssid(WiFi.BSSIDstr(networkIndex), scannedBssid) || memcmp(preferredBssid_, scannedBssid, sizeof(scannedBssid)) != 0) continue;
      preferredChannel_ = WiFi.channel(networkIndex);
      savedBssid = WiFi.BSSIDstr(networkIndex);
      storedApVisible = true;
      break;
    }
  }
  if (!storedApVisible) {
    const uint8_t* scannedBssid = WiFi.BSSID(bestNetworkIndex);
    preferredBssidAvailable_ = scannedBssid != nullptr;
    if (preferredBssidAvailable_) {
      memcpy(preferredBssid_, scannedBssid, sizeof(preferredBssid_));
      preferredChannel_ = WiFi.channel(bestNetworkIndex);
      savedBssid = WiFi.BSSIDstr(bestNetworkIndex);
    }
  } else {
    preferredBssidAvailable_ = true;
  }
  if (preferredBssidAvailable_) saveProfile(ssid, auth, password, username, identity, runtimeHost, runtimePort, savedBssid, preferredChannel_);
  bssidFallbackAttempted_ = !preferredBssidAvailable_;
  Serial.printf("AuraCore: selected saved profile \"%s\" at %d dBm; AP BSSID=%s channel=%u; AuraBrain Runtime=%s:%u.\n", ssid.c_str(), WiFi.RSSI(bestNetworkIndex), preferredBssidAvailable_ ? (savedBssid.isEmpty() ? WiFi.BSSIDstr(bestNetworkIndex).c_str() : savedBssid.c_str()) : "automatic", preferredChannel_, runtimeHost.isEmpty() ? "<mDNS>" : runtimeHost.c_str(), runtimePort);
  connectSavedNetwork();
}

bool NetworkProvisioner::resetCredentials() {
  if (!preferencesOpen_ && !preferences_.begin(kPreferencesNamespace, false)) return false;
  preferencesOpen_ = true;
  bool cleared = true;
  const char* keys[] = {kSsidKey, kPasswordKey, kAuthKey, kUsernameKey, kIdentityKey, kBssidKey, kChannelKey, kRuntimeHostKey, kRuntimePortKey};
  for (const char* key : keys) {
    if (preferences_.isKey(key) && !preferences_.remove(key)) cleared = false;
  }
  for (uint8_t index = 0; index < kMaxSavedProfiles; ++index) {
    const char* fields[] = {"ssid", "auth", "pass", "user", "ident", "rhost", "rport", "bssid", "channel"};
    for (const char* field : fields) {
      const String key = profileKey(index, field);
      if (preferences_.isKey(key.c_str()) && !preferences_.remove(key.c_str())) cleared = false;
    }
  }
  return cleared;
}

bool NetworkProvisioner::resetAndStartProvisioning() {
  if (!started_) return false;
  Serial.println("AuraCore: starting setup portal; saved Wi-Fi profiles are retained.");
  return startPortal();
}

void NetworkProvisioner::connectSavedNetwork(bool usePreferredBssid) {
  String ssid, auth, password, username, identity;
  if (!loadProfile(activeProfileIndex_, ssid, auth, password, username, identity)) {
    Serial.println("AuraCore: selected saved Wi-Fi profile is unavailable.");
    setState(NetworkState::Idle);
    return;
  }
  const bool useBssid = usePreferredBssid && preferredBssidAvailable_;
  const uint8_t* bssid = useBssid ? preferredBssid_ : nullptr;
  const uint8_t channel = useBssid ? preferredChannel_ : 0;
  char bssidText[18] = "automatic";
  if (useBssid) snprintf(bssidText, sizeof(bssidText), "%02X:%02X:%02X:%02X:%02X:%02X", bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
  Serial.printf("AuraCore: connecting to \"%s\" using %s (BSSID %s, channel %u).\n", ssid.c_str(), connectionAuthName(auth), bssidText, channel);

  WiFi.disconnect(false, false, 1000);
  WiFi.softAPdisconnect(false);
  dnsServer_.stop();
  server_.stop();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  if (auth == "open") {
    WiFi.begin(ssid.c_str(), nullptr, channel, bssid);
  } else if (auth == "enterprise") {
#if CONFIG_ESP_WIFI_ENTERPRISE_SUPPORT
    const String effectiveIdentity = identity.isEmpty() ? username : identity;
    WiFi.begin(ssid.c_str(), WPA2_AUTH_PEAP, effectiveIdentity.c_str(), username.c_str(), password.c_str(), nullptr, nullptr, nullptr, -1, channel, bssid);
#else
    Serial.println("AuraCore: WPA2-Enterprise is not enabled by this ESP32 core.");
    startPortal();
    return;
#endif
  } else {
    WiFi.begin(ssid.c_str(), password.c_str(), channel, bssid);
  }
  connectStartedAt_ = millis();
  portalRunning_ = false;
  setState(NetworkState::Connecting);
}

bool NetworkProvisioner::startPortal() {
  if (activeInstance_ && activeInstance_ != this) {
    setState(NetworkState::Error);
    return false;
  }
  if (portalRunning_) {
    Serial.println("AuraCore: setup portal is already running.");
    return true;
  }
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false, 1000);
  if (!WiFi.mode(WIFI_AP)) {
    setState(NetworkState::Error);
    Serial.println("AuraCore: could not switch to access point mode.");
    return false;
  }
  if (!WiFi.softAP(config_.portalSsid, config_.portalPassword, kPortalChannel)) {
    setState(NetworkState::Error);
    Serial.println("AuraCore: could not start the setup hotspot.");
    return false;
  }
  const bool txPowerSet = WiFi.setTxPower(kWifiTxPower);
  Serial.printf("AuraCore: setup hotspot TX power: requested 8.5 dBm, applied=%s, reported=%d.\n",
                txPowerSet ? "yes" : "no", static_cast<int>(WiFi.getTxPower()));
  dnsServer_.start(53, "*", WiFi.softAPIP());
  if (!routesConfigured_) {
    server_.on("/", HTTP_GET, []() { activeInstance_->handlePortalRoot(); });
    server_.on("/rescan", HTTP_GET, []() { activeInstance_->handlePortalRescan(); });
    server_.on("/save", HTTP_POST, []() { activeInstance_->handlePortalSave(); });
    server_.onNotFound([]() { activeInstance_->handlePortalRoot(); });
    routesConfigured_ = true;
  }
  server_.begin();
  portalRunning_ = true;
  setState(NetworkState::Provisioning);
  Serial.printf("AuraCore: setup hotspot running: SSID \"%s\", channel %d, IP %s, MAC %s.\n", WiFi.softAPSSID().c_str(), kPortalChannel, WiFi.softAPIP().toString().c_str(), WiFi.softAPmacAddress().c_str());
  wifi_config_t apConfig = {};
  const esp_err_t configResult = esp_wifi_get_config(WIFI_IF_AP, &apConfig);
  Serial.printf("AuraCore: setup radio check: mode=%d, config=%d, channel=%u, hidden=%u, clients=%u.\n",
                static_cast<int>(WiFi.getMode()), static_cast<int>(configResult),
                configResult == ESP_OK ? apConfig.ap.channel : 0,
                configResult == ESP_OK ? apConfig.ap.ssid_hidden : 0, WiFi.softAPgetStationNum());
  Serial.println("AuraCore: open the setup page, then select Scan again to list nearby Wi-Fi networks.");
  Serial.printf("AuraCore: join %s and open http://%s\n", config_.portalSsid, WiFi.softAPIP().toString().c_str());
  return true;
}

String NetworkProvisioner::buildPortalPage() {
  String page = F("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Network setup</title><style>body{max-width:480px;margin:32px auto;padding:0 20px;font:16px sans-serif;color:#18221a}fieldset{border:0;padding:0;margin:16px 0}.network{display:block;padding:12px;border:1px solid #cdd8d0;margin:8px 0}.meta{display:block;font-size:13px;color:#536158;margin-top:4px}input,select,button{width:100%;box-sizing:border-box;margin:8px 0;padding:12px;font:inherit}input[type=radio]{width:auto;margin-right:8px}button{background:#147a45;color:#fff;border:0}.secondary{background:#fff;color:#147a45;border:1px solid #147a45}.hidden{display:none}</style></head><body><h1>Choose a Wi-Fi network</h1><p>Select a network, then enter only the credentials it requires.</p><form method=\"post\" action=\"/save\"><fieldset><legend>Available networks</legend>");

  const int16_t networkCount = WiFi.scanComplete();
  if (networkCount <= 0) {
    page += F("<p>No visible networks were found.</p>");
  } else {
    std::vector<int16_t> order;
    order.reserve(networkCount);
    for (int16_t index = 0; index < networkCount; ++index) order.push_back(index);
    for (size_t index = 0; index < order.size(); ++index) {
      size_t strongest = index;
      for (size_t candidate = index + 1; candidate < order.size(); ++candidate) {
        if (WiFi.RSSI(order[candidate]) > WiFi.RSSI(order[strongest])) strongest = candidate;
      }
      if (strongest != index) {
        const int16_t temporary = order[index];
        order[index] = order[strongest];
        order[strongest] = temporary;
      }
    }
    for (const int16_t index : order) {
      const String ssid = WiFi.SSID(index);
      if (ssid.isEmpty()) continue;
      const wifi_auth_mode_t authMode = WiFi.encryptionType(index);
      page += F("<label class=\"network\"><input type=\"radio\" name=\"ssid\" value=\"");
      page += htmlEscape(ssid);
      page += F("\" data-auth=\"");
      page += portalAuthType(authMode);
      page += F("\" data-bssid=\"");
      page += htmlEscape(WiFi.BSSIDstr(index));
      page += F("\" data-channel=\"");
      page += String(WiFi.channel(index));
      page += F("\" required><strong>");
      page += htmlEscape(ssid);
      page += F("</strong><span class=\"meta\">");
      page += authModeName(authMode);
      page += F(" · Signal ");
      page += String(WiFi.RSSI(index));
      page += F(" dBm · AP ");
      page += htmlEscape(WiFi.BSSIDstr(index));
      page += F("</span></label>");
    }
  }
  page += F("</fieldset><a href=\"/rescan\"><button class=\"secondary\" type=\"button\">Scan again</button></a><input id=\"auth\" name=\"auth\" type=\"hidden\" value=\"personal\"><p id=\"selection-help\">Choose a network above to continue.</p><div id=\"password-group\" class=\"hidden\"><label>Wi-Fi password<input id=\"password\" type=\"password\" name=\"password\" maxlength=\"63\"></label></div><div id=\"enterprise-fields\" class=\"hidden\"><label>Company username<input id=\"username\" name=\"username\" maxlength=\"63\"></label><label>Company password<input id=\"enterprise-password\" type=\"password\" name=\"password\" maxlength=\"63\"></label><label>Anonymous identity (usually leave blank)<input id=\"identity\" name=\"identity\" maxlength=\"63\"></label></div><button type=\"submit\">Save and connect</button></form><script>const auth=document.querySelector('#auth'),help=document.querySelector('#selection-help'),personal=document.querySelector('#password-group'),enterprise=document.querySelector('#enterprise-fields'),password=document.querySelector('#password'),enterprisePassword=document.querySelector('#enterprise-password'),username=document.querySelector('#username'),identity=document.querySelector('#identity');function update(type){auth.value=type;personal.classList.toggle('hidden',type!=='personal');enterprise.classList.toggle('hidden',type!=='enterprise');password.disabled=type!=='personal';enterprisePassword.disabled=type!=='enterprise';username.disabled=type!=='enterprise';identity.disabled=type!=='enterprise';password.required=type==='personal';enterprisePassword.required=type==='enterprise';username.required=type==='enterprise';help.textContent=type==='open'?'This network does not need a password.':type==='enterprise'?'This company network needs your company username and password.':'This network needs its Wi-Fi password.'}update('open');document.querySelectorAll('input[name=ssid]').forEach(n=>n.onchange=()=>update(n.dataset.auth));</script></body></html>");
  page.replace(F("</form>"), F("<input id=\"bssid\" name=\"bssid\" type=\"hidden\"><input id=\"channel\" name=\"channel\" type=\"hidden\" value=\"0\"></form>"));
  page.replace(F("</script>"), F("document.querySelectorAll('input[name=ssid]').forEach(n=>n.onchange=()=>{update(n.dataset.auth);document.querySelector('#bssid').value=n.dataset.bssid;document.querySelector('#channel').value=n.dataset.channel});</script>"));
  page.replace(F("<input id=\"auth\" name=\"auth\" type=\"hidden\" value=\"personal\">"), F("<input id=\"auth\" name=\"auth\" type=\"hidden\" value=\"personal\"><fieldset><legend>AuraBrain Runtime server</legend><label>Server address or hostname<input id=\"runtime-host\" name=\"runtime_host\" maxlength=\"253\" placeholder=\"192.168.1.100\"></label><label>Server port<input id=\"runtime-port\" name=\"runtime_port\" type=\"number\" min=\"1\" max=\"65535\" value=\"49000\"></label><p class=\"meta\">Optional. This address is saved for this Wi-Fi network. If it is blank or cannot connect three times, the device tries mDNS discovery.</p></fieldset>"));
  return page;
}

void NetworkProvisioner::handlePortalRoot() {
  server_.send(200, "text/html; charset=utf-8", buildPortalPage());
}

void NetworkProvisioner::handlePortalRescan() {
  WiFi.scanDelete();
  Serial.println("AuraCore: portal is scanning nearby Wi-Fi networks.");
  const int16_t networkCount = WiFi.scanNetworks(false, true);
  Serial.printf("AuraCore: portal rescan found %d Wi-Fi network(s).\n", networkCount);
  server_.sendHeader("Location", "/");
  server_.send(303, "text/plain", "");
}

void NetworkProvisioner::handlePortalSave() {
  const String ssid = server_.arg("ssid");
  const String password = server_.arg("password");
  const String auth = server_.arg("auth");
  const String username = server_.arg("username");
  const String identity = server_.arg("identity");
  const String bssid = server_.arg("bssid");
  const String channel = server_.arg("channel");
  const String runtimeHost = server_.arg("runtime_host");
  const String runtimePort = server_.arg("runtime_port");
  if (ssid.isEmpty()) {
    server_.send(400, "text/plain; charset=utf-8", "Choose a Wi-Fi network.");
    return;
  }
  if (auth != "open" && auth != "personal" && auth != "enterprise") {
    server_.send(400, "text/plain; charset=utf-8", "Invalid connection type.");
    return;
  }
  if ((auth == "personal" || auth == "enterprise") && password.isEmpty()) {
    server_.send(400, "text/plain; charset=utf-8", "A Wi-Fi password is required.");
    return;
  }
  if (auth == "enterprise" && username.isEmpty()) {
    server_.send(400, "text/plain; charset=utf-8", "An enterprise username is required.");
    return;
  }
  const long requestedRuntimePort = runtimePort.toInt();
  if (requestedRuntimePort < 0 || requestedRuntimePort > 65535) {
    server_.send(400, "text/plain; charset=utf-8", "Invalid AuraBrain Runtime port.");
    return;
  }
  const uint16_t savedRuntimePort = requestedRuntimePort > 0 ? static_cast<uint16_t>(requestedRuntimePort) : 49000;
  uint8_t selectedBssid[6] = {};
  const bool hasSelectedBssid = parseBssid(bssid, selectedBssid);
  const long requestedChannel = channel.toInt();
  const uint8_t selectedChannel = requestedChannel > 0 && requestedChannel <= 14 ? static_cast<uint8_t>(requestedChannel) : 0;
  const String savedBssid = hasSelectedBssid ? bssid : "";
  const bool saved = saveProfile(ssid, auth, password, username, identity, runtimeHost, savedRuntimePort, savedBssid, selectedChannel);
  if (!saved) {
    server_.send(500, "text/plain; charset=utf-8", "Could not save network settings.");
    return;
  }
  preferredBssidAvailable_ = hasSelectedBssid;
  if (preferredBssidAvailable_) memcpy(preferredBssid_, selectedBssid, sizeof(preferredBssid_));
  preferredChannel_ = selectedChannel;
  bssidFallbackAttempted_ = !preferredBssidAvailable_;
  Serial.printf("AuraCore: saved Wi-Fi profile for \"%s\" using %s; AuraBrain Runtime=%s:%u.\n", ssid.c_str(), connectionAuthName(auth), runtimeHost.isEmpty() ? "<mDNS>" : runtimeHost.c_str(), savedRuntimePort);
  server_.send(200, "text/html; charset=utf-8", "<p>Saved. The device is connecting now.</p>");
  connectSavedNetwork();
}

void NetworkProvisioner::handleWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (!activeInstance_) return;

  switch (event) {
    case ARDUINO_EVENT_WIFI_AP_START:
      Serial.println("AuraCore: setup hotspot radio started.");
      break;
    case ARDUINO_EVENT_WIFI_AP_STOP:
      Serial.println("AuraCore: setup hotspot radio stopped.");
      break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      Serial.println("AuraCore: a phone or computer joined the setup hotspot.");
      break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
      Serial.println("AuraCore: a phone or computer left the setup hotspot.");
      break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      Serial.printf("AuraCore: associated with BSSID %s at %d dBm; waiting for an IP address.\n", WiFi.BSSIDstr().c_str(), WiFi.RSSI());
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      Serial.printf("AuraCore: DHCP assigned IP %s.\n", WiFi.localIP().toString().c_str());
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      if (activeInstance_->state_ == NetworkState::Connecting) {
        const wifi_err_reason_t reason = static_cast<wifi_err_reason_t>(info.wifi_sta_disconnected.reason);
        Serial.printf("AuraCore: connection to selected Wi-Fi failed: %s (code %d).\n", WiFi.disconnectReasonName(reason), info.wifi_sta_disconnected.reason);
      }
      break;
    default:
      break;
  }
}

void NetworkProvisioner::setState(NetworkState state) {
  state_ = state;
}

}  // namespace aura