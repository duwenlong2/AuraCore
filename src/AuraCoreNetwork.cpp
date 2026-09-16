#include "AuraCoreNetwork.h"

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
  : server_(80), state_(NetworkState::Idle), started_(false), portalRunning_(false), routesConfigured_(false), eventsConfigured_(false), preferencesOpen_(false), bssidFallbackAttempted_(false), connectStartedAt_(0) {}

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

  if (preferences_.getString(kSsidKey, "").isEmpty()) {
    Serial.println("AuraCore: no saved Wi-Fi network; starting setup portal.");
    return startPortal();
  }
  Serial.println("AuraCore: saved Wi-Fi network found; attempting connection.");
  bssidFallbackAttempted_ = true;
  connectSavedNetwork(true);
  return true;
}

void NetworkProvisioner::loop() {
  if (!started_) return;
  if (portalRunning_) {
    dnsServer_.processNextRequest();
    server_.handleClient();
  }

  if (state_ == NetworkState::Connecting && WiFi.status() == WL_CONNECTED) {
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
    if (!bssidFallbackAttempted_ && preferences_.getString(kBssidKey, "").length() > 0) {
      bssidFallbackAttempted_ = true;
      Serial.println("AuraCore: selected AP did not associate; retrying with automatic AP selection for this SSID.");
      connectSavedNetwork(true);
      return;
    }
    Serial.printf("AuraCore: connection timed out after %lu ms; returning to setup portal.\n", static_cast<unsigned long>(config_.connectTimeoutMs));
    startPortal();
  }
}

NetworkState NetworkProvisioner::state() const { return state_; }
bool NetworkProvisioner::isConnected() const { return state_ == NetworkState::Connected; }
bool NetworkProvisioner::isProvisioned() { return preferencesOpen_ && !preferences_.getString(kSsidKey, "").isEmpty(); }
IPAddress NetworkProvisioner::localIp() const { return isConnected() ? WiFi.localIP() : IPAddress(); }
IPAddress NetworkProvisioner::portalIp() const { return portalRunning_ ? WiFi.softAPIP() : IPAddress(); }
String NetworkProvisioner::portalSsid() const { return config_.portalSsid ? config_.portalSsid : ""; }
String NetworkProvisioner::runtimeHost() { return preferencesOpen_ ? preferences_.getString(kRuntimeHostKey, "") : ""; }
uint16_t NetworkProvisioner::runtimePort() { return preferencesOpen_ ? preferences_.getUShort(kRuntimePortKey, 49000) : 49000; }

bool NetworkProvisioner::resetCredentials() {
  if (!preferencesOpen_ && !preferences_.begin(kPreferencesNamespace, false)) return false;
  preferencesOpen_ = true;
  bool cleared = true;
  const char* keys[] = {kSsidKey, kPasswordKey, kAuthKey, kUsernameKey, kIdentityKey, kBssidKey, kChannelKey, kRuntimeHostKey, kRuntimePortKey};
  for (const char* key : keys) {
    if (preferences_.isKey(key) && !preferences_.remove(key)) cleared = false;
  }
  return cleared;
}

bool NetworkProvisioner::resetAndStartProvisioning() {
  if (!started_ || !resetCredentials()) return false;
  Serial.println("AuraCore: saved Wi-Fi settings cleared; restarting into setup portal.");
  delay(100);
  ESP.restart();
  return true;
}

void NetworkProvisioner::connectSavedNetwork(bool ignoreSavedBssid) {
  if (!ignoreSavedBssid) bssidFallbackAttempted_ = false;
  const String ssid = preferences_.getString(kSsidKey, "");
  const String password = preferences_.getString(kPasswordKey, "");
  const String auth = preferences_.getString(kAuthKey, "personal");
  const String selectedBssid = preferences_.getString(kBssidKey, "");
  const int32_t selectedChannel = preferences_.getInt(kChannelKey, 0);
  uint8_t bssid[6] = {};
  const bool hasBssid = parseBssid(selectedBssid, bssid);
  const uint8_t* bssidPtr = hasBssid && !ignoreSavedBssid ? bssid : nullptr;
  const int32_t channel = bssidPtr ? selectedChannel : 0;
  Serial.printf("AuraCore: connecting to \"%s\" using %s (BSSID %s, channel %ld).\n", ssid.c_str(), connectionAuthName(auth), bssidPtr ? selectedBssid.c_str() : "automatic", static_cast<long>(channel));

  WiFi.disconnect(false, false, 1000);
  WiFi.softAPdisconnect(false);
  dnsServer_.stop();
  server_.stop();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  if (auth == "open") {
    WiFi.begin(ssid.c_str(), nullptr, channel, bssidPtr);
  } else if (auth == "enterprise") {
#if CONFIG_ESP_WIFI_ENTERPRISE_SUPPORT
    const String username = preferences_.getString(kUsernameKey, "");
    const String identity = preferences_.getString(kIdentityKey, "");
    const String effectiveIdentity = identity.isEmpty() ? username : identity;
    WiFi.begin(ssid.c_str(), WPA2_AUTH_PEAP, effectiveIdentity.c_str(), username.c_str(), password.c_str(), nullptr, nullptr, nullptr, -1, channel, bssidPtr);
#else
    Serial.println("AuraCore: WPA2-Enterprise is not enabled by this ESP32 core.");
    startPortal();
    return;
#endif
  } else {
    WiFi.begin(ssid.c_str(), password.c_str(), channel, bssidPtr);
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
  if (!WiFi.softAP(config_.portalSsid, config_.portalPassword, kPortalChannel)) {
    setState(NetworkState::Error);
    Serial.println("AuraCore: could not start the setup hotspot.");
    return false;
  }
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
  Serial.println("AuraCore: setup hotspot is ready; Wi-Fi scanning will start after the portal is opened.");
  Serial.printf("AuraCore: join %s and open http://%s\n", config_.portalSsid, WiFi.softAPIP().toString().c_str());
  return true;
}

String NetworkProvisioner::buildPortalPage() {
  String page = F("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Network setup</title><style>body{max-width:480px;margin:32px auto;padding:0 20px;font:16px sans-serif;color:#18221a}fieldset{border:0;padding:0;margin:16px 0}.network{display:block;padding:12px;border:1px solid #cdd8d0;margin:8px 0}.meta{display:block;font-size:13px;color:#536158;margin-top:4px}input,select,button{width:100%;box-sizing:border-box;margin:8px 0;padding:12px;font:inherit}input[type=radio]{width:auto;margin-right:8px}button{background:#147a45;color:#fff;border:0}.secondary{background:#fff;color:#147a45;border:1px solid #147a45}.hidden{display:none}</style></head><body><h1>Choose a Wi-Fi network</h1><p>Select a network, then enter only the credentials it requires.</p><form method=\"post\" action=\"/save\"><fieldset><legend>Available networks</legend>");

  const int16_t networkCount = WiFi.scanComplete();
  if (networkCount == WIFI_SCAN_RUNNING) {
    page += F("<p>Scanning for nearby Wi-Fi networks...</p><meta http-equiv=\"refresh\" content=\"2\">");
  } else if (networkCount <= 0) {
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
  page.replace(F("<input id=\"auth\" name=\"auth\" type=\"hidden\" value=\"personal\">"), F("<input id=\"auth\" name=\"auth\" type=\"hidden\" value=\"personal\"><fieldset><legend>AuraBrain Runtime server</legend><label>Server address or hostname<input id=\"runtime-host\" name=\"runtime_host\" maxlength=\"253\" placeholder=\"10.119.157.129\"></label><label>Server port<input id=\"runtime-port\" name=\"runtime_port\" type=\"number\" min=\"1\" max=\"65535\" value=\"49000\"></label><p class=\"meta\">Optional. mDNS discovery will be used when this is blank or unavailable.</p></fieldset>"));
  return page;
}

void NetworkProvisioner::handlePortalRoot() {
  if (WiFi.scanComplete() == WIFI_SCAN_FAILED) {
    WiFi.scanDelete();
    WiFi.scanNetworks(true, true);
    Serial.println("AuraCore: portal Wi-Fi scan started after the setup page was opened.");
  }
  server_.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  server_.send(200, "text/html; charset=utf-8", buildPortalPage());
}

void NetworkProvisioner::handlePortalRescan() {
  WiFi.scanDelete();
  Serial.println("AuraCore: portal is scanning nearby Wi-Fi networks.");
  WiFi.scanNetworks(true, true);
  Serial.println("AuraCore: portal Wi-Fi scan is running in the background.");
  server_.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  server_.send(200, "text/html; charset=utf-8", buildPortalPage());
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
  bool saved = preferences_.putString(kSsidKey, ssid) == ssid.length() && preferences_.putString(kAuthKey, auth) == auth.length();
  saved = saved && preferences_.putString(kBssidKey, bssid) == bssid.length();
  saved = saved && preferences_.putInt(kChannelKey, channel.toInt()) == sizeof(int32_t);
  saved = saved && preferences_.putString(kRuntimeHostKey, runtimeHost) == runtimeHost.length();
  saved = saved && preferences_.putUShort(kRuntimePortKey, runtimePort.toInt() > 0 ? runtimePort.toInt() : 49000) == sizeof(uint16_t);
  preferences_.remove(kPasswordKey);
  preferences_.remove(kUsernameKey);
  preferences_.remove(kIdentityKey);
  if (!password.isEmpty()) saved = preferences_.putString(kPasswordKey, password) == password.length() && saved;
  if (!username.isEmpty()) saved = preferences_.putString(kUsernameKey, username) == username.length() && saved;
  if (!identity.isEmpty()) saved = preferences_.putString(kIdentityKey, identity) == identity.length() && saved;
  if (!saved) {
    server_.send(500, "text/plain; charset=utf-8", "Could not save network settings.");
    return;
  }
  Serial.printf("AuraCore: saved Wi-Fi settings for \"%s\" using %s.\n", ssid.c_str(), connectionAuthName(auth));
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