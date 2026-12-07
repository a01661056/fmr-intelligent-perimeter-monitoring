/**
  ******************************************************************************
  * File Name          : app_freertos.c
  * Description        : FreeRTOS applicative file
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

/* User-code excerpt from StartRadarTask in FMR Full V7. The generated task declaration and wrapper are omitted. */

  (void)argument;
  FMR_RadarStartRx();
  for (;;)
  {
    FMR_RadarProcessRx();
    if (osThreadFlagsWait(FMR_RADAR_RX_FLAG, osFlagsWaitAny, osWaitForever) != FMR_RADAR_RX_FLAG)
    {
      Error_Handler();
    }
  }
