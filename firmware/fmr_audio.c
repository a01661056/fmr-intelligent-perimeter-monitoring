/* Source excerpt from Base A, fmr_audio.c. Full V7.
 * Context and dependencies are omitted. See README.md.
 */

static uint32_t Audio_DmaPosition(void)
{
  /* CDAR advances after each destination burst, here one halfword. */
  uintptr_t offset = (uintptr_t)hadc4.DMA_Handle->Instance->CDAR - (uintptr_t)audio_dma;
  return (uint32_t)offset;
}

static bool Audio_Phase(uint32_t half, uint32_t *position)
{
  if (half == 0U)
  {
    return *position >= AUDIO_HALF_BYTES && *position < sizeof(audio_dma);
  }
  if (*position == sizeof(audio_dma))
  {
    *position = 0U; /* At the end of the block, before the list reloads. */
  }
  return *position < AUDIO_HALF_BYTES;
}

static bool Audio_CopyHalf(uint32_t half, uint32_t sequence, const FMR_AudioStats *stats)
{
  uint32_t start = HAL_GetTick();
  uint32_t before = Audio_DmaPosition();
  if (!Audio_Phase(half, &before) || irq_sequence != sequence)
  {
    return false;
  }

  /* Read from the DMA-owned SRAM into a task-owned copy, with IRQs enabled. */
  const volatile uint16_t *src = &audio_dma[half * AUDIO_HALF_SAMPLES];
  __DMB();
  for (uint32_t i = 0U; i < AUDIO_HALF_SAMPLES; i++)
  {
    audio_copy[i] = src[i];
  }
  __DMB();

  uint32_t after = Audio_DmaPosition();
  return Audio_Phase(half, &after) && after >= before && irq_sequence == sequence &&
         HAL_GetTick() - start < AUDIO_HALF_MS &&
         irq_adc_errors == stats->adc_errors && irq_dma_errors == stats->dma_errors;
}

/* Excerpt boundary: intervening source omitted. */

static void Audio_BlockReady(ADC_HandleTypeDef *adc, uint32_t half)
{
  if (adc == &hadc4)
  {
    uint32_t now = HAL_GetTick();
    uint32_t elapsed = now - irq_last_half_ms;
    irq_last_half_ms = now;
    /* Parity catches a missing half. Time also catches coalesced full turns
       which leave the half parity unchanged. Allow half a block of jitter. */
    uint32_t steps = elapsed > AUDIO_HALF_MS + AUDIO_HALF_MS / 2U
                     ? (elapsed + AUDIO_HALF_MS / 2U) / AUDIO_HALF_MS : 1U;
    if ((steps & 1U) != (uint32_t)(half == irq_expected_half)) ++steps;
    irq_sequence += steps;
    irq_expected_half = half ^ 1U;
    irq_half = half;
    (void)osThreadFlagsSet(AudioTaskHandle, AUDIO_READY_FLAG);
  }
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *adc)
{
  Audio_BlockReady(adc, 0U);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
  Audio_BlockReady(adc, 1U);
}
