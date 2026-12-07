/*
  FMR-UART v1.0  |  parser y constructor de tramas (CRC-8/ATM)

  Sin dependencias de Arduino: compila igual en el ESP32 y en una PC (para probarlo).
  Se usa el MISMO archivo en el ESP32 de Base A y en el de Base B.

  Trama:  $<CUERPO>*<CRC8>\n
    - '$' (0x24) inicio, '*' (0x2A) separador, '\n' = un solo byte LF (0x0A). Nada de \r ni \0.
    - CRC-8/ATM: poli 0x07, init 0x00, sin reflexion, xorout 0x00.
      Se calcula SOLO sobre el CUERPO y se escribe con 2 hex MAYUSCULAS.
    - Maximo 128 bytes por trama completa (incluye '$' y LF).
    - Hexadecimal siempre en MAYUSCULAS (IDs, UID, CRC).

  Cuerpos (orden obligatorio):
    R,<base>,<mask>[,<x>,<y>,<v>]...      radar   (3 enteros por cada bit activo de mask)
    M,<base>,<rms>                        sonido  (0..4095)
    E,<base>,<eventId>,<phase>,<value>    evento acustico
    N,<base>,<uid_o_guion>                NFC (8, 14 o 20 hex; '-' = sin tarjeta)
    H,<base>,1,<bootId>,<uptimeS>,<enabled>,<faults>
    C,<base>,<cmdId>,<action>             ESP32 -> STM32   (R0 R1 M0 M1 N0 N1)
    A,<base>,<cmdId>,<result>             STM32 -> ESP32
*/
#ifndef FMR_INTEGRATION_FMR_UART_H
#define FMR_INTEGRATION_FMR_UART_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

#define FMR_UART_MAX_FRAME 128
#define FMR_MAX_TOKENS     12     // R con 3 objetivos: tipo, base, mask + 9 enteros

enum FmrResult : uint8_t {
  FMR_PENDING = 0,    // todavia no hay trama completa
  FMR_OK,             // trama valida: el mensaje esta en 'out'
  FMR_ERR_OVERFLOW,   // mas de 128 bytes
  FMR_ERR_FORMAT,     // sin '*XX', caracteres no validos, trama interrumpida por otro '$'
  FMR_ERR_CRC,        // el CRC no coincide
  FMR_ERR_FIELDS      // CRC bien, pero tipo/campos/rangos invalidos
};

struct FmrTarget { uint8_t slot; int16_t x, y, v; };   // slot 1..3; x,y en mm; v en cm/s

struct FmrMsg {
  char type;                      // 'R' 'M' 'T' 'E' 'N' 'H' 'C' 'A' 'K'
  char base;                      // 'A' o 'B'
  uint8_t mask, nTargets;         // R
  FmrTarget t[3];
  uint16_t rms;                   // M
  uint16_t highRmsX10, lowRmsX10;  // T
  uint16_t eventId;               // E
  uint8_t phase;
  uint32_t value;
  char uid[21];                   // N (vacio si no hay tarjeta)
  bool cardPresent;
  uint8_t protocol;               // H
  uint16_t bootId;
  uint8_t calibrationState;       // K: 0 running, 1 success, 2 failed
  bool calibrationValid;
  uint16_t ambientRmsX10;
  uint32_t uptimeS;
  uint8_t enabled, faults;
  uint32_t cmdId;                 // C y A
  char cmdIdStr[9];
  char action[3];                 // C
  uint8_t result;                 // A
};

struct FmrStats { uint32_t ok, crcErr, fmtErr, fieldErr, overflow; };

// ---------------------------------------------------------------- CRC-8/ATM
inline uint8_t fmrCrc8(const char* s, size_t n) {
  uint8_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint8_t)s[i];
    for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
  }
  return c;
}

// ---------------------------------------------------------------- utilidades internas
namespace fmr_detail {

inline bool isUpHex(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); }
inline int  hexVal(char c)  { return c <= '9' ? c - '0' : c - 'A' + 10; }

// Exactamente n digitos hex MAYUSCULOS.
inline bool parseHexFixed(const char* s, int n, uint32_t& out) {
  if ((int)strlen(s) != n) return false;
  uint32_t v = 0;
  for (int i = 0; i < n; i++) {
    if (!isUpHex(s[i])) return false;
    v = (v << 4) | (uint32_t)hexVal(s[i]);
  }
  out = v;
  return true;
}

// Decimal sin signo, solo digitos, 1..10 caracteres, <= maxv.
inline bool parseUDec(const char* s, uint32_t maxv, uint32_t& out) {
  size_t n = strlen(s);
  if (n == 0 || n > 10) return false;
  uint64_t v = 0;
  for (size_t i = 0; i < n; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (uint64_t)(s[i] - '0');
  }
  if (v > maxv) return false;
  out = (uint32_t)v;
  return true;
}

// K carries exactly one fractional decimal in ADC RMS counts.
inline bool parseRmsTenths(char* value, uint16_t& out) {
  char* dot = strchr(value, '.');
  if (!dot || dot == value || dot - value > 4 ||
      dot[1] < '0' || dot[1] > '9' || dot[2] != 0) return false;
  *dot = 0;
  uint32_t whole;
  if (!parseUDec(value, 4095, whole)) return false;
  uint32_t tenths = whole * 10 + (dot[1] - '0');
  if (tenths > 40950) return false;
  out = static_cast<uint16_t>(tenths);
  return true;
}

inline bool isCalibrationAction(const char* action) { return strcmp(action, "MC") == 0; }

// Entero con signo en -32768..32767 ('-' opcional, sin '+').
inline bool parseI16(const char* s, int16_t& out) {
  bool neg = false;
  if (*s == '-') { neg = true; s++; }
  uint32_t m;
  if (!parseUDec(s, neg ? 32768u : 32767u, m)) return false;
  out = neg ? (int16_t)(-(int32_t)m) : (int16_t)m;
  return true;
}

// Parte 'body' en campos separados por coma (modifica body). Devuelve cuantos, o -1 si sobran.
inline int split(char* body, char* tok[], int maxTok) {
  int n = 0;
  tok[n++] = body;
  for (char* p = body; *p; p++) {
    if (*p == ',') {
      *p = 0;
      if (n >= maxTok) return -1;
      tok[n++] = p + 1;
    }
  }
  return n;
}

inline bool parseBody(char* body, FmrMsg& m) {
  char* tk[FMR_MAX_TOKENS];
  int n = split(body, tk, FMR_MAX_TOKENS);
  if (n < 3) return false;

  memset(&m, 0, sizeof(m));
  if (strlen(tk[0]) != 1) return false;
  m.type = tk[0][0];
  if (strlen(tk[1]) != 1 || (tk[1][0] != 'A' && tk[1][0] != 'B')) return false;
  m.base = tk[1][0];

  uint32_t v;
  switch (m.type) {

    case 'R': {
      if (!parseUDec(tk[2], 7, v)) return false;
      m.mask = (uint8_t)v;
      int bits = ((v & 1) ? 1 : 0) + ((v & 2) ? 1 : 0) + ((v & 4) ? 1 : 0);
      if (n != 3 + 3 * bits) return false;
      int idx = 3;
      for (int slot = 0; slot < 3; slot++) {
        if (!(m.mask & (1 << slot))) continue;
        FmrTarget& t = m.t[m.nTargets++];
        t.slot = (uint8_t)(slot + 1);
        if (!parseI16(tk[idx], t.x) || !parseI16(tk[idx + 1], t.y) || !parseI16(tk[idx + 2], t.v)) return false;
        idx += 3;
      }
      return true;
    }

    case 'M':
      if (n != 3 || !parseUDec(tk[2], 4095, v)) return false;
      m.rms = (uint16_t)v;
      return true;

    case 'T':
      if (n != 4 || !parseUDec(tk[2], 40950, v)) return false;
      m.highRmsX10 = (uint16_t)v;
      if (!parseUDec(tk[3], m.highRmsX10, v)) return false;
      m.lowRmsX10 = (uint16_t)v;
      return true;

    case 'E':
      if (n != 5) return false;
      if (!parseHexFixed(tk[2], 4, v)) return false;
      m.eventId = (uint16_t)v;
      if (!parseUDec(tk[3], 1, v)) return false;
      m.phase = (uint8_t)v;
      if (!parseUDec(tk[4], 0xFFFFFFFFu, v)) return false;
      if (m.phase == 1 && v > 4095) return false;
      m.value = v;
      return true;

    case 'N': {
      if (n != 3) return false;
      if (strcmp(tk[2], "-") == 0) { m.cardPresent = false; m.uid[0] = 0; return true; }
      size_t L = strlen(tk[2]);
      if (L != 8 && L != 14 && L != 20) return false;
      for (size_t i = 0; i < L; i++) if (!isUpHex(tk[2][i])) return false;
      memcpy(m.uid, tk[2], L + 1);
      m.cardPresent = true;
      return true;
    }

    case 'H':
      if (n != 7) return false;
      if (strcmp(tk[2], "1") != 0 && strcmp(tk[2], "2") != 0) return false;
      m.protocol = uint8_t(tk[2][0] - '0');
      if (!parseHexFixed(tk[3], 4, v)) return false;
      m.bootId = (uint16_t)v;
      if (!parseUDec(tk[4], 0xFFFFFFFFu, v)) return false;
      m.uptimeS = v;
      if (!parseUDec(tk[5], 7, v)) return false;
      m.enabled = (uint8_t)v;
      if (!parseUDec(tk[6], 15, v)) return false;
      m.faults = (uint8_t)v;
      return true;

    case 'K': {
      if (n != 7 || !parseHexFixed(tk[2], 8, m.cmdId) || !parseUDec(tk[3], 2, v)) return false;
      m.calibrationState = uint8_t(v);
      if (strcmp(tk[4], "-") == 0 && strcmp(tk[5], "-") == 0 && strcmp(tk[6], "-") == 0)
        return m.calibrationState != 1;
      m.calibrationValid = parseRmsTenths(tk[4], m.ambientRmsX10) &&
        parseRmsTenths(tk[5], m.highRmsX10) && parseRmsTenths(tk[6], m.lowRmsX10) &&
        m.lowRmsX10 <= m.highRmsX10;
      return m.calibrationValid;
    }

    case 'C': {
      if (n != 4) return false;
      if (!parseHexFixed(tk[2], 8, v)) return false;
      m.cmdId = v;
      memcpy(m.cmdIdStr, tk[2], 9);
      if (strlen(tk[3]) != 2) return false;
      if (isCalibrationAction(tk[3])) {
        if (m.cmdId == 0) return false;
      } else if (!strchr("RMN", tk[3][0]) || (tk[3][1] != '0' && tk[3][1] != '1')) {
        return false;
      }
      memcpy(m.action, tk[3], 3);
      return true;
    }

    case 'A':
      if (n != 4) return false;
      if (!parseHexFixed(tk[2], 8, v)) return false;
      m.cmdId = v;
      memcpy(m.cmdIdStr, tk[2], 9);
      if (!parseUDec(tk[3], 1, v)) return false;
      m.result = (uint8_t)v;
      return true;

    default:
      return false;
  }
}

}  // namespace fmr_detail

// ---------------------------------------------------------------- parser byte a byte
// Se alimenta con CUALQUIER troceado del flujo UART: media trama, varias tramas, basura...
struct FmrParser {
  char buf[FMR_UART_MAX_FRAME];   // guarda '$' + cuerpo + '*' + CRC (el LF no se guarda)
  uint8_t len;
  bool active;
  FmrStats stats;

  FmrParser() { reset(); memset(&stats, 0, sizeof(stats)); }
  void reset() { len = 0; active = false; }

  FmrResult feed(uint8_t b, FmrMsg& out) {
    if (b == '$') {                         // un '$' siempre reinicia (resincronizacion)
      FmrResult r = FMR_PENDING;
      if (active) { stats.fmtErr++; r = FMR_ERR_FORMAT; }   // la trama anterior quedo cortada
      len = 0;
      buf[len++] = '$';
      active = true;
      return r;
    }
    if (!active) return FMR_PENDING;        // basura antes del primer '$'
    if (b == '\n') return finish(out);
    if (len >= FMR_UART_MAX_FRAME - 1) {    // ya no cabria el LF dentro de 128 bytes
      stats.overflow++;
      reset();
      return FMR_ERR_OVERFLOW;
    }
    buf[len++] = (char)b;
    return FMR_PENDING;
  }

private:
  FmrResult finish(FmrMsg& out) {
    active = false;
    // minimo: '$' + 1 caracter de cuerpo + '*' + 2 hex
    if (len < 5 || buf[len - 3] != '*' ||
        !fmr_detail::isUpHex(buf[len - 2]) || !fmr_detail::isUpHex(buf[len - 1])) {
      stats.fmtErr++;
      return FMR_ERR_FORMAT;
    }
    size_t bodyLen = (size_t)len - 4;
    for (size_t i = 0; i < bodyLen; i++) {                    // solo ASCII imprimible, sin espacios
      unsigned char c = (unsigned char)buf[1 + i];
      if (c < 0x21 || c > 0x7E) { stats.fmtErr++; return FMR_ERR_FORMAT; }
    }
    uint8_t rx = (uint8_t)(fmr_detail::hexVal(buf[len - 2]) * 16 + fmr_detail::hexVal(buf[len - 1]));
    if (fmrCrc8(buf + 1, bodyLen) != rx) { stats.crcErr++; return FMR_ERR_CRC; }

    char tmp[FMR_UART_MAX_FRAME];
    memcpy(tmp, buf + 1, bodyLen);
    tmp[bodyLen] = 0;
    if (!fmr_detail::parseBody(tmp, out)) { stats.fieldErr++; return FMR_ERR_FIELDS; }
    stats.ok++;
    return FMR_OK;
  }
};

// ---------------------------------------------------------------- constructor de tramas (TX)
// Arma "$<body>*<CRC>\n" en 'out' (con NUL al final para imprimir). Devuelve los bytes de la
// trama (sin contar el NUL) o 0 si no cabe en 128 bytes / en 'outSize'.
inline size_t fmrBuildFrame(const char* body, char* out, size_t outSize) {
  size_t n = strlen(body);
  if (n + 5 > FMR_UART_MAX_FRAME || n + 6 > outSize) return 0;
  static const char H[] = "0123456789ABCDEF";
  uint8_t c = fmrCrc8(body, n);
  out[0] = '$';
  memcpy(out + 1, body, n);
  out[n + 1] = '*';
  out[n + 2] = H[c >> 4];
  out[n + 3] = H[c & 15];
  out[n + 4] = '\n';
  out[n + 5] = 0;
  return n + 5;
}

// Comando ESP32 -> STM32:  $C,<base>,<cmdId>,<action>*CRC\n
inline size_t fmrBuildCommand(char base, uint32_t cmdId, const char* action, char* out, size_t outSize) {
  char body[48];
  snprintf(body, sizeof(body), "C,%c,%08lX,%s", base, (unsigned long)cmdId, action);
  return fmrBuildFrame(body, out, outSize);
}

#endif // FMR_INTEGRATION_FMR_UART_H
