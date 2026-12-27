#include "pairing.h"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>

#include "espnow_link.h"
#include "home_wifi.h"
#include "ossm_link.h"
#include "ost_link.h"
#include "ost_state.h"

static const unsigned long OPEN_TIMEOUT_MS = 10 * 60 * 1000;
static const int MAX_WRONG_CODES = 5;

static WebServer server(80);
static bool open_ = false;
static bool routes = false;
static unsigned long openedAt = 0;
static int wrongCodes = 0;
static char code[7] = "";
static char result[128] = "";

static const char PAGE[] = R"(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>OSSM Remote</title>
<style>body{font-family:system-ui,sans-serif;max-width:460px;margin:24px auto;padding:0 16px;background:#16141a;color:#eee}
h1{font-size:20px}label{display:block;margin:14px 0 4px}input,textarea{width:100%;box-sizing:border-box;padding:10px;font-size:16px;border-radius:8px;border:1px solid #555;background:#222;color:#eee}
button{margin-top:18px;width:100%;padding:12px;font-size:16px;border:0;border-radius:8px;background:#8b45d9;color:#fff}button:disabled{opacity:.5}
p,li{color:#aaa;font-size:14px;line-height:1.5}b{color:#eee}#s{color:#eee;font-size:16px}</style></head><body>
<h1>Connect the OSSM Remote</h1>
<form id="f"><label for="c">Code on the remote's screen</label>
<input id="c" inputmode="numeric" pattern="[0-9]{6}" maxlength="6" required autocomplete="off">
<label for="l">Link</label><textarea id="l" rows="4" required autocomplete="off" spellcheck="false"></textarea>
<button id="g">Connect</button></form><p id="s" role="status"></p>
<p>Paste one of these links. Do both to use everything:</p><ul>
<li><b>Streaming (OST)</b>: in OST's settings, under <b>Phone or tablet</b>, turn on access, choose <b>Show QR code</b> and then <b>Copy link</b>.</li>
<li><b>Torque (OSSM)</b>: the viewer link, <code>http://ossm.local/#key=...&amp;code=...</code>, or only <code>key=...&amp;code=...</code> with the access key and the control code.</li></ul>
<script>f.onsubmit=async e=>{e.preventDefault();g.disabled=true;s.textContent="Connecting...";
try{const r=await fetch("/connect",{method:"POST",headers:{"X-Pair-Code":c.value,"Content-Type":"text/plain"},body:l.value});
s.textContent=await r.text();if(r.ok)l.value=""}catch{s.textContent="The remote did not answer. Is its screen still open?"}g.disabled=false}</script></body></html>)";

static bool codeMatches(const String &given) {
  if (given.length() != 6 || code[0] == '\0') return false;
  uint8_t diff = 0;
  for (int i = 0; i < 6; i++) diff |= given[i] ^ code[i];
  return diff == 0;
}

static void answer(int status, const char *text) {
  strlcpy(result, text, sizeof(result));
  server.send(status, "text/plain; charset=utf-8", text);
}

const char *pairingConnect(const char *link, bool *connected) {
  OstLink ost;
  OssmAccess ossm;
  *connected = false;
  if (ostParseLink(link, &ost)) {
    const char *error = ostPair(ost);
    *connected = error == nullptr;
    return error ? error : "Connected to OST";
  }
  if (ossmParseLink(link, &ossm)) {
    *connected = ossmLinkSetAccess(ossm.host, ossm.key, ossm.code);
    return *connected ? "The OSSM's key is saved" : "The remote is searching for the OSSM. Try again in a minute";
  }
  return "This is not a link of OST or of the OSSM's viewer";
}

static void handleConnect() {
  if (!codeMatches(server.header("X-Pair-Code"))) {
    wrongCodes++;
    answer(403, "Wrong code");
    return;
  }
  // Pairing holds up the knobs for a few seconds
  if (espNowLinkRunning(millis())) {
    answer(409, "Stop the OSSM first");
    return;
  }
  const String link = server.arg("plain");
  bool connected;
  const char *text = pairingConnect(link.c_str(), &connected);
  answer(connected ? 200 : 409, text);
}

bool pairingOpen() {
  if (open_) return true;
  if (!homeWifiInUse() || WiFi.status() != WL_CONNECTED) return false;
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000UL));
  wrongCodes = 0;
  result[0] = '\0';
  if (!routes) {
    routes = true;
    server.on("/", HTTP_GET, []() { server.send(200, "text/html; charset=utf-8", PAGE); });
    server.on("/connect", HTTP_POST, handleConnect);
    server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
    const char *headers[] = {"X-Pair-Code"};
    server.collectHeaders(headers, 1);
  }
  server.begin();
  open_ = true;
  openedAt = millis();
  return true;
}

void pairingClose() {
  if (!open_) return;
  server.stop();
  open_ = false;
  code[0] = '\0';
}

bool pairingIsOpen() { return open_; }
const char *pairingCode() { return code; }
const char *pairingResult() { return result; }

void pairingLoop() {
  if (!open_) return;
  server.handleClient();
  if (wrongCodes >= MAX_WRONG_CODES || millis() - openedAt > OPEN_TIMEOUT_MS) pairingClose();
}
