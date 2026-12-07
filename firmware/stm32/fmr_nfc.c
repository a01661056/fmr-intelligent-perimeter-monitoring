/* Source excerpt from Base A, fmr_nfc.c. Full V7.
 * Context and dependencies are omitted. See README.md.
 */

/* NXP UM0701-02: keep NSS low through oscillator wake-up and the
   entire write. No clocks are sent during the RTOS wake-up delay. */
static bool Nfc_Write(const uint8_t *bytes, uint16_t size)
{
  HAL_GPIO_WritePin(NFC_CS_GPIO_Port, NFC_CS_Pin, GPIO_PIN_RESET);
  Nfc_Delay(PN532_WAKE_MS);
  HAL_StatusTypeDef result = HAL_SPI_Transmit(&hspi3, bytes, size, PN532_SPI_MS);
  HAL_GPIO_WritePin(NFC_CS_GPIO_Port, NFC_CS_Pin, GPIO_PIN_SET);
  if (result == HAL_OK) return true;
  transfer_status = result;
  transfer_error = HAL_SPI_GetError(&hspi3);
  return false;
}

static bool Nfc_Exchange(const uint8_t *tx, uint8_t *rx, uint16_t size)
{
  HAL_StatusTypeDef result = HAL_SPI_TransmitReceive(&hspi3, tx, rx, size, PN532_SPI_MS);
  if (result == HAL_OK) return true;
  transfer_status = result;
  transfer_error = HAL_SPI_GetError(&hspi3);
  return false;
}

/* Excerpt boundary: intervening source omitted. */

static bool Nfc_DecodeTags(FMR_NfcStats *stats)
{
  if (rx_length < 3U || rx_body[2] > FMR_NFC_MAX_TAGS)
  {
    return false;
  }
  uint8_t count = rx_body[2];
  uint8_t offset = 3U;
  for (uint8_t i = 0U; i < count; i++)
  {
    /* Tg, SENS_RES (2 bytes), SEL_RES, then NFCID length and UID. */
    if ((uint32_t)offset + 5U > rx_length || rx_body[offset] != i + 1U)
    {
      return false;
    }
    uint8_t len = rx_body[offset + 4U];
    offset += 5U;
    if ((len != 4U && len != 7U && len != 10U) || (uint32_t)offset + len > rx_length)
    {
      return false;
    }
    stats->tags[i].length = len;
    memcpy(stats->tags[i].bytes, &rx_body[offset], len);
    offset += len;
  }
  stats->tag_count = count;
  return offset == rx_length;
}

static FMR_NfcState Nfc_PollTags(FMR_NfcStats *stats)
{
  static const uint8_t field_on[] = {0x01U, 0x03U};
  static const uint8_t field_off[] = {0x01U, 0x00U};
  static const uint8_t iso_a[] = {FMR_NFC_MAX_TAGS, 0x00U};
  FMR_NfcState result = Nfc_CommandNoData(PN532_RF_CONFIGURATION, field_on, sizeof(field_on));
  if (result != FMR_NFC_OK)
  {
    return result;
  }
  /* Let a card power up before the selection request. */
  Nfc_Delay(5U);
  result = Nfc_Command(PN532_IN_LIST_PASSIVE_TARGET, iso_a, sizeof(iso_a));
  if (result == FMR_NFC_OK && !Nfc_DecodeTags(stats))
  {
    result = FMR_NFC_BAD_RESPONSE;
  }
  if (result != FMR_NFC_OK)
  {
    return result;
  }
  /* Power-cycle the RF field between polls so the next scan can reselect a
     card still present and detect a card that has actually left the field. */
  return Nfc_CommandNoData(PN532_RF_CONFIGURATION, field_off, sizeof(field_off));
}
