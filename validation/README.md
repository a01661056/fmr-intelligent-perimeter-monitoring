# Experimental Validation

The completed characterization used one LD2450 radar. The campaign recorded 82 valid runs across 26 completed tests, producing 18,717 radar frames and 56,151 rows. Frame slots remain represented in the tabular format even when empty. Marks on the floor provided static position references. Dynamic trajectories included individual traversals and two-person parallel and crossing patterns.

![Existing plan for static and moving-target trials](../assets/radar-test-layouts.png)

## Coverage model

Two nominal sectors, each with a 6 m radius and a 120° aperture, were modeled with their bases 3 m apart and facing the same direction. The area of one sector is 37.70 m², the intersection is approximately 21.19 m², and the union is approximately 54.21 m². This describes geometric reach under the assumed poses. Reflectivity, occlusion, alignment and track stability affect usable coverage.

![Nominal overlap of both radars and the triangular optical perimeter](../assets/radar-coverage.png)

## Static error and target count

The spatial RMSE of all 10,146 regular static detections was **23.03 cm**. The position heatmap uses the association gate of 1.2 m around the known marker. It includes 10,139 accepted detections, with overall gated RMSE of 22.81 cm. The distributions below include all 10,146 detections and use measured coordinates minus the physical reference. The Gaussian overlays are reference curves for comparison with the empirical distributions.

![Static spatial RMSE by reference location](../assets/spatial-rmse.svg)

**Lateral error distribution (X)**

<p align="center">
  <a href="../assets/static-x-error-presentation.png"><img src="../assets/static-x-error-presentation.png" width="460" alt="Static X-error histogram and Gaussian reference from the final presentation"></a>
</p>

**Forward error distribution (Y)**

<p align="center">
  <a href="../assets/static-y-error-presentation.png"><img src="../assets/static-y-error-presentation.png" width="460" alt="Static Y-error histogram and Gaussian reference from the final presentation"></a>
</p>

Mean X and Y errors were −10.35 cm and −10.07 cm. The corresponding variances were 225.72 cm² and 96.20 cm². Position-dependent bias and spatially varying error limit the use of one global correction.

| Scenario | Recorded time with expected target count |
|---|---:|
| One person, static | 100% |
| One person, moving | 100% |
| Two people, parallel | 57.73% |
| Two people, crossing | 62.40% |
| Combined two-person tests | 60.07% |

These are single-radar results. Staggered entries, pauses, and a lack of synchronized occupancy ground truth limit interpretation of the two-person percentages. The campaign did not establish fused localization accuracy or dynamic RMSE.

## Offline Kalman comparison

The analysis compared candidate constant-velocity Kalman configurations with raw radar on held-out static runs. Raw radar achieved 23.25 cm RMSE on the accepted-observation set, and the evaluated configurations did not improve that metric. The second panel includes frames with predictions and uses a different comparison set. The filter remained an offline experiment.

![Held-out static Kalman comparison and raw radar baselines](../assets/kalman-comparison.svg)

## Acoustic and functional checks

The team reported functional checks with acoustic events, access scenarios, optical interruptions, simultaneous detections, and Lockdown and Release. This evidence documents exercised scenarios. Repeated trial counts, per-scenario reliability, and a synchronized record of exact settings for every take were not established in the materials reviewed.

![Acoustic processing and hysteresis illustration from the final presentation](../assets/acoustic-processing.png)

The sound trace above illustrates the detector and thresholds. It is not a measured response-time benchmark.
