#ifndef FMR_BLE_BRIDGE_H
#define FMR_BLE_BRIDGE_H

#include "fmr_uart.h"

constexpr uint8_t FMR_BLE_DATA = 17;  // Perfil común: ATT MTU 23.
constexpr uint8_t FMR_BLE_PACKET = FMR_BLE_DATA + 3;
constexpr uint8_t FMR_BLE_ACK = 0xFF;
constexpr uint32_t FMR_BLE_ASSEMBLY_MS = 1000;

struct BridgeFrame {
  uint8_t size = 0;
  uint8_t bytes[FMR_UART_MAX_FRAME]{};

  void fromParser(const FmrParser& parser) {
    size = parser.len + 1;
    memcpy(bytes, parser.buf, parser.len);
    bytes[parser.len] = '\n';
  }

  uint8_t parts() const { return (size + FMR_BLE_DATA - 1) / FMR_BLE_DATA; }

  uint8_t encode(uint8_t id, uint8_t idx, uint8_t (&packet)[FMR_BLE_PACKET]) const {
    if (!size || idx >= parts()) return 0;
    const uint8_t offset = idx * FMR_BLE_DATA;
    const uint8_t left = size - offset;
    const uint8_t length = left < FMR_BLE_DATA ? left : FMR_BLE_DATA;
    packet[0] = id;
    packet[1] = idx;
    packet[2] = parts();
    memcpy(packet + 3, bytes + offset, length);
    return length + 3;
  }
};

struct BridgeRx {
  struct Assembly {
    BridgeFrame frame;
    uint32_t started = 0;
    uint8_t id = 0;
    uint8_t next = 0;
    uint8_t count = 0;
    bool active = false;
  } slots[2];

  enum class Result { Partial, Invalid, Complete };

  void reset() {
    for (auto& slot : slots) slot.active = false;
  }

  void expire(uint32_t now) {
    for (auto& slot : slots) {
      if (slot.active && now - slot.started >= FMR_BLE_ASSEMBLY_MS) slot.active = false;
    }
  }

  Result accept(const uint8_t* packet, uint8_t length, uint32_t now, BridgeFrame& out) {
    expire(now);
    if (length < 4 || length > FMR_BLE_PACKET) return Result::Invalid;
    const uint8_t id = packet[0], part = packet[1], count = packet[2];
    if (!count || count > 8 || part >= count) return Result::Invalid;
    if (part + 1 != count && length != FMR_BLE_PACKET) return Result::Invalid;

    Assembly* active = nullptr;
    for (auto& slot : slots) if (slot.active && slot.id == id) active = &slot;
    if (part == 0) {
      if (!active) for (auto& slot : slots) if (!slot.active) { active = &slot; break; }
      if (!active) return Result::Invalid;
      active->active = true;
      active->started = now;
      active->id = id;
      active->next = 0;
      active->count = count;
      active->frame.size = 0;
    }
    if (!active) return Result::Invalid;
    if (active->next != part || active->count != count ||
        int(active->frame.size) + length - 3 > FMR_UART_MAX_FRAME) {
      active->active = false;
      return Result::Invalid;
    }

    memcpy(active->frame.bytes + active->frame.size, packet + 3, length - 3);
    active->frame.size += length - 3;
    if (++active->next < count) return Result::Partial;
    out = active->frame;
    active->active = false;
    return Result::Complete;
  }
};

inline bool decodeCommand(const BridgeFrame& frame, FmrMsg& message) {
  if (frame.size < 6 || frame.bytes[0] != '$' || frame.bytes[frame.size - 1] != '\n') return false;
  FmrParser parser;
  for (uint8_t i = 0; i < frame.size; ++i) {
    const auto result = parser.feed(frame.bytes[i], message);
    if (i == frame.size - 1) return result == FMR_OK && message.type == 'C' && message.base == 'B';
    if (result != FMR_PENDING) return false;
  }
  return false;
}

#endif
