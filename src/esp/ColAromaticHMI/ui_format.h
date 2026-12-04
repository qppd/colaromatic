/*
 * ui_format.h — fixed-point formatting for LVGL labels.
 *
 * LVGL is normally built with LV_SPRINTF_USE_FLOAT = 0, so
 * lv_label_set_text_fmt(..., "%f") prints no number at all (the panel showed
 * only the degree suffix). Every value that arrives over the link is already an
 * integer in tenths/hundredths, so format it with newlib's snprintf instead of
 * converting to float and asking LVGL to print it.
 */

#ifndef UI_FORMAT_H
#define UI_FORMAT_H

#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>

/* value10 is a signed fixed-point value in tenths (12.3 -> 123). */
static inline void uiFmtTenths(char *out, size_t n, int32_t value10,
                               bool plusSign, const char *suffix) {
  if (out == nullptr || n == 0) return;
  const bool neg = value10 < 0;
  const uint32_t mag =
      neg ? (uint32_t)(-(int64_t)value10) : (uint32_t)value10;
  snprintf(out, n, "%s%lu.%lu%s", neg ? "-" : (plusSign ? "+" : ""),
           (unsigned long)(mag / 10U), (unsigned long)(mag % 10U),
           suffix != nullptr ? suffix : "");
}

/* value100 is a signed fixed-point value in hundredths (12.34 -> 1234). */
static inline void uiFmtHundredths(char *out, size_t n, int32_t value100,
                                   bool plusSign, const char *suffix) {
  if (out == nullptr || n == 0) return;
  const bool neg = value100 < 0;
  const uint32_t mag =
      neg ? (uint32_t)(-(int64_t)value100) : (uint32_t)value100;
  snprintf(out, n, "%s%lu.%02lu%s", neg ? "-" : (plusSign ? "+" : ""),
           (unsigned long)(mag / 100U), (unsigned long)(mag % 100U),
           suffix != nullptr ? suffix : "");
}

/* BME688 gas resistance arrives as gasOhmMilli (ohms * 1000). Format it as
   kilo-ohm with one decimal place: milli-ohm / 100000 is kOhm * 10. A dead
   or out-of-range reading (-- <= 0) prints as "--" so the number cannot be
   mistaken for a live measurement. */
static inline void uiFmtGasKOhm(char *out, size_t n, int32_t gasOhmMilli,
                                const char *suffix) {
  if (out == nullptr || n == 0) return;
  if (gasOhmMilli <= 0) {
    snprintf(out, n, "--%s", suffix != nullptr ? suffix : "");
    return;
  }
  uiFmtTenths(out, n, gasOhmMilli / 100000L, false, suffix);
}

#endif  // UI_FORMAT_H
