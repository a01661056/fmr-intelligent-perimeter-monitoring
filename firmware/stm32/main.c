/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* User-code excerpt from the radar receive and decoding helpers in FMR Full V7. */

static void Radar_QueueByte(uint8_t byte)
{
  uint16_t write_index = radar_rx_write;
  uint16_t next = (write_index + 1U) & RADAR_RX_QUEUE_MASK;
  if (next == radar_rx_read)
  {
    radar_queue_drops++;
    radar_rx_gap = RADAR_RX_GAP;
    return;
  }

  radar_rx_queue[write_index] = radar_rx_gap | byte;
  radar_rx_gap = 0U;
  radar_rx_write = next;
}

static uint16_t Radar_ReadLE16(const uint8_t *bytes)
{
  return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8U));
}

static int16_t Radar_DecodeSigned(uint16_t raw)
{
  /* LD2450 uses sign and magnitude: bit 15 set means positive. */
  int16_t magnitude = (int16_t)(raw & 0x7FFFU);
  return (raw & 0x8000U) != 0U ? magnitude : -magnitude;
}

static uint16_t Radar_RadialMm(int16_t x_mm, int16_t y_mm)
{
  int32_t x = x_mm;
  int32_t y = y_mm;
  /* Each square fits in int32_t; add as unsigned even at the int16 limits. */
  uint32_t remainder = (uint32_t)(x * x) + (uint32_t)(y * y);
  uint32_t root = 0U;
  for (uint32_t bit = 1UL << 30U; bit != 0U; bit >>= 2U)
  {
    if (remainder >= root + bit)
    {
      remainder -= root + bit;
      root = (root >> 1U) + bit;
    }
    else
    {
      root >>= 1U;
    }
  }

  /* Round to nearest millimeter using n - floor(sqrt(n))^2. */
  return (uint16_t)(root + (remainder > root ? 1U : 0U));
}

static void Radar_DecodeFrame(const uint8_t *frame)
{
  for (size_t i = 0; i < RADAR_TARGET_COUNT; i++)
  {
    const uint8_t *slot = frame + RADAR_HEADER_SIZE + i * RADAR_TARGET_SIZE;
    uint16_t x = Radar_ReadLE16(slot);
    uint16_t y = Radar_ReadLE16(slot + 2U);
    uint16_t speed = Radar_ReadLE16(slot + 4U);
    uint16_t resolution = Radar_ReadLE16(slot + 6U);

    RadarTarget *target = &radar_work.targets[i];
    *target = (RadarTarget){
      .x_mm = Radar_DecodeSigned(x),
      .y_mm = Radar_DecodeSigned(y),
      .speed_cm_s = Radar_DecodeSigned(speed),
      .resolution_mm = resolution,
      .detected = (x | y | speed | resolution) != 0U
    };
    if (target->detected)
    {
      target->radial_mm = Radar_RadialMm(target->x_mm, target->y_mm);
    }
  }

  radar_work.last_frame_ms = HAL_GetTick();
}
