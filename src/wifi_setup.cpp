#include "wifi_setup.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "home_wifi.h"

static const char *AP_SSID = "OSSM-Remote";
// Closes by itself, so the setup network is not left open
static const unsigned long SETUP_TIMEOUT_MS = 5 * 60 * 1000;
static const unsigned long STOP_DELAY_MS = 3000;
static const uint8_t DIRECT_CHANNEL = 1;

static WebServer server(80);
static DNSServer dns;
static bool active = false;
static bool saved = false;
static unsigned long startedAt = 0;
static unsigned long stopAt = 0;
static char apPassword[9] = "";
static char joinQr[64] = "";
static String networkOptions;
// Applied when the setup network closes: applying it may change the channel,
// which would cut the phone off before it got the page
static String pendingSsid;
static String pendingPassword;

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

static const char *PAGE_START = R"(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>OSSM Remote WiFi</title>
<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:24px auto;padding:0 16px;background:#16141a;color:#eee}
h1{font-size:20px}label{display:block;margin:14px 0 4px}input{width:100%;box-sizing:border-box;padding:10px;font-size:16px;border-radius:8px;border:1px solid #555;background:#222;color:#eee}
button{margin-top:18px;width:100%;padding:12px;font-size:16px;border:0;border-radius:8px;background:#8b45d9;color:#fff}
p{color:#aaa;font-size:14px}</style></head><body>)";

static void sendPage(const String &body) {
  server.send(200, "text/html; charset=utf-8", String(PAGE_START) + body + "</body></html>");
}

static void handleRoot() {
  String body = "<h1>OSSM Remote: home WiFi</h1>"
                "<p>The remote and the OSSM join this network, so the live viewer is available on it.</p>"
                "<form method=\"post\" action=\"/save\">"
                "<label for=\"ssid\">Network</label>"
                "<input id=\"ssid\" name=\"ssid\" list=\"networks\" maxlength=\"32\" required autocomplete=\"off\" value=\"" +
                htmlEscape(homeWifiSsid()) + "\">"
                "<datalist id=\"networks\">" + networkOptions + "</datalist>"
                "<label for=\"password\">Password</label>"
                "<input id=\"password\" name=\"password\" type=\"password\" maxlength=\"64\" autocomplete=\"off\">"
                "<button>Save</button></form>"
                "<p>Leave the password empty for an open network.</p>";
  sendPage(body);
}

static void handleSave() {
  String ssid = server.arg("ssid");
  String password = server.arg("password");
  ssid.trim();
  if (ssid.length() == 0 || ssid.length() > 32 || password.length() > 64 ||
      (password.length() > 0 && password.length() < 8)) {
    sendPage("<h1>Not saved</h1><p>The network name must be 1-32 characters and the password empty "
             "or 8-64 characters.</p><p><a href=\"/\" style=\"color:#c9a0ff\">Back</a></p>");
    return;
  }
  sendPage("<h1>Saved</h1><p>The remote now uses <b>" + htmlEscape(ssid) +
           "</b>. This setup network closes. Tick WiFi in the remote's settings to use it.</p>");
  pendingSsid = ssid;
  pendingPassword = password;
  // Give the page time to reach the phone
  stopAt = millis() + STOP_DELAY_MS;
}

// Phones check these addresses to detect a captive portal
static void handleNotFound() {
  server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

void wifiSetupStart() {
  if (active) return;
  // A random password, so only someone who sees the remote's screen can join
  snprintf(apPassword, sizeof(apPassword), "%08lu", (unsigned long)(esp_random() % 100000000UL));
  snprintf(joinQr, sizeof(joinQr), "WIFI:T:WPA;S:%s;P:%s;;", AP_SSID, apPassword);

  // Keep the channel ESP-NOW is on, so the OSSM stays reachable
  uint8_t channel = WiFi.status() == WL_CONNECTED ? WiFi.channel() : DIRECT_CHANNEL;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, apPassword, channel);
  dns.start(53, "*", WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.onNotFound(handleNotFound);
  server.begin();

  networkOptions = "";
  WiFi.scanNetworks(true);  // asynchronous, collected in wifiSetupUpdate()

  active = true;
  saved = false;
  pendingSsid = "";
  stopAt = 0;
  startedAt = millis();
  Serial.printf("WiFi setup: join '%s' (password %s), open http://%s/\n", AP_SSID, apPassword,
                WiFi.softAPIP().toString().c_str());
}

void wifiSetupStop() {
  if (!active) return;
  server.stop();
  dns.stop();
  WiFi.scanDelete();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  if (WiFi.status() != WL_CONNECTED) {
    esp_wifi_set_channel(DIRECT_CHANNEL, WIFI_SECOND_CHAN_NONE);
  }
  active = false;
  Serial.println("WiFi setup: closed");
  if (pendingSsid.length() > 0) {
    homeWifiSetCredentials(pendingSsid.c_str(), pendingPassword.c_str());
    pendingSsid = "";
    pendingPassword = "";
    saved = true;
  }
}

bool wifiSetupActive() { return active; }

bool wifiSetupTakeSaved() {
  bool value = saved;
  saved = false;
  return value;
}

const char *wifiSetupJoinQr() { return joinQr; }
const char *wifiSetupApSsid() { return AP_SSID; }
const char *wifiSetupApPassword() { return apPassword; }

void wifiSetupUpdate() {
  if (!active) return;
  dns.processNextRequest();
  server.handleClient();

  int found = WiFi.scanComplete();
  if (found >= 0) {
    networkOptions = "";
    for (int i = 0; i < found; i++) {
      networkOptions += "<option value=\"" + htmlEscape(WiFi.SSID(i)) + "\">";
    }
    WiFi.scanDelete();
  }

  if ((stopAt != 0 && millis() > stopAt) || millis() - startedAt > SETUP_TIMEOUT_MS) {
    wifiSetupStop();
  }
}
