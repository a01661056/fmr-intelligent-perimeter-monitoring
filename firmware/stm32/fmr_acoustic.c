/* Source excerpt from Base A, fmr_acoustic.c. Full V7.
 * Context and dependencies are omitted. See README.md.
 */

static uint32_t Max(uint32_t a, uint32_t b)
{
  return a > b ? a : b;
}

static uint16_t Threshold(uint16_t ambient_x10, uint32_t factor_x10)
{
  uint32_t value = ((uint32_t)ambient_x10 * factor_x10 + 5U) / 10U;
  return (uint16_t)(value > ADC_MAX * 10U ? ADC_MAX * 10U : value);
}

static uint32_t SqrtFloor(uint32_t value)
{
  uint32_t root = 0U;
  for (uint32_t bit = UINT32_C(1) << 30; bit != 0U; bit >>= 2U)
  {
    if (value >= root + bit)
    {
      value -= root + bit;
      root = (root >> 1U) + bit;
    }
    else
    {
      root >>= 1U;
    }
  }
  return root;
}

static uint32_t RmsX20Floor(const FMR_AcousticMoments *moments)
{
  uint32_t n = moments->count;
  /* AC variance = (n * sum(x^2) - sum(x)^2) / n^2. The 64-bit
     numerator and its scale factor fit even for 8000 full-scale samples. */
  uint64_t variance = n * moments->sum_sq - (uint64_t)moments->sum * moments->sum;
  return SqrtFloor((uint32_t)((variance * 400U) / (n * n)));
}

static uint16_t RmsX10(const FMR_AcousticMoments *moments)
{
  return (uint16_t)((RmsX20Floor(moments) + 1U) / 2U);
}

/* Excerpt boundary: intervening source omitted. */

static bool IsClipped(const FMR_AcousticMoments *moments)
{
  return moments->clipped * 100U > moments->count * MAX_CLIPPED_PERCENT;
}

static uint16_t Median(uint16_t *values, size_t count)
{
  for (size_t i = 1U; i < count; ++i)
  {
    uint16_t value = values[i];
    size_t pos = i;
    while (pos != 0U && value < values[pos - 1U])
    {
      values[pos] = values[pos - 1U];
      --pos;
    }
    values[pos] = value;
  }
  return (uint16_t)(((uint32_t)values[(count - 1U) / 2U] + values[count / 2U] + 1U) / 2U);
}

static uint16_t Deviation(uint16_t value, uint16_t center)
{
  return value >= center ? value - center : center - value;
}

void FMR_AcousticStartStabilization(FMR_Acoustic *model)
{
  model->report.calibration = FMR_ACOUSTIC_STABILIZING;
  model->report.detector = FMR_ACOUSTIC_CALIBRATION;
  model->report.failure = FMR_ACOUSTIC_NO_FAILURE;
  model->report.stabilization_windows_left = FMR_ACOUSTIC_STABILIZATION_WINDOWS;
}

static void FailCalibration(FMR_Acoustic *model, FMR_AcousticFailure reason)
{
  if (model->report.calibration == FMR_ACOUSTIC_CALIBRATING)
  {
    model->report.calibration = FMR_ACOUSTIC_FAILED;
    model->report.detector = model->report.thresholds_valid ? IdleState(model) : FMR_ACOUSTIC_DISABLED;
    model->consecutive = 0U;
    model->skip_detector_slice = model->slice.count != 0U;
    model->report.failure = reason;
  }
}

static void Calibrate(FMR_Acoustic *model, uint16_t rms)
{
  FMR_AcousticReport *report = &model->report;
  model->calibration_values[report->cal_windows++] = rms;
  if (report->cal_windows < FMR_ACOUSTIC_CAL_WINDOWS) return;

  memcpy(model->sort_values, model->calibration_values, sizeof(model->sort_values));
  report->median_x10 = Median(model->sort_values, FMR_ACOUSTIC_CAL_WINDOWS);
  for (size_t i = 0U; i < FMR_ACOUSTIC_CAL_WINDOWS; ++i)
  {
    model->sort_values[i] = Deviation(model->calibration_values[i], report->median_x10);
  }
  report->mad_x10 = Median(model->sort_values, FMR_ACOUSTIC_CAL_WINDOWS);
  uint32_t spread = Max(report->mad_x10, MAD_FLOOR_X10);
  for (size_t i = 0U; i < FMR_ACOUSTIC_CAL_WINDOWS; ++i)
  {
    uint16_t value = model->calibration_values[i];
    if (Deviation(value, report->median_x10) <= CAL_OUTLIER_MAD_MULTIPLIER * spread)
    {
      model->sort_values[report->cal_inliers++] = value;
    }
  }

  uint32_t mad_limit = Max(CAL_MAX_MAD_FLOOR_X10,
                          report->median_x10 / CAL_MAX_MAD_RATIO_DIVISOR);
  if (report->cal_inliers < MIN_CAL_INLIERS || report->mad_x10 > mad_limit)
  {
    /* Reuse the scratch array after rejection. Keep the original time order
       long enough to compare the first and second five-second intervals. */
    const size_t half = FMR_ACOUSTIC_CAL_WINDOWS / 2U;
    memcpy(model->sort_values, model->calibration_values, sizeof(model->sort_values));
    report->last_unstable = (FMR_AcousticUnstableStats){
      .mad_x10 = report->mad_x10,
      .mad_limit_x10 = (uint16_t)mad_limit,
      .first_half_x10 = Median(model->sort_values, half),
      .second_half_x10 = Median(model->sort_values + half, half),
      .inliers = report->cal_inliers,
      .available = true,
    };
    FailCalibration(model, FMR_ACOUSTIC_UNSTABLE);
    return;
  }

  report->ambient_x10 = Median(model->sort_values, report->cal_inliers);
  report->activation_x10 = Threshold(report->ambient_x10, FMR_ACOUSTIC_ON_FACTOR_X10);
  report->release_x10 = Threshold(report->ambient_x10, FMR_ACOUSTIC_OFF_FACTOR_X10);
  report->thresholds_valid = true;
  report->calibration = FMR_ACOUSTIC_VALID;
  report->detector = IdleState(model);
}

/* Excerpt boundary: intervening source omitted. */

static void Detect(FMR_Acoustic *model, uint16_t rms, FMR_AcousticEmit emit)
{
  FMR_AcousticReport *report = &model->report;
  if (report->detector == FMR_ACOUSTIC_IDLE || report->detector == FMR_ACOUSTIC_PENDING_START)
  {
    if (rms <= report->activation_x10)
    {
      model->consecutive = 0U;
      report->detector = FMR_ACOUSTIC_IDLE;
      return;
    }

    if (model->consecutive == 0U) model->peak_x10 = 0U;
    model->peak_x10 = (uint16_t)Max(model->peak_x10, rms);
    report->detector = FMR_ACOUSTIC_PENDING_START;
    if (++model->consecutive == START_SLICES)
    {
      FMR_AcousticEvent event = {
        .id = (uint16_t)model->next_id++,
        .active = true,
        .value = (model->peak_x10 + 5U) / 10U,
      };
      model->duration_ms = START_SLICES * FMR_ACOUSTIC_SLICE_MS;
      model->consecutive = 0U;
      report->detector = FMR_ACOUSTIC_ACTIVE;
      if (emit != NULL) emit(&event);
    }
    return;
  }

  if (report->detector != FMR_ACOUSTIC_ACTIVE &&
      report->detector != FMR_ACOUSTIC_PENDING_END) return;

  uint32_t before = model->duration_ms;
  model->duration_ms = SaturatingAdd(before, FMR_ACOUSTIC_SLICE_MS);
  /* A zero-noise calibration still lets digital silence close an event. */
  if (rms >= report->release_x10 && rms != 0U)
  {
    model->consecutive = 0U;
    report->detector = FMR_ACOUSTIC_ACTIVE;
    return;
  }

  if (model->consecutive == 0U) model->quiet_start_ms = before;
  report->detector = FMR_ACOUSTIC_PENDING_END;
  if (++model->consecutive == END_SLICES)
  {
    /* Duration ends at the beginning of the confirmed quiet interval. */
    FinishEvent(model, model->quiet_start_ms, false, emit);
  }
}
