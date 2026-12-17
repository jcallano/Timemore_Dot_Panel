#include "copro_protocol.h"

#include <string.h>

namespace copro {

uint8_t crc8(const uint8_t* data, size_t n) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

namespace {
void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

// Posición de cada campo en el bloque de estado (little-endian)
enum : size_t {
  O_VERSION = 0, O_FLAGS = 1, O_SESSION = 2, O_BEAT = 3, O_FAULT = 4, O_DOWN = 5,
  O_KNOB0 = 6,   // pos (2), press, click, dbl, hold  -> 6 bytes por encoder
  O_KNOB1 = 12,
  O_TEMP = 18, O_TSEQ = 20, O_SREV = 22, O_RAW = 24, O_BATT = 26, O_CRC = 27,
};
static_assert(O_CRC == STATUS_LEN - 1, "el CRC va en el último byte");

void packKnob(const Knob& k, uint8_t* p) {
  put16(p, (uint16_t)k.pos);
  p[2] = k.press; p[3] = k.click; p[4] = k.dbl; p[5] = k.hold;
}
void unpackKnob(const uint8_t* p, Knob& k) {
  k.pos = (int16_t)get16(p);
  k.press = p[2]; k.click = p[3]; k.dbl = p[4]; k.hold = p[5];
}
}  // namespace

void packStatus(const Status& s, uint8_t out[STATUS_LEN]) {
  memset(out, 0, STATUS_LEN);
  out[O_VERSION] = s.version;
  out[O_FLAGS]   = s.flags;
  out[O_SESSION] = s.session;
  out[O_BEAT]    = s.beat;
  out[O_FAULT]   = s.probeFault;
  out[O_DOWN]    = s.down;
  packKnob(s.knob[0], out + O_KNOB0);
  packKnob(s.knob[1], out + O_KNOB1);
  put16(out + O_TEMP, (uint16_t)s.tempCx100);
  put16(out + O_TSEQ, s.tempSeq);
  put16(out + O_SREV, s.settingsRev);
  put16(out + O_RAW, s.rtdRaw);
  out[O_BATT] = s.batt20mV;
  out[O_CRC] = crc8(out, STATUS_LEN - 1);
}

bool unpackStatus(const uint8_t* in, size_t n, Status& s) {
  if (n < STATUS_LEN) return false;
  if (crc8(in, STATUS_LEN - 1) != in[O_CRC]) return false;
  if (in[O_VERSION] != VERSION) return false;
  s.version    = in[O_VERSION];
  s.flags      = in[O_FLAGS];
  s.session    = in[O_SESSION];
  s.beat       = in[O_BEAT];
  s.probeFault = in[O_FAULT];
  s.down       = in[O_DOWN];
  unpackKnob(in + O_KNOB0, s.knob[0]);
  unpackKnob(in + O_KNOB1, s.knob[1]);
  s.tempCx100   = (int16_t)get16(in + O_TEMP);
  s.tempSeq     = get16(in + O_TSEQ);
  s.settingsRev = get16(in + O_SREV);
  s.rtdRaw      = get16(in + O_RAW);
  s.batt20mV    = in[O_BATT];
  return true;
}

size_t buildCommand(uint8_t cmd, const uint8_t* data, uint8_t len, uint8_t* out, size_t outMax) {
  if (len > CMD_PAYLOAD || outMax < (size_t)len + 3) return 0;
  out[0] = cmd;
  out[1] = len;
  if (len) memcpy(out + 2, data, len);
  out[2 + len] = crc8(out, 2 + len);
  return 3 + len;
}

bool parseCommand(const uint8_t* in, size_t n, Command& c) {
  if (n < 3) return false;
  const uint8_t len = in[1];
  if (len > CMD_PAYLOAD || n < (size_t)len + 3) return false;
  if (crc8(in, 2 + len) != in[2 + len]) return false;
  c.cmd = in[0];
  c.len = len;
  memset(c.data, 0, sizeof(c.data));
  if (len) memcpy(c.data, in + 2, len);
  return true;
}

void packCon(const ConBlock& c, uint8_t out[STATUS_LEN]) {
  memset(out, 0, STATUS_LEN);
  const uint8_t len = c.len > CON_DATA_MAX ? (uint8_t)CON_DATA_MAX : c.len;
  out[0] = CON_MAGIC;
  out[1] = c.flags;
  out[2] = len;
  memcpy(out + 3, c.data, len);
  out[STATUS_LEN - 1] = crc8(out, STATUS_LEN - 1);
}

bool unpackCon(const uint8_t* in, size_t n, ConBlock& c) {
  if (n < STATUS_LEN || in[0] != CON_MAGIC || in[2] > CON_DATA_MAX) return false;
  if (crc8(in, STATUS_LEN - 1) != in[STATUS_LEN - 1]) return false;
  c.flags = in[1];
  c.len = in[2];
  memset(c.data, 0, sizeof(c.data));
  memcpy(c.data, in + 3, c.len);
  return true;
}

const BeepStep* beepPattern(uint8_t beep, uint8_t& n) {
  static const BeepStep kClick[] = {{2000, 20, 0}};
  static const BeepStep kStep[]  = {{2500, 80, 80}, {2500, 80, 0}};
  static const BeepStep kGoal[]  = {{3000, 300, 0}};
  static const BeepStep kLow[]   = {{800, 120, 100}, {800, 120, 100}, {800, 120, 0}};
  static const BeepStep kError[] = {{600, 150, 80}, {600, 150, 0}};
  static const BeepStep kTest[]  = {{500, 400, 150}, {1000, 400, 150}, {2000, 400, 150}, {4000, 400, 0}};
  switch (beep) {
    case BEEP_CLICK: n = 1; return kClick;
    case BEEP_STEP:  n = 2; return kStep;
    case BEEP_GOAL:  n = 1; return kGoal;
    case BEEP_LOW:   n = 3; return kLow;
    case BEEP_ERROR: n = 2; return kError;
    case BEEP_TEST:  n = 4; return kTest;
    default:         n = 0; return nullptr;
  }
}

bool InputTracker::update(const Status& s, KnobEvents out[2]) {
  out[0] = KnobEvents();
  out[1] = KnobEvents();
  if (!synced_ || s.session != session_) {
    synced_  = true;
    session_ = s.session;
    last_[0] = s.knob[0];
    last_[1] = s.knob[1];
    return false;
  }
  for (int i = 0; i < 2; i++) {
    const Knob& k = s.knob[i];
    Knob& l = last_[i];
    out[i].turn  = (int16_t)(uint16_t)((uint16_t)k.pos - (uint16_t)l.pos);
    out[i].press = (uint8_t)(k.press - l.press);
    out[i].click = (uint8_t)(k.click - l.click);
    out[i].dbl   = (uint8_t)(k.dbl - l.dbl);
    out[i].hold  = (uint8_t)(k.hold - l.hold);
    l = k;
  }
  return out[0].any() || out[1].any();
}

bool InputTracker::newTemp(const Status& s) {
  if (!(s.flags & F_PROBE_SEEN)) return false;
  if (tempSeen_ && s.tempSeq == tempSeq_) return false;
  tempSeen_ = true;
  tempSeq_  = s.tempSeq;
  return true;
}

}  // namespace copro
