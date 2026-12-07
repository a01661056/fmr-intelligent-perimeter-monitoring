#ifndef FMR_INTEGRATION_FMR_TRANSPORT_H
#define FMR_INTEGRATION_FMR_TRANSPORT_H
#include "fmr_uart.h"
// Dos reconstrucciones intercaladas, orden estricto dentro de cada frame.
struct FmrAssembly {
  struct Slot { bool used=false; uint8_t id=0,next=0,count=0; uint16_t len=0; uint32_t at=0; char bytes[128]; } slots[2];
  uint32_t errors=0, timeouts=0;
  void reset() { for(auto& s:slots) s.used=false; }
  void expire(uint32_t now) { for(auto& s:slots) if(s.used && uint32_t(now-s.at)>1000) {s.used=false;timeouts++;} }
  bool feed(const uint8_t* p, size_t n, uint32_t now, FmrMsg& out, uint8_t& id) {
    expire(now);
    if(n<4 || n>20 || p[2]<1 || p[2]>8 || p[1]>=p[2]) {errors++;return false;}
    Slot* s=nullptr;
    for(auto& x:slots) if(x.used&&x.id==p[0]) s=&x;
    if(p[1]==0) {
      if(!s) for(auto& x:slots) if(!x.used) {s=&x;break;}
      if(!s) {errors++;return false;}
      s->used=true;s->id=p[0];s->next=0;s->count=p[2];s->len=0;s->at=now;
    }
    if(!s || s->next!=p[1] || s->count!=p[2] || s->len+n-3>128 ||
       (p[1]+1<p[2] && n!=20)) {if(s)s->used=false;errors++;return false;}
    memcpy(s->bytes+s->len,p+3,n-3);s->len+=n-3;s->next++;
    if(s->next!=s->count) return false;
    s->used=false;
    // Una sola trama completa, sin prefijo/sufijo; solo origen B y sentido STM->ESP.
    if(s->bytes[0]!='$' || s->bytes[s->len-1]!='\n') {errors++;return false;}
    FmrParser parser;int valid=0;
    for(size_t i=0;i<s->len;i++) {auto r=parser.feed(s->bytes[i],out);if(r==FMR_OK)valid++;else if(r!=FMR_PENDING){errors++;return false;}}
    if(valid!=1 || out.base!='B' || out.type=='C') {errors++;return false;}
    id=s->id;return true;
  }
};

#endif // FMR_INTEGRATION_FMR_TRANSPORT_H
