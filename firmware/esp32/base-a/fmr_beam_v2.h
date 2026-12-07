#pragma once

#include "fmr_pattern_v2.h"
#include <stdio.h>

constexpr uint8_t FMR_BEAM_EVENT = 0xD2;
constexpr uint8_t FMR_BEAM_RESOLVE = 0xD3;
constexpr uint8_t FMR_BEAM_EVENT_ACK = 0xD4;
constexpr uint8_t FMR_BEAM_STATE = 0xD5;
constexpr uint8_t FMR_BEAM_UNKNOWN_PHASE = 3;
constexpr uint8_t FMR_BEAM_LASER_OFF_PHASE = 4;

inline const char* fmrBeamPhaseField(uint8_t phase) {
  constexpr const char* fields[]={"clearAt","startAt","resolvedAt","unknownAt","laserOffAt"};
  return phase<=FMR_BEAM_LASER_OFF_PHASE?fields[phase]:nullptr;
}

struct FmrBeamToken { uint32_t boot=0, sequence=0; };
struct FmrBeamEvent { FmrBeamToken token; uint32_t age=0; uint8_t node=0, phase=0; };
inline bool sameBeamPhase(const FmrBeamEvent& a,const FmrBeamEvent& b){
  return a.node==b.node && a.token.boot==b.token.boot && a.token.sequence==b.token.sequence && a.phase==b.phase;
}

struct FmrBeamState {
  uint32_t revision=0, remoteToken=0;
  uint8_t remote=0, effective=0, source=0, flags=0;
};

inline uint32_t fmrReadU32(const uint8_t* in) {
  return uint32_t(in[0]) | uint32_t(in[1]) << 8 | uint32_t(in[2]) << 16 | uint32_t(in[3]) << 24;
}

inline bool fmrHasBeamV2(const char* frame,size_t len,uint8_t node) {
  return len==8 && fmrNodeV2Version(frame,5,node) &&
    frame[5]==',' && frame[6]=='0' && frame[7]=='7';
}

inline bool fmrDecodeBeamEvent(const uint8_t* frame,size_t len,uint8_t node,FmrBeamEvent& out) {
  if(len!=15||frame[0]!=FMR_BEAM_EVENT||frame[1]!=node||!fmrBeamPhaseField(frame[10]))return false;
  out.token={fmrReadU32(frame+2),fmrReadU32(frame+6)};
  out.age=fmrReadU32(frame+11);
  out.node=node;
  out.phase=frame[10];
  return out.token.boot && out.token.sequence;
}

inline bool fmrDecodeBeamState(const uint8_t* frame,size_t len,uint8_t node,FmrBeamState& out) {
  if(len!=14||frame[0]!=FMR_BEAM_STATE||frame[1]!=node||frame[6]>8||frame[7]>8||
      frame[8]>2||(frame[9]&0xF0))return false;
  out.revision=fmrReadU32(frame+2);
  out.remote=frame[6];out.effective=frame[7];out.source=frame[8];out.flags=frame[9];
  out.remoteToken=fmrReadU32(frame+10);
  return (bool(out.remote)==bool(out.remoteToken)) &&
    (out.source!=2 || out.effective==8) && (out.source!=0 || out.effective==0) &&
    (out.source!=1 || (out.effective && out.effective==out.remote));
}

inline void fmrEncodeBeamAck(const FmrBeamEvent& event,uint8_t (&out)[10]) {
  out[0]=FMR_BEAM_EVENT_ACK;
  fmrPutLe(out+1,event.token.boot,4);
  fmrPutLe(out+5,event.token.sequence,4);
  out[9]=event.phase;
}

inline void fmrEncodeBeamResolve(uint32_t cmdId,const FmrBeamToken& token,uint8_t (&out)[13]) {
  out[0]=FMR_BEAM_RESOLVE;
  fmrPutLe(out+1,cmdId,4);
  fmrPutLe(out+5,token.boot,4);
  fmrPutLe(out+9,token.sequence,4);
}

inline void fmrBeamEventKey(const FmrBeamEvent& event,char (&out)[32]) {
  snprintf(out,sizeof out,"beam_nodo%u_%08lX_%lu",event.node,
    (unsigned long)event.token.boot,(unsigned long)event.token.sequence);
}
