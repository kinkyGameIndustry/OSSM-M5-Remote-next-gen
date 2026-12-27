#include "wifi_setup.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include <vector>

#include "espnow_link.h"
#include "home_wifi.h"

static const char *AP_SSID = "OSSM-Remote";
// Closes by itself, so the setup network is not left open
static const unsigned long SETUP_TIMEOUT_MS = 5 * 60 * 1000;
static const unsigned long STOP_DELAY_MS = 3000;
static const size_t MAX_NETWORKS = 24;

static WebServer server(80);
static DNSServer dns;
static bool active = false;
static unsigned long startedAt = 0;
static unsigned long stopAt = 0;
static char apPassword[9] = "";
static char joinQr[64] = "";

struct Found {
  String ssid;
  int rssi;
  bool open;
};
static std::vector<Found> networks;  // the strongest first
static bool scanning = false;

// Handed over when the setup network closed: trying it moves the radio, which
// would cut the phone off before it got the page
static char chosenSsid[33] = "";
static char chosenPassword[65] = "";
static bool chosen = false;
static String lastSsid;  // for another attempt

static String htmlEscape(const String &value) {
  String out;
  for (char c : value) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c;
    }
  }
  return out;
}

static const char *PAGE_START = R"(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>OSSM Remote WiFi</title>
<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:24px auto;padding:0 16px;background:#16141a;color:#eee}
h1{font-size:22px}label{display:block;margin:16px 0 6px}
select,input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:12px;font-size:16px;border-radius:8px;border:1px solid #555;background:#222;color:#eee}
.show{display:flex;align-items:center;gap:8px;font-size:15px}.show input{width:20px;height:20px;margin:0}
button{margin-top:18px;width:100%;padding:14px;font-size:17px;border:0;border-radius:8px;background:#8b45d9;color:#fff}
button.second{background:#33303a;margin-top:12px;font-size:15px;padding:11px}
p{color:#bbb;font-size:15px;line-height:1.4}.next{background:#25202e;border-radius:8px;padding:12px}[hidden]{display:none}</style>)";

static void sendPage(const String &body, const char *head = "") {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", String(PAGE_START) + head + "</head><body>" + body + "</body></html>");
}

static void startScan() {
  WiFi.scanDelete();
  scanning = WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING;
}

static void collectScan() {
  if (!scanning) return;
  int found = WiFi.scanComplete();
  if (found == WIFI_SCAN_RUNNING) return;
  scanning = false;
  if (found < 0) return;  // keeps the list it had
  networks.clear();
  for (int i = 0; i < found; i++) {
    // Sorted by strength: of a mesh only the strongest
    String ssid = WiFi.SSID(i);
    bool listed = ssid.length() == 0;
    for (const Found &network : networks) listed = listed || network.ssid == ssid;
    if (!listed && networks.size() < MAX_NETWORKS) networks.push_back({ssid, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
  }
  WiFi.scanDelete();
}

static void sendForm(const char *error = "", const String &ssid = lastSsid.length() ? lastSsid : String(homeWifiSsid())) {
  if (networks.empty() && scanning) {
    sendPage("<h1>Looking for networks...</h1><p>This takes a few seconds.</p>", "<meta http-equiv=\"refresh\" content=\"2\">");
    return;
  }
  String options;
  bool listed = false;
  for (const Found &network : networks) {
    // The first one is the strongest: most likely the right one
    const bool selected = network.ssid == ssid;
    listed = listed || selected;
    const char *signal = network.rssi >= -60 ? "strong" : network.rssi >= -75 ? "good" : "weak";
    options += "<option value=\"" + htmlEscape(network.ssid) + "\"" + (selected ? " selected" : "") + ">" + htmlEscape(network.ssid) + " (" +
               signal + (network.open ? ", open" : "") + ")</option>";
  }
  const bool other = networks.empty() || (ssid.length() > 0 && !listed);
  options += String("<option value=\"\"") + (other ? " selected" : "") + ">Another network...</option>";
  String body = "<h1>Connect to your WiFi</h1>";
  if (error[0]) body += String("<p class=\"next\" role=\"alert\"><b>") + error + "</b></p>";
  body += "<p>The remote and the OSSM both use this network. They need 2.4 GHz.</p>"
          "<form method=\"post\" action=\"/save\">"
          "<label for=\"ssid\">Network</label><select id=\"ssid\" name=\"ssid\">" + options + "</select>"
          "<div id=\"otherbox\"" + (other ? "" : " hidden") + "><label for=\"other\">Name of the network</label>"
          "<input id=\"other\" name=\"other\" type=\"text\" maxlength=\"32\" autocomplete=\"off\" autocapitalize=\"none\" spellcheck=\"false\" value=\"" +
          (other ? htmlEscape(ssid) : String()) + "\"></div>"
          "<label for=\"password\">Password</label>"
          "<input id=\"password\" name=\"password\" type=\"password\" maxlength=\"64\" autocomplete=\"off\" autocapitalize=\"none\" spellcheck=\"false\">"
          "<label class=\"show\"><input id=\"show\" type=\"checkbox\">Show password</label>"
          "<p class=\"next\">After Connect this setup network closes, and your phone goes back to its own WiFi. "
          "<b>Follow the progress on the remote.</b></p>"
          "<button>Connect</button></form>"
          "<form method=\"post\" action=\"/scan\"><button class=\"second\">Search again</button></form>"
          "<script>const $=i=>document.getElementById(i);"
          "$('ssid').onchange=()=>{$('otherbox').hidden=$('ssid').value!==''};"
          "$('show').onchange=()=>{$('password').type=$('show').checked?'text':'password'}</script>";
  sendPage(body);
}

static void handleSave() {
  if (stopAt != 0) return sendPage("<h1>Look at the remote</h1><p>It goes on by itself.</p>");
  String ssid = server.arg("ssid");
  if (ssid.length() == 0) {
    ssid = server.arg("other");
    ssid.trim();
  }
  String password = server.arg("password");
  if (ssid.length() == 0 || ssid.length() > 32) return sendForm("Choose a network, or enter its name.", ssid);
  if (password.length() > 64 || (password.length() > 0 && password.length() < 8)) {
    return sendForm("A WiFi password has at least 8 characters. Leave it empty for an open network.", ssid);
  }
  for (const Found &network : networks) {
    if (network.ssid == ssid && !network.open && password.length() == 0) return sendForm("This network needs its password.", ssid);
  }
  sendPage("<h1>Look at the remote</h1><p>It now tries <b>" + htmlEscape(ssid) +
           "</b> and sets up the OSSM. This setup network closes; you can close this page.</p>");
  lastSsid = ssid;
  strlcpy(chosenSsid, ssid.c_str(), sizeof(chosenSsid));
  strlcpy(chosenPassword, password.c_str(), sizeof(chosenPassword));
  // Give the page time to reach the phone
  stopAt = (millis() + STOP_DELAY_MS) | 1;
}

static void redirect() {
  server.sendHeader("Location", WIFI_SETUP_ADDRESS "/", true);
  server.send(302, "text/plain", "");
}

void wifiSetupStart() {
  if (active) return;
  // A random password, so only someone who sees the remote's screen can join.
  // The same until the remote restarts: after a mistake the phone still knows it.
  if (!apPassword[0]) snprintf(apPassword, sizeof(apPassword), "%08lu", (unsigned long)(esp_random() % 100000000UL));
  snprintf(joinQr, sizeof(joinQr), "WIFI:T:WPA;S:%s;P:%s;;", AP_SSID, apPassword);

  // Keep the channel ESP-NOW is on, so the OSSM stays reachable. While it is
  // looked for that can be any: then one that every phone sees.
  const int channel = espNowLinkConnected(millis()) ? homeWifiChannel() : 1;
  homeWifiPark();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, apPassword, channel);
  dns.start(53, "*", WiFi.softAPIP());

  static bool routed = false;
  if (!routed) {
    routed = true;
    server.on("/", HTTP_GET, []() { sendForm(); });
    server.on("/save", HTTP_POST, handleSave);
    server.on("/scan", HTTP_POST, []() {
      networks.clear();
      if (!scanning) startScan();
      redirect();
    });
    // Phones check addresses of their own to detect a captive portal
    server.onNotFound(redirect);
  }
  server.begin();

  networks.clear();
  startScan();

  active = true;
  chosen = false;
  chosenSsid[0] = '\0';
  stopAt = 0;
  startedAt = millis();
  Serial.printf("WiFi setup: '%s' on channel %d, page at " WIFI_SETUP_ADDRESS "/\n", AP_SSID, channel);
}

void wifiSetupStop() {
  if (!active) return;
  server.stop();
  dns.stop();
  WiFi.scanDelete();
  networks.clear();
  scanning = false;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  active = false;
  // Closed before the page reached the phone: the choice was made
  chosen = chosenSsid[0] != '\0';
  Serial.println("WiFi setup: closed");
  homeWifiRelease();
}

bool wifiSetupActive() { return active; }

bool wifiSetupTake(char ssid[33], char password[65]) {
  if (!chosen) return false;
  chosen = false;
  strlcpy(ssid, chosenSsid, sizeof(chosenSsid));
  strlcpy(password, chosenPassword, sizeof(chosenPassword));
  memset(chosenPassword, 0, sizeof(chosenPassword));
  chosenSsid[0] = '\0';
  return true;
}

const char *wifiSetupJoinQr() { return joinQr; }
const char *wifiSetupApSsid() { return AP_SSID; }
const char *wifiSetupApPassword() { return apPassword; }

void wifiSetupUpdate() {
  if (!active) return;
  dns.processNextRequest();
  server.handleClient();
  collectScan();

  if ((stopAt != 0 && (long)(millis() - stopAt) >= 0) || millis() - startedAt > SETUP_TIMEOUT_MS) {
    wifiSetupStop();
  }
}
