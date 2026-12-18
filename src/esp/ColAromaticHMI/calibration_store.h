/*
 * calibration_store.h — persistent roast-stage calibration library.
 *
 * Each bean species / roast-level profile (the 12 GenProfiles entries) keeps
 * one aggregate record per LinkStage. Multiple roast captures for the same
 * profile+stage are accumulated (Option B): count, running sums for the
 * average, and the last raw LinkCalCapture snapshot. Stored in the panel's
 * NVS so it survives reboot. Optionally a whole profile is reset from the
 * calibration screen after an explicit confirmation.
 */

#ifndef CALIBRATION_STORE_H
#define CALIBRATION_STORE_H

#include <Arduino.h>

#include "LinkFrames.h"

#define CAL_STAGE_COUNT 8

struct CalStageData {
  uint16_t count;
  uint16_t validCount;
  uint32_t sumRed;
  uint32_t sumGreen;
  uint32_t sumBlue;
  uint32_t sumClear;
  int64_t sumGas;
  int32_t sumTempC10;
  int32_t sumRorCpm10;
  int32_t sumSetpointC10;
  int32_t sumEnoseTempC10;
  int32_t sumHumidityPct10;
  uint32_t sumPressureHpa10;
  uint32_t sumRatio1000;
  uint32_t sumScore;
  uint32_t lastCalSeq;
  uint32_t lastSessionMs;
};

struct CalProfileData {
  uint32_t magic;
  uint8_t version;
  uint8_t profile;
  uint8_t reserved[2];
  CalStageData stages[CAL_STAGE_COUNT];
};

struct CalStageSummary {
  bool present;
  uint16_t count;
  uint16_t validCount;
  uint32_t redHz;
  uint32_t greenHz;
  uint32_t blueHz;
  uint32_t clearHz;
  int32_t gasOhmMilli;
  int16_t tempC10;
  int16_t rorCpm10;
  int16_t setpointC10;
  int16_t enoseTempC10;
  int16_t humidityPct10;
  uint16_t pressureHpa10;
  uint16_t ratio1000;
  uint8_t roastScore;
  uint32_t lastCalSeq;
  uint32_t lastSessionMs;
};

/* Called at boot. Safe to call repeatedly. */
void calStoreInit();

/* Load the complete aggregated record for one profile (zeros when absent). */
bool calStoreLoadProfile(uint8_t profile, CalProfileData &out);

/* Append a new capture to its profile+stage aggregate and persist it. */
bool calStoreAdd(const LinkCalCapture &cap);

/* Remove all stage records for one profile (used by the confirmed reset). */
bool calStoreResetProfile(uint8_t profile);

/* Build an averaged summary; returns false when count == 0. */
bool calStageSummary(const CalStageData &src, CalStageSummary &out);

#endif  // CALIBRATION_STORE_H
