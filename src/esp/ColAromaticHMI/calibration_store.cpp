#include "calibration_store.h"

#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "GenProfiles.h"

namespace {
const uint32_t kProfileMagic = 0x43414C31UL;  // "CAL1"
const uint8_t kProfileVersion = 1;
Preferences s_prefs;
SemaphoreHandle_t s_mutex = nullptr;

void ensureMutex() {
  if (s_mutex == nullptr) s_mutex = xSemaphoreCreateMutex();
}

void lockStore() {
  ensureMutex();
  if (s_mutex != nullptr) xSemaphoreTake(s_mutex, portMAX_DELAY);
}

void unlockStore() {
  if (s_mutex != nullptr) xSemaphoreGive(s_mutex);
}

void profileKey(uint8_t profile, char *out, size_t n) {
  snprintf(out, n, "p%02u", (unsigned)profile);
}

void loadUnlocked(uint8_t profile, CalProfileData &out) {
  memset(&out, 0, sizeof(out));
  out.magic = kProfileMagic;
  out.version = kProfileVersion;
  out.profile = profile;
  if (profile >= GEN_PROFILE_COUNT) return;

  char key[8];
  profileKey(profile, key, sizeof(key));
  CalProfileData stored;
  const size_t got = s_prefs.getBytesLength(key);
  if (got != sizeof(stored)) return;
  if (s_prefs.getBytes(key, &stored, sizeof(stored)) != sizeof(stored)) return;
  if (stored.magic != kProfileMagic || stored.version != kProfileVersion ||
      stored.profile != profile) {
    return;
  }
  out = stored;
}

bool saveUnlocked(const CalProfileData &data) {
  if (data.profile >= GEN_PROFILE_COUNT) return false;
  char key[8];
  profileKey(data.profile, key, sizeof(key));
  return s_prefs.putBytes(key, &data, sizeof(data)) == sizeof(data);
}
}  // namespace

void calStoreInit() {
  lockStore();
  if (!s_prefs.begin("colcal", false)) {
    // NVS unavailable: calls below simply fail/return empty.
  }
  unlockStore();
}

bool calStoreLoadProfile(uint8_t profile, CalProfileData &out) {
  lockStore();
  loadUnlocked(profile, out);
  unlockStore();
  return profile < GEN_PROFILE_COUNT;
}

bool calStoreAdd(const LinkCalCapture &cap) {
  if (cap.profileIdx >= GEN_PROFILE_COUNT) return false;
  if (cap.stage >= CAL_STAGE_COUNT) return false;

  lockStore();
  CalProfileData data;
  loadUnlocked(cap.profileIdx, data);
  CalStageData &s = data.stages[cap.stage];

  if (s.count < 0xFFFFu) s.count++;
  if ((cap.validFlags & (CAL_VALID_TEMP | CAL_VALID_COLOR | CAL_VALID_BME)) ==
      (CAL_VALID_TEMP | CAL_VALID_COLOR | CAL_VALID_BME)) {
    if (s.validCount < 0xFFFFu) s.validCount++;
  }
  s.sumRed += cap.redHz;
  s.sumGreen += cap.greenHz;
  s.sumBlue += cap.blueHz;
  s.sumClear += cap.clearHz;
  s.sumGas += (int64_t)cap.gasOhmMilli;
  s.sumTempC10 += (int32_t)cap.tempC10;
  if (cap.rorCpm10 != INT16_MIN) s.sumRorCpm10 += (int32_t)cap.rorCpm10;
  s.sumSetpointC10 += (int32_t)cap.setpointC10;
  s.sumEnoseTempC10 += (int32_t)cap.enoseTempC10;
  s.sumHumidityPct10 += (int32_t)cap.humidityPct10;
  s.sumPressureHpa10 += (uint32_t)cap.pressureHpa10;
  s.sumRatio1000 += (uint32_t)cap.ratio1000;
  s.sumScore += (uint32_t)cap.roastScore;
  s.lastCalSeq = cap.calSeq;
  s.lastSessionMs = cap.sessionMs;

  const bool ok = saveUnlocked(data);
  unlockStore();
  return ok;
}

bool calStoreResetProfile(uint8_t profile) {
  if (profile >= GEN_PROFILE_COUNT) return false;
  lockStore();
  char key[8];
  profileKey(profile, key, sizeof(key));
  s_prefs.remove(key);
  unlockStore();
  return true;
}

bool calStageSummary(const CalStageData &src, CalStageSummary &out) {
  memset(&out, 0, sizeof(out));
  if (src.count == 0) return false;
  const uint32_t n = src.count;
  out.present = true;
  out.count = src.count;
  out.validCount = src.validCount;
  out.redHz = src.sumRed / n;
  out.greenHz = src.sumGreen / n;
  out.blueHz = src.sumBlue / n;
  out.clearHz = src.sumClear / n;
  out.gasOhmMilli = (int32_t)(src.sumGas / (int64_t)n);
  out.tempC10 = (int16_t)(src.sumTempC10 / (int32_t)n);
  out.rorCpm10 = (int16_t)(src.sumRorCpm10 / (int32_t)n);
  out.setpointC10 = (int16_t)(src.sumSetpointC10 / (int32_t)n);
  out.enoseTempC10 = (int16_t)(src.sumEnoseTempC10 / (int32_t)n);
  out.humidityPct10 = (int16_t)(src.sumHumidityPct10 / (int32_t)n);
  out.pressureHpa10 = (uint16_t)(src.sumPressureHpa10 / n);
  out.ratio1000 = (uint16_t)(src.sumRatio1000 / n);
  out.roastScore = (uint8_t)(src.sumScore / n);
  out.lastCalSeq = src.lastCalSeq;
  out.lastSessionMs = src.lastSessionMs;
  return true;
}
