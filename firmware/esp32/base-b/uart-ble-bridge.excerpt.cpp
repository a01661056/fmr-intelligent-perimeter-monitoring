// Source excerpts from FMR_BaseB_ESP32_V7.ino (Full V7).
// Original blocks are listed by source line. This file is for reading.

// Original source header and includes (lines 1-5)
// Base B: puente entre USART2 de la STM32 y el central BLE de Base A.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <atomic>
#include "fmr_ble_bridge.h"

// UART ingestion and outgoing frame management (lines 78-314)
void popImportant() {
  if (!importantCount) return;
  importantHead = (importantHead + 1) % IMPORTANT_LIMIT;
  --importantCount;
  retryAt = 0;
}

void clearSessionData() {
  for (auto& snapshot : snapshots) snapshot = Snapshot{};
  calibrationReplay = Snapshot{};
  counters.dropped += importantCount;
  importantCount = 0;
  importantHead = 0;
  retryAt = 0;
  heartbeatSent = false;
}

void queueImportant(const BridgeFrame& frame, char type, uint32_t now) {
  for (uint8_t i = 0; i < importantCount; ++i) {
    const auto& item = important[(importantHead + i) % IMPORTANT_LIMIT];
    if (item.frame.size == frame.size && !memcmp(item.frame.bytes, frame.bytes, frame.size)) return;
  }
  if (importantCount == IMPORTANT_LIMIT) {
    ++counters.dropped;
    return;
  }
  const uint8_t tail = (importantHead + importantCount++) % IMPORTANT_LIMIT;
  important[tail] = {frame, now, nextFrameId++, 0, type};
}

void readStm() {
  for (unsigned budget = 0; budget < 768 && stm.available(); ++budget) {
    FmrMsg message{};
    if (uartParser.feed(static_cast<uint8_t>(stm.read()), message) != FMR_OK) continue;
    if (message.base != 'B') {
      ++counters.wrongBase;
      continue;
    }
    if (message.type == 'C') {
      ++counters.wrongDirection;
      continue;
    }

    const uint32_t now = millis();
    lastUart = now;
    uartSeen = true;
    BridgeFrame frame;
    frame.fromParser(uartParser);
    if (message.type == 'H' && (!haveBoot || bootId != message.bootId)) {
      clearSessionData();
      haveBoot = true;
      bootId = message.bootId;
      Serial.printf("[UART B] H boot=%04X\n", bootId);
    }

    if (message.type == 'H') uartProtocol = message.protocol;
    int index = -1;
    switch (message.type) {
      case 'H': index = 0; break;
      case 'R': index = 1; break;
      case 'M': index = 2; break;
      case 'N': index = 3; break;
      case 'T': if (haveBoot) index = 4; break;
      case 'K':
        if (haveBoot && uartProtocol == 2)
          calibrationReplay = {frame, now, false};
        else
          break;
        // Keep K and A in reception order for final-result correlation.
        [[fallthrough]];
      case 'A':
      case 'E':
        if (haveBoot) queueImportant(frame, message.type, now);
        else ++counters.dropped;
        break;
    }
    if (index >= 0) snapshots[index] = {frame, now, true};
  }
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    subscribed.store(false);
    generation.fetch_add(1);
    peer.store(info.getConnHandle());
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    disconnectReason=reason;++bleDisconnects;
    peer.store(NO_PEER);
    subscribed.store(false);
    generation.fetch_add(1);
  }
} serverCallbacks;

class BridgeCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override {
    if (info.getConnHandle() != peer.load()) return;
    const bool enabled = (value & 1) != 0;
    if (subscribed.exchange(enabled) != enabled) generation.fetch_add(1);
  }

  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& info) override {
    if (info.getConnHandle() != peer.load() || !subscribed.load()) return;
    const auto& value = characteristic->getValue();
    if (value.size() < 2 || value.size() > FMR_BLE_PACKET) {
      inboxDrops.fetch_add(1);
      return;
    }
    IncomingPacket packet{generation.load(), static_cast<uint8_t>(value.size()), {}};
    memcpy(packet.bytes, value.data(), packet.length);
    if (xQueueSend(bleInbox, &packet, 0) != pdTRUE) inboxDrops.fetch_add(1);
  }
} bridgeCallbacks;

void refreshConnection() {
  const uint32_t current = generation.load();
  if (current == seenGeneration) return;
  seenGeneration = current;
  commandRx.reset();
  heartbeatSent = false;
  retryAt = 0;
  for (auto& snapshot : snapshots) snapshot.dirty = snapshot.frame.size != 0;
  calibrationReplay.dirty = calibrationReplay.frame.size != 0;
  for (uint8_t i = 0; i < importantCount; ++i) important[(importantHead + i) % IMPORTANT_LIMIT].attempts = 0;
  advertiseRetryAt=millis();
  Serial.printf("[BLE B] conectado=%u notify=%u ultima_desconexion=%d caidas=%lu\n",
    unsigned(peer.load()!=NO_PEER),unsigned(subscribed.load()),disconnectReason.load(),(unsigned long)bleDisconnects.load());
}

void serviceIncoming() {
  IncomingPacket packet{};
  for (uint8_t budget = 0; budget < 16 && xQueueReceive(bleInbox, &packet, 0) == pdTRUE; ++budget) {
    if (packet.generation != seenGeneration || packet.generation != generation.load() ||
        !subscribed.load()) continue;
    if (packet.length == 2 && packet.bytes[0] == FMR_BLE_ACK) {
      if (importantCount && important[importantHead].attempts &&
          packet.bytes[1] == important[importantHead].id) {
        ++counters.acknowledged;
        popImportant();
      }
      continue;
    }

    BridgeFrame frame;
    const auto result = commandRx.accept(packet.bytes, packet.length, millis(), frame);
    if (result == BridgeRx::Result::Partial) continue;
    FmrMsg command{};
    if (result != BridgeRx::Result::Complete || !decodeCommand(frame, command) ||
        !isUartFresh(millis()) || !heartbeatSent || packet.generation != generation.load()) {
      ++counters.badPackets;
      continue;
    }

    if (fmr_detail::isCalibrationAction(command.action) && uartProtocol != 2) {
      ++counters.badPackets;
      continue;
    }
    // STM32 owns the command cache and returns K/A for duplicates.
    if (stm.write(frame.bytes, frame.size) == frame.size) {
      ++counters.commands;
      Serial.printf("[UART B] C id=%08lX accion=%s\n", static_cast<unsigned long>(command.cmdId), command.action);
    }
  }
  commandRx.expire(millis());
}

bool notifyFrame(const BridgeFrame& frame, uint8_t id) {
  const uint16_t handle = peer.load();
  if (handle == NO_PEER || !subscribed.load()) return false;
  for (uint8_t part = 0; part < frame.parts(); ++part) {
    uint8_t packet[FMR_BLE_PACKET];
    const auto length = frame.encode(id, part, packet);
    if (seenGeneration != generation.load() || !tx->notify(packet, length, handle)) {
      ++notifyFailures;
      return false;
    }
  }
  ++counters.sent;
  return true;
}

void sendSnapshot(uint8_t index, uint32_t now) {
  auto& snapshot = snapshots[index];
  if (!snapshot.dirty) return;
  if (now - snapshot.received >= SNAPSHOT_TTL[index]) {
    snapshot.dirty = false;
    return;
  }
  if (notifyFrame(snapshot.frame, nextFrameId++)) {
    snapshot.dirty = false;
    if (index == 0) heartbeatSent = true;
  }
}

void serviceOutgoing() {
  const uint32_t now = millis();
  while (importantCount) {
    const auto& head = important[importantHead];
    const uint32_t ttl = (head.type == 'A' || head.type == 'K') ? 55000 : 60000;
    if (now - head.received < ttl) break;
    ++counters.dropped;
    popImportant();
  }
  if (!subscribed.load() || !isUartFresh(now) || !haveBoot) return;
  sendSnapshot(0, now);
  if (!heartbeatSent) return;

  if (importantCount && (!retryAt || int32_t(now - retryAt) >= 0)) {
    auto& head = important[importantHead];
    if (head.attempts >= MAX_ATTEMPTS) {
      ++counters.dropped;
      popImportant();
    } else {
      if(notifyFrame(head.frame,head.id)){
        if(head.attempts)++counters.retries;
        ++head.attempts;
        retryAt=now+RETRY_MS;
      }else retryAt=now+100;
    }
  }
  if (!importantCount && calibrationReplay.dirty) {
    if (now - calibrationReplay.received >= 55000) calibrationReplay.dirty = false;
    else if (notifyFrame(calibrationReplay.frame, nextFrameId++)) calibrationReplay.dirty = false;
  }
  if(now-snapshotAt<35)return;
  constexpr uint8_t count=sizeof snapshots/sizeof snapshots[0]-1;
  for(uint8_t offset=0;offset<count;++offset){
    const uint8_t i=1+(snapshotCursor-1+offset)%count;
    if(!snapshots[i].dirty)continue;
    sendSnapshot(i,now);
    snapshotCursor=1+i%count;
    snapshotAt=now;
    break;
  }
}


// BLE peripheral and UART initialization (lines 335-366)
void setup() {
  Serial.begin(115200);
  stm.setRxBufferSize(2048);
  stm.begin(115200, SERIAL_8N1, STM_RX, STM_TX);
  bleInbox = xQueueCreate(16, sizeof(IncomingPacket));
  if (!bleInbox) {
    Serial.println("[B] No se pudo reservar la cola BLE.");
    return;
  }

  if(!NimBLEDevice::init("FMR-B")){
    Serial.println("[BLE B] fallo de inicializacion; UART sigue operativo");
    return;
  }
  NimBLEDevice::setMTU(23);
  auto* server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCallbacks, false);
  auto* service = server->createService(SERVICE_UUID);
  tx = service->createCharacteristic(NOTIFY_UUID, NIMBLE_PROPERTY::NOTIFY, FMR_BLE_PACKET);
  auto* rx = service->createCharacteristic(WRITE_UUID, NIMBLE_PROPERTY::WRITE, FMR_BLE_PACKET);
  tx->setCallbacks(&bridgeCallbacks);
  rx->setCallbacks(&bridgeCallbacks);
  service->start();
  auto* advertising = NimBLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  advertising->setName("FMR-B");
  advertising->enableScanResponse(true);
  const bool started = advertising->start();
  Serial.printf("[B] FMR-B %s. UART 115200 RX=%d TX=%d. s=estado\n",
    started ? "anunciando" : "error de anuncio", STM_RX, STM_TX);
}
