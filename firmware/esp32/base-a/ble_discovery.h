#pragma once

struct DiscoveryRequest {
  uint8_t slot;
  NimBLEAddress address;
  uint32_t session;
};

struct DiscoveryResult {
  uint8_t slot;
  NimBLERemoteCharacteristic* rx;
  int status;
};

QueueHandle_t discoveryRequests,discoveryResults;
bool discoveryBusy=false;
bool discoveryReady=false;

void workerDiscovery(void*){
  DiscoveryRequest work{};
  for(;;){
    xQueueReceive(discoveryRequests,&work,portMAX_DELAY);
    const bool bridge=work.slot==NUM_NODES;
    auto* client=bridge?bClient:nodes[work.slot].client;
    NimBLERemoteCharacteristic* rx=nullptr;
    int status=-1;
    if(client && client->connect(work.address,true,false,false)){
      auto* svc=client->getService(bridge?bService:serviceUUID);
      auto* tx=svc?svc->getCharacteristic(bridge?bTx:txUUID):nullptr;
      rx=svc?svc->getCharacteristic(bridge?bRx:rxUUID):nullptr;
      status=-2;
      if(rx && rx->canWrite() && tx && tx->canNotify()){
        bool subscribed=tx->subscribe(true,[work,bridge](NimBLERemoteCharacteristic*,uint8_t* data,size_t len,bool){
          if(!bridge){pushMsg(work.slot,work.session,data,len);return;}
          if(len<4 || len>20){++bPacketDrops;return;}
          BPacket packet{};
          packet.len=len;
          memcpy(packet.data,data,len);
          if(xQueueSend(bPacketQ,&packet,0)!=pdTRUE)++bPacketDrops;
        });
        status=subscribed?0:-3;
      }
      if(status)client->disconnect();
    }else if(client)status=client->getLastError();
    if(!client || !client->isConnected())status=status?status:-4;
    DiscoveryResult result{work.slot,status?nullptr:rx,status};
    discoveryStack=uxTaskGetStackHighWaterMark(nullptr);
    xQueueSend(discoveryResults,&result,portMAX_DELAY);
  }
}

void setupDiscovery(){
  discoveryRequests=xQueueCreate(1,sizeof(DiscoveryRequest));
  discoveryResults=xQueueCreate(1,sizeof(DiscoveryResult));
  if(!discoveryRequests || !discoveryResults ||
     xTaskCreate(workerDiscovery,"ble-discovery",4096,nullptr,1,nullptr)!=pdPASS){
    Serial.println("[BLE] no se pudo reservar la tarea de descubrimiento");
    return;
  }
  discoveryReady=true;
}

void applyDiscoveryResult(){
  if(!discoveryReady)return;
  DiscoveryResult result{};
  if(xQueueReceive(discoveryResults,&result,0)!=pdTRUE)return;
  discoveryBusy=false;
  if(result.slot==NUM_NODES){
    bDiscoveryPending=false;
    bWrite=result.rx;
    bConnected=result.rx && bClient->isConnected();
    if(bConnected){
      portENTER_CRITICAL(&baseMux);bases[1].generation++;portEXIT_CRITICAL(&baseMux);
    }else bRetryAt=millis()+4000;
    Serial.printf("[BLE B] suscrito=%u descubrimiento=%d\n",unsigned(bConnected.load()),result.status);
    return;
  }
  auto& node=nodes[result.slot];
  node.rx=result.rx;
  node.connected=result.rx && node.client->isConnected();
  node.pending=false;
  if(node.connected){
    node.failures=0;
    node.lastHeard=millis();
  }else{
    if(node.failures<4)++node.failures;
    node.retryAt=millis()+(800u<<node.failures)+result.slot*350u;
    markOffline(result.slot);
  }
  Serial.printf("[N%u] suscrito=%u descubrimiento=%d\n",result.slot+1u,unsigned(node.connected.load()),result.status);
}

void serviceDiscovery(bool restricted){
  if(!discoveryReady)return;
  static uint32_t nextScan=0;
  static uint8_t cursor=0;
  auto* scan=NimBLEDevice::getScan();
  if(discoveryBusy || restricted){
    if(scan->isScanning())scan->stop();
    return;
  }
  const uint32_t now=millis();
  bool search=false;
  for(uint8_t offset=0;offset<=NUM_NODES;++offset){
    const uint8_t slot=(cursor+offset)%(NUM_NODES+1);
    const bool bridge=slot==NUM_NODES;
    if(bridge && !FMR_ENABLE_BASE_B)continue;
    if(bridge?bConnected.load():nodes[slot].connected.load())continue;
    if(int32_t(now-(bridge?bRetryAt.load():nodes[slot].retryAt.load()))<0)continue;
    search=true;
    DiscoveryRequest work{};
    portENTER_CRITICAL(&advertiseMux);
    bool found=bridge?bFound:nodes[slot].found;
    if(found){
      work.address=bridge?bAddress:nodes[slot].address;
      if(bridge){bFound=false;bDiscoveryPending=true;}
      else{nodes[slot].found=false;nodes[slot].pending=true;}
    }
    portEXIT_CRITICAL(&advertiseMux);
    if(!found)continue;
    if(scan->isScanning())scan->stop();
    work.slot=slot;
    if(bridge)xQueueReset(bPacketQ);
    else work.session=beginNodeSession(slot);
    cursor=(slot+1)%(NUM_NODES+1);
    discoveryBusy=true;
    xQueueSend(discoveryRequests,&work,0);
    return;
  }
  if(!search){
    if(scan->isScanning())scan->stop();
  }else if(!scan->isScanning() && int32_t(now-nextScan)>=0){
    nextScan=now+2500;
    scan->start(1600,false);
  }
}
