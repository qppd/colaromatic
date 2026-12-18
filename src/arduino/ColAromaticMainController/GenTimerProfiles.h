/* Timer schedule for the demo roast mode (GEN_TIMER_ROAST_DEMO in
 * GenConfig.h). This is hand-maintained, like GenProfiles.h.
 *
 * One row per profile, in exactly the same order as GEN_PROFILES. The times are
 * the stage-change instants measured from START (charge), so a species/roast
 * level combination can be tuned without touching the roast engine. A zero
 * medium/second/dark time means that stage is skipped (Light never enters the
 * medium and dark stages).
 *
 * The three *_TargetC fields are the TARGET TEMPERATURE (°C) for each timer
 * phase. The timer picks the target for the current phase and the PID closes
 * the loop on the thermocouple to drive the heater duty — the roast is still
 * timed, but the heater is temperature-controlled, not fixed-duty. The
 * operator's MANUAL DUTY value, when non-zero, lowers the PID ceiling so the
 * batch can be slowed without changing the target.
 */
#pragma once

#include <stdint.h>

#include "GenProfiles.h"

struct GenTimerProfile {
  uint16_t turningPointS;
  uint16_t colourChangeS;
  uint16_t firstCrackS;
  uint16_t mediumRoastS;   // 0 = skip
  uint16_t secondCrackS;   // 0 = skip
  uint16_t darkRoastS;     // 0 = skip
  uint16_t dropS;          // roast end -> cooling
  uint8_t earlyTargetC;    // drying / charge to colour change, °C
  uint8_t midTargetC;      // browning / first crack, °C
  uint8_t developmentTargetC;  // after first crack to drop, °C
  uint16_t coolingS;       // timer-based cooling duration
};

/* Order matches GEN_PROFILES: arabica, excelsa, liberica, robusta; each
 * species has dark, light, medium in alphabetical id order. */
static const GenTimerProfile GEN_TIMER_PROFILES[GEN_PROFILE_COUNT] = {
    /* arabica-dark   */ {97, 248, 442, 538, 607, 656, 690, 165, 205, 220, 180},
    /* arabica-light  */ {86, 228, 399, 0, 0, 0, 570, 160, 185, 200, 180},
    /* arabica-medium */ {95, 239, 428, 536, 0, 0, 630, 160, 195, 210, 180},

    /* excelsa-dark   */ {109, 281, 499, 608, 686, 741, 780, 165, 205, 220, 180},
    /* excelsa-light  */ {99, 264, 462, 0, 0, 0, 660, 160, 185, 200, 180},
    /* excelsa-medium */ {108, 274, 490, 612, 0, 0, 720, 160, 195, 210, 180},

    /* liberica-dark  */ {105, 270, 480, 585, 660, 713, 750, 165, 205, 220, 180},
    /* liberica-light */ {95, 252, 441, 0, 0, 0, 630, 160, 185, 200, 180},
    /* liberica-medium*/ {104, 262, 469, 587, 0, 0, 690, 160, 195, 210, 180},

    /* robusta-dark   */ {101, 259, 461, 562, 634, 684, 720, 165, 205, 220, 180},
    /* robusta-light  */ {90, 240, 420, 0, 0, 0, 600, 160, 185, 200, 180},
    /* robusta-medium */ {99, 251, 449, 561, 0, 0, 660, 160, 195, 210, 180},
};

static_assert(sizeof(GEN_TIMER_PROFILES) / sizeof(GEN_TIMER_PROFILES[0]) ==
                  GEN_PROFILE_COUNT,
              "GEN_TIMER_PROFILES must have one row per GEN_PROFILES entry");
