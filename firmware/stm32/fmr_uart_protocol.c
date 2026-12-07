/* Source excerpt from Base A, fmr_uart_protocol.c. Full V7.
 * Context and dependencies are omitted. See README.md.
 */

uint8_t FMR_UartCrc(const char *body, size_t length)
{
  uint8_t crc = 0U;
  while (length-- != 0U)
  {
    crc ^= (uint8_t)*body++;
    for (unsigned bit = 0U; bit < 8U; ++bit)
    {
      crc = (uint8_t)((crc << 1) ^ ((crc & 0x80U) != 0U ? 0x07U : 0U));
    }
  }
  return crc;
}

/* Excerpt boundary: intervening source omitted. */

void FMR_UartExpireCommands(FMR_UartCommandCache *cache, uint32_t now, uint32_t ttl)
{
  while (cache->used != 0U)
  {
    unsigned oldest = (cache->next + FMR_UART_COMMAND_CAPACITY - cache->used) %
                      FMR_UART_COMMAND_CAPACITY;
    if (now - cache->entries[oldest].received_at < ttl) return;
    --cache->used;
  }
}

bool FMR_UartLookupCommand(const FMR_UartCommandCache *cache, uint32_t id,
                           bool *result, FMR_UartCalibration *calibration)
{
  for (unsigned age = 1U; age <= cache->used; ++age)
  {
    unsigned slot = (cache->next + FMR_UART_COMMAND_CAPACITY - age) %
                    FMR_UART_COMMAND_CAPACITY;
    if (cache->entries[slot].id == id)
    {
      *result = (cache->successful & (UINT32_C(1) << slot)) != 0U;
      if (calibration != NULL) *calibration = cache->entries[slot].calibration;
      return true;
    }
  }
  return false;
}

bool FMR_UartRememberCommand(FMR_UartCommandCache *cache, uint32_t id, uint32_t now,
                             bool result, FMR_UartCalibration calibration)
{
  unsigned slot = cache->next;
  uint32_t result_bit = UINT32_C(1) << slot;
  cache->entries[slot] = (FMR_UartCommandEntry){.id = id, .received_at = now,
                                              .calibration = calibration};
  cache->successful = (cache->successful & ~result_bit) | (result ? result_bit : 0U);
  cache->next = (slot + 1U) % FMR_UART_COMMAND_CAPACITY;
  bool evicted = cache->used == FMR_UART_COMMAND_CAPACITY;
  if (!evicted) ++cache->used;
  return evicted;
}

bool FMR_UartApplyCommand(FMR_UartCommandCache *cache, const FMR_UartCommand *command,
                          uint32_t now, uint32_t ttl, uint8_t *enabled,
                          bool *duplicate, bool *evicted)
{
  *evicted = false;
  FMR_UartExpireCommands(cache, now, ttl);
  bool known_result;
  *duplicate = FMR_UartLookupCommand(cache, command->id, &known_result, NULL);
  if (*duplicate) return known_result;
  if (command->recalibrate) return false; /* AudioTask owns asynchronous commands. */
  bool applied = command->sensor != 0U;
  if (applied)
  {
    if (command->enable) *enabled |= command->sensor;
    else *enabled &= (uint8_t)~command->sensor;
  }
  *evicted = FMR_UartRememberCommand(cache, command->id, now, applied, (FMR_UartCalibration){0});
  return applied;
}

static char *Begin(char *out, char type, char base)
{
  *out++ = '$';
  *out++ = type;
  *out++ = ',';
  *out++ = base;
  *out++ = ',';
  return out;
}

static char *Decimal(char *out, uint32_t value)
{
  char digits[10];
  size_t count = 0U;
  do
  {
    digits[count++] = (char)('0' + value % 10U);
    value /= 10U;
  } while (value != 0U);
  while (count != 0U) *out++ = digits[--count];
  return out;
}

static char *SignedDecimal(char *out, int16_t value)
{
  *out++ = ',';
  if (value < 0)
  {
    *out++ = '-';
    return Decimal(out, (uint32_t)(-(int32_t)value));
  }
  return Decimal(out, (uint32_t)value);
}

static char *Hex(char *out, uint32_t value, unsigned digits)
{
  for (unsigned remaining = digits; remaining != 0U; --remaining)
  {
    *out++ = hex[(value >> (4U * (remaining - 1U))) & 0xFU];
  }
  return out;
}

static size_t End(char *frame, char *out)
{
  uint8_t crc = FMR_UartCrc(frame + 1, (size_t)(out - frame - 1));
  *out++ = '*';
  out = Hex(out, crc, 2U);
  *out++ = '\n';
  return (size_t)(out - frame);
}

size_t FMR_UartEncodeRadar(char *out, char base, uint8_t mask, const FMR_UartTarget targets[3])
{
  if (mask > 7U) return 0U;
  char *body = Decimal(Begin(out, 'R', base), mask);
  for (unsigned i = 0U; i < 3U; ++i)
  {
    if ((mask & (1U << i)) == 0U) continue;
    body = SignedDecimal(body, targets[i].x_mm);
    body = SignedDecimal(body, targets[i].y_mm);
    body = SignedDecimal(body, targets[i].speed_cm_s);
  }
  return End(out, body);
}

size_t FMR_UartEncodeAudio(char *out, char base, uint16_t rms)
{
  if (rms > 4095U) return 0U;
  return End(out, Decimal(Begin(out, 'M', base), rms));
}

size_t FMR_UartEncodeThresholds(char *out, char base, uint16_t high_x10, uint16_t low_x10)
{
  if (high_x10 > 40950U || low_x10 > high_x10) return 0U;
  char *body = Decimal(Begin(out, 'T', base), high_x10);
  *body++ = ',';
  return End(out, Decimal(body, low_x10));
}

size_t FMR_UartEncodeNfc(char *out, char base, const uint8_t *uid, size_t length)
{
  if (length != 0U && length != 4U && length != 7U && length != 10U) return 0U;
  char *body = Begin(out, 'N', base);
  if (length == 0U) *body++ = '-';
  for (size_t i = 0U; i < length; ++i) body = Hex(body, uid[i], 2U);
  return End(out, body);
}

size_t FMR_UartEncodeHealth(char *out, char base, uint16_t boot_id, uint32_t uptime,
                            uint8_t enabled, uint8_t faults)
{
  if (enabled > 7U || faults > 15U) return 0U;
  char *body = Begin(out, 'H', base);
  *body++ = '0' + FMR_UART_PROTOCOL_VERSION;
  *body++ = ',';
  body = Hex(body, boot_id, 4U);
  *body++ = ',';
  body = Decimal(body, uptime);
  *body++ = ',';
  body = Decimal(body, enabled);
  *body++ = ',';
  return End(out, Decimal(body, faults));
}

size_t FMR_UartEncodeAck(char *out, char base, uint32_t id, bool result)
{
  char *body = Hex(Begin(out, 'A', base), id, 8U);
  *body++ = ',';
  *body++ = result ? '1' : '0';
  return End(out, body);
}

static char *CalibrationValue(char *out, bool valid, uint16_t x10)
{
  *out++ = ',';
  if (!valid)
  {
    *out++ = '-';
    return out;
  }
  out = Decimal(out, x10 / 10U);
  *out++ = '.';
  *out++ = (char)('0' + x10 % 10U);
  return out;
}

size_t FMR_UartEncodeCalibration(char *out, char base, uint32_t id, FMR_UartCalibration calibration)
{
  if ((base != 'A' && base != 'B') || calibration.state > FMR_UART_CAL_FAILED ||
      (!calibration.valid && calibration.state == FMR_UART_CAL_OK) ||
      (calibration.valid && (calibration.ambient_x10 > 40950U || calibration.on_x10 > 40950U ||
                             calibration.off_x10 > calibration.on_x10))) return 0U;
  char *body = Hex(Begin(out, 'K', base), id, 8U);
  *body++ = ',';
  *body++ = (char)('0' + calibration.state);
  body = CalibrationValue(body, calibration.valid, calibration.ambient_x10);
  body = CalibrationValue(body, calibration.valid, calibration.on_x10);
  return End(out, CalibrationValue(body, calibration.valid, calibration.off_x10));
}

size_t FMR_UartEncodeEvent(char *out, char base, uint16_t id, bool active, uint32_t value)
{
  if (active && value > 4095U) return 0U;
  char *body = Hex(Begin(out, 'E', base), id, 4U);
  *body++ = ',';
  *body++ = active ? '1' : '0';
  *body++ = ',';
  return End(out, Decimal(body, value));
}
