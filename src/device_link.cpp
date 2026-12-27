#include "device_link.h"

#include <stdio.h>
#include <string.h>

static const uint8_t MAGIC[4] = {'O', 'S', 'S', 'M'};
static const uint8_t VERSION = 1;
enum : uint8_t { KIND_HELLO = 1, KIND_COMMAND = 2, KIND_STATUS = 3, KIND_REQUEST = 4, KIND_APP = 5 };

static void put16(uint8_t *out, uint16_t v) {
  out[0] = (uint8_t)v;
  out[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *out, uint32_t v) {
  put16(out, (uint16_t)v);
  put16(out + 2, (uint16_t)(v >> 16));
}

static uint16_t get16(const uint8_t *in) { return (uint16_t)(in[0] | in[1] << 8); }
static uint32_t get32(const uint8_t *in) { return (uint32_t)get16(in) | (uint32_t)get16(in + 2) << 16; }

static void header(uint8_t *out, uint8_t kind, uint16_t features) {
  memcpy(out, MAGIC, sizeof(MAGIC));
  out[4] = VERSION;
  out[5] = kind;
  put16(out + 6, features);
}

void deviceLinkHello(uint32_t nonce, uint8_t out[DEVICE_HELLO_SIZE]) {
  header(out, KIND_HELLO, DEVICE_FEATURES_REMOTE);
  put32(out + 8, nonce);
}

void deviceLinkCommand(uint32_t session, uint32_t counter, int32_t command, float value,
                       uint8_t out[DEVICE_COMMAND_SIZE]) {
  header(out, KIND_COMMAND, 0);
  put32(out + 8, session);
  put32(out + 12, counter);
  put32(out + 16, (uint32_t)command);
  uint32_t bits;
  static_assert(sizeof(bits) == sizeof(value), "f32");
  memcpy(&bits, &value, sizeof(bits));
  put32(out + 20, bits);
}

bool deviceLinkNeedsProof(int32_t command) {
  return command == DEVICE_CMD_WIFI_SETUP || command == DEVICE_CMD_USE_DIRECT || command == DEVICE_CMD_FORGET_WIFI ||
         (command >= DEVICE_CMD_PAIR_WINDOW && command <= DEVICE_CMD_TELL_APP);
}

void deviceLinkProofData(const uint8_t deviceId[6], const uint8_t command[DEVICE_COMMAND_SIZE],
                         uint8_t out[DEVICE_PROOF_DATA_SIZE]) {
  memcpy(out, "ossm-link", 9);
  memcpy(out + 9, deviceId, 6);
  memcpy(out + 15, command + 8, 16);
}

bool deviceLinkNameValid(const char *name) {
  const size_t len = strlen(name);
  if (len > DEVICE_OWN_NAME_MAX) return false;
  if (len > 0 && (name[0] == ' ' || name[len - 1] == ' ')) return false;
  for (size_t i = 0; i < len; i++) {
    if (name[i] < ' ' || name[i] > '~' || name[i] == '"' || name[i] == '\\') return false;
  }
  return true;
}

bool deviceLinkRename(uint32_t session, uint32_t counter, const char *name, uint8_t out[DEVICE_RENAME_SIZE]) {
  if (!deviceLinkNameValid(name)) return false;
  memset(out, 0, DEVICE_RENAME_SIZE);
  deviceLinkCommand(session, counter, DEVICE_CMD_RENAME, 0.0f, out);
  memcpy(out + DEVICE_PROVEN_COMMAND_SIZE, name, strlen(name));
  return true;
}

void deviceLinkRenameData(const uint8_t deviceId[6], const uint8_t frame[DEVICE_RENAME_SIZE],
                          uint8_t out[DEVICE_RENAME_DATA_SIZE]) {
  deviceLinkProofData(deviceId, frame, out);
  memcpy(out + DEVICE_PROOF_DATA_SIZE, frame + DEVICE_PROVEN_COMMAND_SIZE, DEVICE_OWN_NAME_SIZE);
}

bool deviceLinkDecodeNote(const uint8_t *data, int len, DeviceNote *out) {
  if (data == nullptr || len < DEVICE_NOTE_SIZE) return false;
  if (memcmp(data, MAGIC, sizeof(MAGIC)) != 0 || data[4] != VERSION || (data[5] != KIND_REQUEST && data[5] != KIND_APP)) return false;
  *out = {};
  out->app = data[5] == KIND_APP;
  out->session = get32(data + 8);
  out->seq = get32(data + 12);
  out->number = get32(data + 16);
  for (int i = 0; i < DEVICE_APP_NAME_SIZE - 1 && data[28 + i]; i++) {
    // The screen has no other characters
    out->name[i] = data[28 + i] >= ' ' && data[28 + i] <= '~' ? (char)data[28 + i] : '?';
  }
  if (out->app) {
    out->place = data[20];
    out->count = data[21];
    out->connected = data[22] & 1;
    out->mayControl = data[22] & 2;
    out->minutes = get32(data + 24);
  } else {
    out->code = get32(data + 20);
    // One this remote does not know cannot be shown, nor answered
    out->ask = data[24] <= (uint8_t)AppAsk::Control ? (AppAsk)data[24] : AppAsk::None;
    if (out->ask == AppAsk::None || out->code > 999999) out->number = 0;
    out->seconds = data[25];
    out->window = data[26];
    out->last = data[27] <= (uint8_t)AppOutcome::GaveUp ? (AppOutcome)data[27] : AppOutcome::None;
  }
  return true;
}

void deviceLinkNoteData(const uint8_t deviceId[6], const uint8_t note[DEVICE_NOTE_SIZE], uint8_t out[DEVICE_NOTE_DATA_SIZE]) {
  memcpy(out, "ossm-note", 9);
  memcpy(out + 9, deviceId, 6);
  out[15] = note[5];
  memcpy(out + 16, note + 8, 44);
}

uint16_t deviceLinkNetworkTag(const char *ssid) {
  if (ssid[0] == '\0') return 0;
  uint16_t crc = 0xFFFF;
  for (; *ssid; ssid++) {
    crc ^= (uint16_t)((uint8_t)*ssid << 8);
    for (int i = 0; i < 8; i++) crc = (uint16_t)(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
  }
  return crc == 0 ? 1 : crc;
}

bool deviceLinkBluetoothMatches(const uint8_t deviceId[6], const uint8_t address[6]) {
  // A random static address, and the number of the service layout in the last bits
  return address[0] == (deviceId[0] | 0xC0) && memcmp(address + 1, deviceId + 1, 4) == 0 &&
         (address[5] ^ deviceId[5]) < 4;
}

void deviceLinkName(const uint8_t deviceId[6], char out[DEVICE_NAME_SIZE]) {
  snprintf(out, DEVICE_NAME_SIZE, "OSSM %02X%02X", deviceId[4], deviceId[5]);
}

void deviceLinkFullName(const uint8_t deviceId[6], const char *own, char out[DEVICE_FULL_NAME_SIZE]) {
  if (!own[0]) deviceLinkName(deviceId, out);
  else snprintf(out, DEVICE_FULL_NAME_SIZE, "%.20s • %02X%02X", own, deviceId[4], deviceId[5]);
}

bool deviceLinkDecodeStatus(const uint8_t *data, int len, DeviceStatus *out) {
  if (data == nullptr || len < DEVICE_STATUS_SIZE) return false;
  if (memcmp(data, MAGIC, sizeof(MAGIC)) != 0 || data[4] != VERSION || data[5] != KIND_STATUS) return false;
  out->features = get16(data + 6);
  memcpy(out->deviceId, data + 8, sizeof(out->deviceId));
  out->state = data[14] <= (uint8_t)MachineState::Fault ? (MachineState)data[14] : MachineState::Unknown;
  out->fault = (MachineFault)data[15];
  out->boot = get32(data + 16);
  out->nonce = get32(data + 20);
  out->session = get32(data + 24);
  out->seq = get32(data + 28);
  out->ack = get32(data + 32);
  out->result = (CommandResult)data[36];
  out->op = data[37] <= (uint8_t)MachineOperator::App ? (MachineOperator)data[37] : MachineOperator::App;
  out->flags = get16(data + 38);
  out->pattern = data[40];
  out->channel = data[41];
  out->network = get16(data + 42);
  out->maxSpeed = get16(data + 44);
  out->travel = get16(data + 46);
  out->speed = get16(data + 48);
  out->depth = get16(data + 50);
  out->stroke = get16(data + 52);
  out->sensation = (int16_t)get16(data + 54);
  memset(out->name, 0, sizeof(out->name));
  if (len >= DEVICE_NAMED_STATUS_SIZE && (out->features & DEVICE_FEATURE_NAME)) {
    memcpy(out->name, data + DEVICE_STATUS_SIZE, DEVICE_OWN_NAME_MAX);
    // Only what the screen has
    if (!deviceLinkNameValid(out->name)) out->name[0] = '\0';
  }
  return true;
}
