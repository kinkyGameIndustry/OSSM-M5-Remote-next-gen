// The device link as on the remote: receiving in one thread (the WiFi task),
// the timer in another, the UI in a third. Built with ThreadSanitizer, which
// fails on a data race. Every status has the same number in all its settings,
// so a mixed one shows.

#include <atomic>
#include <stdio.h>
#include <string.h>
#include <thread>

#include "espnow_link.h"

static const uint8_t MAC[6] = {1, 2, 3, 4, 5, 6};
static std::atomic<uint32_t> nonce{0};
static std::atomic<uint32_t> now{1000};
static std::atomic<uint32_t> counter{0};
static std::atomic<int> outOfOrder{0};

static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

static bool send(const uint8_t *, const uint8_t *data, size_t len) {
  if (len == DEVICE_HELLO_SIZE) nonce = get32(data + 8);
  if (len == DEVICE_COMMAND_SIZE && get32(data + 8) != 0) {
    uint32_t c = get32(data + 12);
    if (c <= counter.exchange(c)) outOfOrder++;
  }
  return true;
}
static bool replacePeer(const uint8_t *, const uint8_t *) { return true; }
static uint32_t random32() { return 7; }

static void put(uint8_t *b, uint32_t v, int size) {
  for (int i = 0; i < size; i++) b[i] = (uint8_t)(v >> (8 * i));
}

int main() {
  espNowLinkBegin(EspNowRadio{send, replacePeer, random32});
  struct_message heartbeat = m5CommandPacket(CMD_PATTERN_ENGINE, 1, M5_ID);
  std::atomic<bool> done{false};
  int mixed = 0, seen = 0, sent = 0;

  std::thread wifi([&] {
    for (uint32_t i = 1; i <= 20000; i++) {
      now++;
      if (i % 100 == 1) espNowLinkReceive(MAC, (const uint8_t *)&heartbeat, sizeof(heartbeat), now);
      uint8_t b[DEVICE_STATUS_SIZE] = {'O', 'S', 'S', 'M', 1, 3};
      b[14] = 3;
      put(b + 20, nonce, 4);
      put(b + 24, 9, 4);
      put(b + 28, i, 4);
      for (int at = 44; at < 54; at += 2) put(b + at, i, 2);
      espNowLinkReceive(MAC, b, sizeof(b), now);
      if (i % 64 == 0) std::this_thread::yield();
    }
    done = true;
  });
  std::thread timer([&] {
    while (!done) {
      espNowLinkTick(now);
      espNowLinkHeartbeat();
    }
  });
  int i = 0;
  while (!done) {
    uint32_t t = now;
    EspNowDevice d = espNowLinkDevice(t);
    espNowLinkTakeConnected(t);
    if (!d.known) continue;
    seen++;
    if (d.status.speed != d.status.depth || d.status.speed != d.status.maxSpeed) mixed++;
    if (espNowLinkCommand(CMD_SPEED, 1, d.generation, t) != 0) sent++;
    if (++i % 50 == 0) espNowLinkStop(t);
  }
  wifi.join();
  timer.join();
  printf("threads: %d statuses read, %d mixed; %d commands sent, %d out of order\n", seen, mixed, sent, (int)outOfOrder);
  return mixed == 0 && outOfOrder == 0 && seen > 0 && sent > 0 ? 0 : 1;
}
