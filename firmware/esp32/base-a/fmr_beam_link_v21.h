#pragma once
#include "fmr_beam_v2.h"

constexpr uint8_t FMR_BEAM_LINK_CAP = 0x10;
constexpr uint32_t FMR_LINK_FRESH_MS = 10000;
constexpr uint32_t FMR_LINK_ATTEMPT_MS = 2000;
constexpr uint8_t FMR_LINK_ATTEMPTS = 3;
constexpr size_t FMR_D6_SIZE = 11, FMR_D7_SIZE = 14;

enum class FmrLinkMode : uint8_t { Unknown, Inhibit, Off, On };
enum class FmrLinkState : uint8_t { Unknown, Inhibited, Off, Stabilizing, Available };

constexpr uint8_t fmrReceiverOf(uint8_t node) { return node % 3 + 1; }
constexpr uint8_t fmrSourceOf(uint8_t node) { return (node + 1) % 3 + 1; }

inline bool fmrValidLinkMode(FmrLinkMode mode) {
  return uint8_t(mode) <= uint8_t(FmrLinkMode::On);
}

inline uint8_t fmrNodeCapabilities(const char* f, size_t len, uint8_t node) {
  if (len != 8 || !fmrNodeV2Version(f, 5, node) || f[5] != ',') return 0;
  if (f[6] == '0' && f[7] == '7') return 0x07;
  if (f[7] == 'F' && (f[6] == '0' || f[6] == '1')) return f[6] == '1' ? 0x1F : 0x0F;
  return 0;
}

inline bool fmrEncodeD6(uint8_t receiver, uint32_t id, uint32_t revision, uint8_t source,
                        FmrLinkMode mode, uint8_t (&out)[FMR_D6_SIZE]) {
  if (receiver < 1 || receiver > 3 || !id || !revision ||
      source != fmrSourceOf(receiver) || !fmrValidLinkMode(mode)) return false;
  out[0] = 0xD6;
  fmrPutLe(out + 1, id, 4);
  fmrPutLe(out + 5, revision, 4);
  out[9] = source;
  out[10] = uint8_t(mode);
  return true;
}

struct FmrLinkReport {
  uint32_t revision = 0, boot = 0;
  FmrLinkMode mode = FmrLinkMode::Unknown;
  FmrLinkState state = FmrLinkState::Unknown;
  uint8_t beam = 2;
};

inline bool fmrDecodeD7(const uint8_t* f, size_t len, uint8_t receiver, FmrLinkReport& out) {
  if (len != FMR_D7_SIZE || receiver < 1 || receiver > 3 ||
      f[0] != 0xD7 || f[1] != receiver || f[2] != fmrSourceOf(receiver)) return false;
  const uint32_t revision = fmrReadU32(f + 3), boot = fmrReadU32(f + 7);
  const auto mode = FmrLinkMode(f[11]);
  const auto state = FmrLinkState(f[12]);
  const uint8_t beam = f[13];
  if (!boot || (!revision && mode != FmrLinkMode::Unknown) ||
      !fmrValidLinkMode(mode) || f[12] > 4 || (f[12] == 4 ? beam > 1 : beam != 2)) return false;
  const bool matches = mode == FmrLinkMode::On
    ? (state == FmrLinkState::Stabilizing || state == FmrLinkState::Available || state == FmrLinkState::Unknown)
    : f[11] == f[12];
  if (!matches) return false;
  out = {revision, boot, mode, state, beam};
  return true;
}

inline uint32_t fmrNextLinkRevision(uint32_t persisted, uint32_t observed) {
  const uint32_t floor = persisted > observed ? persisted : observed;
  return floor == UINT32_MAX ? 0 : floor + 1;
}

struct FmrLinkProof {
  uint32_t id = 0, session = 0, boot = 0, revision = 0, before = 0;
  uint8_t attempts = 0;
  bool ack = false, rejected = false, report = false, available = false;

  bool current(uint32_t observedSession, uint32_t arrival) const {
    return attempts && session == observedSession && int32_t(arrival - before) > 0;
  }
  bool addAck(uint32_t ackId, uint32_t observedSession, uint32_t arrival, bool ok) {
    if (id != ackId || !current(observedSession, arrival)) return false;
    if (ok) ack = true;
    else rejected = true;
    return true;
  }
  void addReport(const FmrLinkReport& d7, FmrLinkMode mode, uint32_t observedSession, uint32_t arrival) {
    if (!current(observedSession, arrival) || d7.boot != boot || d7.revision != revision || d7.mode != mode) return;
    const bool usable = mode != FmrLinkMode::On || d7.state != FmrLinkState::Unknown;
    report = usable;
    available = usable && d7.state == FmrLinkState::Available;
  }
  bool applied() const { return ack && report && !rejected; }
};

inline bool fmrLaserAction(const char* action) {
  return action && action[0] == 'L' && (action[1] == '0' || action[1] == '1') && !action[2];
}
