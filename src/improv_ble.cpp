#include "improv_ble.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <atomic>

// https://www.improv-wifi.com/ble/  Only the required WiFi command is advertised.
#define IMPROV_UUID(n) "00467768-6228-2272-4663-27747826800" #n

static std::atomic<ImprovState> phase{ImprovState::Idle};
static ImprovCredentials pending;
static ImprovPacket packet;
static std::atomic<uint8_t> rpcError{0};

ImprovState improvState() { return phase.load(); }
void improvStart() { phase = ImprovState::Starting; }
void improvCancel() {
  ImprovState current = phase.load();
  while (current != ImprovState::Done && current != ImprovState::Error && current != ImprovState::Saved &&
         !phase.compare_exchange_weak(current, ImprovState::Cancel)) {}
}
bool improvTake(ImprovCredentials &credentials) {
  if (phase != ImprovState::Received) return false;
  credentials = pending;
  pending = {};
  phase = ImprovState::Joining;
  return true;
}
void improvResult(bool connected) { phase = connected ? ImprovState::Saved : ImprovState::Failed; }

class Commands : public NimBLECharacteristicCallbacks, public NimBLEServerCallbacks {
  unsigned long last = 0;
 public:
  void onDisconnect(NimBLEServer *) override { packet.reset(); }
  void onWrite(NimBLECharacteristic *c, ble_gap_conn_desc *peer) override {
    if (phase != ImprovState::Ready || !peer->sec_state.encrypted) {
      rpcError = 4;
      return;
    }
    if (millis() - last > 5000) packet.reset();
    last = millis();
    auto data = c->getValue();
    auto result = packet.feed((const uint8_t *)data.data(), data.size(), pending);
    if (result == ImprovPacket::Complete) {
      ImprovState expected = ImprovState::Ready;
      phase.compare_exchange_strong(expected, ImprovState::Received);
    } else if (result != ImprovPacket::More) {
      rpcError = result == ImprovPacket::Unsupported ? 2 : 1;
    }
  }
};
static Commands callbacks;

static void setByte(NimBLECharacteristic *c, uint8_t value) {
  c->setValue(&value, 1);
  c->notify();
}

static bool advertise(uint8_t state) {
  auto *adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData data, scan;
  data.setFlags(0x06);
  data.setCompleteServices(NimBLEUUID(IMPROV_UUID(0)));
  uint8_t serviceData[6] = {state, 0, 0, 0, 0, 0};
  data.setServiceData(NimBLEUUID((uint16_t)0x4677), std::string((char *)serviceData, 6));
  scan.setName("OSSM-M5-Remote");
  adv->setAdvertisementData(data);
  adv->setScanResponseData(scan);
  return adv->start();
}

void improvServe() {
  packet.reset();
  rpcError = 0;
  auto *server = NimBLEDevice::createServer();
  server->setCallbacks(&callbacks, false);
  server->advertiseOnDisconnect(false);
  auto *service = server->createService(IMPROV_UUID(0));
  const uint32_t readNotify = NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY;
  auto *state = service->createCharacteristic(IMPROV_UUID(1), readNotify);
  auto *error = service->createCharacteristic(IMPROV_UUID(2), readNotify);
  auto *command = service->createCharacteristic(IMPROV_UUID(3), NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC);
  auto *result = service->createCharacteristic(IMPROV_UUID(4), readNotify);
  auto *capabilities = service->createCharacteristic(IMPROV_UUID(5), NIMBLE_PROPERTY::READ);
  command->setCallbacks(&callbacks);
  uint8_t zero = 0, authorized = 2;
  capabilities->setValue(&zero, 1);
  state->setValue(&authorized, 1);
  error->setValue(&zero, 1);
  if (!service->start()) {
    phase = ImprovState::Error;
    return;
  }
  ImprovState expected = ImprovState::Starting;
  phase.compare_exchange_strong(expected, ImprovState::Ready);
  bool joining = false;
  auto *adv = NimBLEDevice::getAdvertising();
  while (phase != ImprovState::Cancel) {
    if (uint8_t err = rpcError.exchange(0)) setByte(error, err);
    ImprovState now = phase.load();
    if (!joining && (now == ImprovState::Received || now == ImprovState::Joining || now == ImprovState::Saved || now == ImprovState::Failed)) {
      joining = true;
      setByte(error, 0);
      setByte(state, 3);
    }
    if (now == ImprovState::Saved) {
      setByte(state, 4);
      uint8_t reply[] = {1, 0, 1};  // successful RPC, no redirect
      result->setValue(reply, sizeof(reply));
      result->notify();
      delay(750);
      break;
    }
    if (now == ImprovState::Failed) {
      setByte(error, 3);
      setByte(state, 2);
      joining = false;
      expected = ImprovState::Failed;
      phase.compare_exchange_strong(expected, ImprovState::Ready);
    }
    if (!joining && !server->getConnectedCount() && !adv->isAdvertising() && !advertise(2)) {
      phase = ImprovState::Error;
      break;
    }
    delay(30);
  }
  adv->stop();
  for (uint16_t peer : server->getPeerDevices()) server->disconnect(peer);
  for (int i = 0; i < 20 && server->getConnectedCount(); ++i) delay(20);
}

void improvStopped() {
  // No more callbacks can arrive after NimBLE deinitialization.
  pending = {};
  packet.reset();
  if (phase != ImprovState::Error) phase = ImprovState::Done;
}
void improvFailedToStart() { phase = ImprovState::Error; }
