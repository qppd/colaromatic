/*
 * calibration_screen.cpp — sensor calibration and roast-stage fingerprints.
 *
 * Two things live here:
 *   1. Hardware baseline for the TCS3200 (dark / bright reference) and a
 *      BME688 readiness check. Only usable while no roast session is live.
 *   2. Roast profile calibration: while a roast is running, the operator
 *      presses the button for each traditional stage (charge, turning point,
 *      drying/colour change, first crack, medium, second crack, dark, drop).
 *      Each press asks the controller for a synchronized capture; the K line
 *      that comes back is accumulated in NVS per profile+stage (Option B).
 *
 * This screen sends operator requests (hardware baseline, stage captures and
 * the separate roast-bar profile/duty/MANUAL/START/STOP commands); the
 * controller still owns all heater, command-validation and interlock decisions.
 */

#include "calibration_screen.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "GenProfiles.h"
#include "alert_popup.h"
#include "calibration_store.h"
#include "hmi_data.h"
#include "screen_manager.h"
#include "serial_link.h"
#include "ui_format.h"
#include "ui_styles.h"
#include "ui_theme.h"

#define CAL_ROWS 8

static lv_obj_t *profileValue = NULL;
static lv_obj_t *roastValue = NULL;
static lv_obj_t *tempValue = NULL;
static lv_obj_t *colorValue = NULL;
static lv_obj_t *ratioValue = NULL;
static lv_obj_t *gasValue = NULL;
static lv_obj_t *bmeEnvValue = NULL;
static lv_obj_t *ackValue = NULL;
static lv_obj_t *stageBtns[CAL_ROWS] = {NULL};
static lv_obj_t *stageLabels[CAL_ROWS] = {NULL};
static lv_obj_t *detailValue = NULL;
static lv_obj_t *progressValue = NULL;
static lv_obj_t *resetBtn = NULL;
static lv_obj_t *darkBtn = NULL;
static lv_obj_t *whiteBtn = NULL;
static lv_obj_t *bmeCheckBtn = NULL;

/* Separate roast controls for this screen: profile, manual duty, mode, and
   dedicated START / STOP buttons. They send the same controller commands as
   the normal CONTROL screen; the controller remains the only authority. */
static lv_obj_t *roastProfileDropdown = NULL;
static bool roastProfileSyncing = false;
static lv_obj_t *roastModeBtn = NULL;
static lv_obj_t *roastDutyMinusBtn = NULL;
static lv_obj_t *roastDutyPlusBtn = NULL;
static lv_obj_t *roastDutyValue = NULL;
static lv_obj_t *roastStartBtn = NULL;
static lv_obj_t *roastStopBtn = NULL;

static lv_obj_t *confirmOverlay = NULL;
static uint8_t confirmProfile = LINK_PROFILE_NONE;

static uint8_t cachedProfile = LINK_PROFILE_NONE;
static CalProfileData cache;
static bool cacheDirty = true;
static uint32_t seenCalSerial = 0;
static uint8_t detailStage = STAGE_CHARGE;
static uint8_t lastAckSerial = 0;

static const char *STAGE_BTN_NAMES[CAL_ROWS] = {
    "CHARGE", "TURN PT", "COLOUR CHG", "1ST CRACK",
    "MEDIUM", "2ND CRACK", "DARK ROAST", "DROP/DONE"};

static const uint8_t STAGE_ORDER[CAL_ROWS] = {
    STAGE_CHARGE, STAGE_TURNING_POINT, STAGE_COLOR_CHANGE,
    STAGE_FIRST_CRACK, STAGE_MEDIUM_ROAST, STAGE_SECOND_CRACK,
    STAGE_DARK_ROAST, STAGE_DONE};

static bool stageRelevant(uint8_t profile, uint8_t stage) {
  if (profile >= GEN_PROFILE_COUNT) return false;
  const uint8_t level = GEN_PROFILES[profile].roastLevel;  // 0 light, 1 med, 2 dark
  switch (stage) {
    case STAGE_CHARGE:
    case STAGE_TURNING_POINT:
    case STAGE_COLOR_CHANGE:
    case STAGE_FIRST_CRACK:
    case STAGE_DONE:
      return true;
    case STAGE_MEDIUM_ROAST:
      return level >= 1;
    case STAGE_SECOND_CRACK:
    case STAGE_DARK_ROAST:
      return level >= 2;
    default:
      return false;
  }
}

static uint8_t activeProfile(const LinkState &st) {
  if ((st.roastState == ROAST_RUNNING || st.roastState == ROAST_HOLD ||
       st.roastState == ROAST_COOLING) &&
      st.profileIdx < GEN_PROFILE_COUNT) {
    return st.profileIdx;
  }
  uint8_t profile, mode, duty;
  int16_t c10;
  hmiOperatorSnapshot(profile, mode, c10, duty);
  return profile;
}

static bool sessionLive(const LinkState &st) {
  return st.roastState == ROAST_RUNNING || st.roastState == ROAST_HOLD ||
         st.roastState == ROAST_COOLING;
}

static void setEnabled(lv_obj_t *obj, bool enabled) {
  if (!lv_obj_is_valid(obj)) return;
  if (enabled) {
    lv_obj_clear_state(obj, LV_STATE_DISABLED);
  } else {
    lv_obj_add_state(obj, LV_STATE_DISABLED);
  }
}

static void setButtonColor(lv_obj_t *btn, lv_color_t color) {
  if (!lv_obj_is_valid(btn)) return;
  lv_obj_set_style_bg_color(btn, color, 0);
}

/* ---- callbacks ---------------------------------------------------------- */

static void stageCb(lv_event_t *e) {
  const uint8_t stage = (uint8_t)(intptr_t)lv_event_get_user_data(e);
  if (!hmiCmdCalCapture(stage)) {
    showAlert("LINK DOWN", "Could not send the calibration capture: no link.",
              ALERT_ERROR);
  }
}

static void colorDarkCb(lv_event_t *e) {
  (void)e;
  if (!hmiCmdCalColorDark()) {
    showAlert("LINK DOWN", "Could not send COLOR DARK: no link.", ALERT_ERROR);
  }
}

static void colorWhiteCb(lv_event_t *e) {
  (void)e;
  if (!hmiCmdCalColorWhite()) {
    showAlert("LINK DOWN", "Could not send COLOR WHITE: no link.", ALERT_ERROR);
  }
}

static void bmeCheckCb(lv_event_t *e) {
  (void)e;
  if (!hmiCmdCalBmeCheck()) {
    showAlert("LINK DOWN", "Could not send BME CHECK: no link.", ALERT_ERROR);
  }
}

static void roastProfileCb(lv_event_t *e) {
  (void)e;
  if (roastProfileSyncing) return;
  if (!lv_obj_is_valid(roastProfileDropdown)) return;
  const uint16_t sel = lv_dropdown_get_selected(roastProfileDropdown);
  if (sel == 0) return;  // "-- select --"
  const uint8_t idx = (uint8_t)(sel - 1);
  if (idx >= GEN_PROFILE_COUNT) return;
  hmiSelectProfile(idx);
  if (!hmiCmdSelectProfile(idx)) {
    showAlert("LINK DOWN", "Could not send the profile: no link.", ALERT_ERROR);
  }
}

static void roastModeManualCb(lv_event_t *e) {
  (void)e;
  hmiSetMode(MODE_MANUAL);
  if (!hmiCmdSetMode(MODE_MANUAL)) {
    showAlert("LINK DOWN", "Could not send MANUAL mode: no link.", ALERT_ERROR);
  }
}

static void roastDutyStep(int delta) {
  uint8_t profile, mode, duty;
  int16_t c10;
  hmiOperatorSnapshot(profile, mode, c10, duty);
  int next = (int)duty + delta;
  if (next < 0) next = 0;
  if (next > HMI_DUTY_CEILING_PCT) next = HMI_DUTY_CEILING_PCT;
  hmiSetManualDuty((uint8_t)next);
  if (!hmiCmdSetDuty((uint8_t)next)) {
    showAlert("LINK DOWN", "Could not send manual duty: no link.",
              ALERT_ERROR);
  }
}

static void roastDutyMinusCb(lv_event_t *e) {
  (void)e;
  roastDutyStep(-5);
}

static void roastDutyPlusCb(lv_event_t *e) {
  (void)e;
  roastDutyStep(+5);
}

static void roastStartCb(lv_event_t *e) {
  (void)e;
  uint8_t profile, mode, duty;
  int16_t c10;
  hmiOperatorSnapshot(profile, mode, c10, duty);
  if (profile >= GEN_PROFILE_COUNT) {
    showAlert("NO PROFILE", "Select a bean profile in the roast bar first.",
              ALERT_WARNING);
    return;
  }
  if (mode != MODE_MANUAL) {
    showAlert("MANUAL ONLY",
              "Calibration roasts use MANUAL mode. Tap MANUAL in the roast bar.",
              ALERT_WARNING);
    return;
  }
  if (!hmiCmdStart()) {
    showAlert("LINK DOWN", "Could not send START: no link.", ALERT_ERROR);
  }
}

static void roastStopCb(lv_event_t *e) {
  (void)e;
  if (!hmiCmdCool()) {
    showAlert("LINK DOWN", "Could not send STOP: no link.", ALERT_ERROR);
  }
}

static void closeConfirm() {
  if (confirmOverlay != NULL && lv_obj_is_valid(confirmOverlay)) {
    lv_obj_del(confirmOverlay);
  }
  confirmOverlay = NULL;
  confirmProfile = LINK_PROFILE_NONE;
}

static void confirmCancelCb(lv_event_t *e) {
  (void)e;
  closeConfirm();
}

static void confirmResetCb(lv_event_t *e) {
  (void)e;
  if (confirmProfile < GEN_PROFILE_COUNT) {
    calStoreResetProfile(confirmProfile);
    cacheDirty = true;
  }
  closeConfirm();
}

static void resetProfileCb(lv_event_t *e) {
  (void)e;
  LinkState st;
  bool connected = false;
  uint8_t serial = 0;
  hmiSnapshot(st, connected, serial);
  const uint8_t profile = activeProfile(st);
  if (!connected || profile >= GEN_PROFILE_COUNT) {
    showAlert("NO PROFILE", "Select a bean profile and connect first.",
              ALERT_WARNING);
    return;
  }
  if (sessionLive(st)) {
    showAlert("ROAST ACTIVE", "Stop the roast before resetting calibration.",
              ALERT_WARNING);
    return;
  }
  closeConfirm();
  confirmProfile = profile;

  confirmOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(confirmOverlay, SCREEN_WIDTH, SCREEN_HEIGHT);
  lv_obj_set_style_bg_color(confirmOverlay, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(confirmOverlay, LV_OPA_60, 0);
  lv_obj_set_style_border_width(confirmOverlay, 0, 0);
  lv_obj_set_style_radius(confirmOverlay, 0, 0);
  lv_obj_set_scrollbar_mode(confirmOverlay, LV_SCROLLBAR_MODE_OFF);

  lv_obj_t *box = lv_obj_create(confirmOverlay);
  lv_obj_set_size(box, 440, 220);
  lv_obj_center(box);
  lv_obj_set_style_bg_color(box, COLOR_BG_CARD, 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(box, 12, 0);
  lv_obj_set_style_border_width(box, 2, 0);
  lv_obj_set_style_border_color(box, COLOR_DANGER, 0);
  lv_obj_set_style_pad_all(box, 16, 0);
  lv_obj_set_style_pad_row(box, 10, 0);
  lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t *title = lv_label_create(box);
  lv_label_set_text(title, "RESET CALIBRATION?");
  lv_obj_set_style_text_font(title, FONT_LARGE, 0);
  lv_obj_set_style_text_color(title, COLOR_TEXT_PRIMARY, 0);

  lv_obj_t *msg = lv_label_create(box);
  lv_label_set_text_fmt(msg, "Delete all stage captures for\n%s?",
                        GEN_PROFILES[profile].label);
  lv_obj_set_style_text_font(msg, FONT_SMALL, 0);
  lv_obj_set_style_text_color(msg, COLOR_TEXT_SECONDARY, 0);
  lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(msg, 380);

  lv_obj_t *row = lv_obj_create(box);
  lv_obj_set_size(row, 340, 48);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t *cancel = createButton(row, "CANCEL", 150, 44, &style_btn_nav);
  lv_obj_add_event_cb(cancel, confirmCancelCb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *reset = createButton(row, "RESET", 150, 44, &style_btn_danger);
  lv_obj_add_event_cb(reset, confirmResetCb, LV_EVENT_CLICKED, NULL);
}

static void screenDeleteCb(lv_event_t *e) {
  (void)e;
  closeConfirm();
}

/* ---- widget helpers ----------------------------------------------------- */

static lv_obj_t *createInfoRow(lv_obj_t *parent, const char *label,
                               const char *initial) {
  lv_obj_t *row = lv_obj_create(parent);
  lv_obj_set_size(row, LV_PCT(100), 22);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t *lbl = lv_label_create(row);
  lv_label_set_text(lbl, label);
  lv_obj_set_style_text_font(lbl, FONT_SMALL, 0);
  lv_obj_set_style_text_color(lbl, COLOR_TEXT_SECONDARY, 0);

  lv_obj_t *value = lv_label_create(row);
  lv_label_set_text(value, initial);
  lv_obj_set_style_text_font(value, FONT_SMALL, 0);
  lv_obj_set_style_text_color(value, COLOR_TEXT_PRIMARY, 0);
  return value;
}

static lv_obj_t *createSectionTitle(lv_obj_t *parent, const char *text) {
  lv_obj_t *title = lv_label_create(parent);
  lv_label_set_text(title, text);
  lv_obj_add_style(title, &style_text_label, 0);
  lv_obj_set_style_text_letter_space(title, 2, 0);
  return title;
}

/* ---- screen ------------------------------------------------------------- */

lv_obj_t *createCalibrationScreen() {
  lv_obj_t *scr = lv_obj_create(NULL);
  lv_obj_add_style(scr, &style_screen_bg, 0);
  lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(scr, screenDeleteCb, LV_EVENT_DELETE, NULL);

  createTopBar(scr, "SENSOR CALIBRATION", true);

  lv_obj_t *content = lv_obj_create(scr);
  lv_obj_set_size(content, SCREEN_WIDTH, 358);
  lv_obj_align(content, LV_ALIGN_TOP_LEFT, 0, TOP_BAR_HEIGHT);
  lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(content, 0, 0);
  lv_obj_set_style_pad_left(content, SIDE_PADDING, 0);
  lv_obj_set_style_pad_right(content, SIDE_PADDING, 0);
  lv_obj_set_style_pad_top(content, 8, 0);
  lv_obj_set_style_pad_bottom(content, 0, 0);
  lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(content, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(content, LV_FLEX_ALIGN_SPACE_BETWEEN,
                        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  /* ---------------- left: profile, live values, hardware -------------- */
  lv_obj_t *leftCard = createCard(content, 370, 350);
  lv_obj_set_flex_flow(leftCard, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(leftCard, 1, 0);
  lv_obj_set_scrollbar_mode(leftCard, LV_SCROLLBAR_MODE_OFF);

  createSectionTitle(leftCard, "PROFILE / ROAST");
  profileValue = createInfoRow(leftCard, "Profile", "-");
  roastValue = createInfoRow(leftCard, "Roast", "-");
  tempValue = createInfoRow(leftCard, "Bean temp", "-");
  colorValue = createInfoRow(leftCard, "Colour", "-");
  ratioValue = createInfoRow(leftCard, "Browning ratio", "-");
  gasValue = createInfoRow(leftCard, "BME688 gas", "-");
  bmeEnvValue = createInfoRow(leftCard, "BME temp / RH", "-");

  createDivider(leftCard);
  createSectionTitle(leftCard, "HARDWARE BASELINE (IDLE ONLY)");
  {
    lv_obj_t *hwRow = lv_obj_create(leftCard);
    lv_obj_set_size(hwRow, LV_PCT(100), 38);
    lv_obj_set_style_bg_opa(hwRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hwRow, 0, 0);
    lv_obj_set_style_pad_all(hwRow, 0, 0);
    lv_obj_set_scrollbar_mode(hwRow, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(hwRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hwRow, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    darkBtn = createButton(hwRow, "COLOUR DARK", 166, 34, &style_btn_nav);
    lv_obj_t *dl = lv_obj_get_child(darkBtn, 0);
    if (dl != NULL) lv_obj_set_style_text_font(dl, FONT_SMALL, 0);
    lv_obj_add_event_cb(darkBtn, colorDarkCb, LV_EVENT_CLICKED, NULL);

    whiteBtn = createButton(hwRow, "COLOUR WHITE", 166, 34, &style_btn_nav);
    lv_obj_t *wl = lv_obj_get_child(whiteBtn, 0);
    if (wl != NULL) lv_obj_set_style_text_font(wl, FONT_SMALL, 0);
    lv_obj_add_event_cb(whiteBtn, colorWhiteCb, LV_EVENT_CLICKED, NULL);
  }
  bmeCheckBtn = createButton(leftCard, "BME688 CHECK", LV_PCT(100), 34,
                             &style_btn_nav);
  {
    lv_obj_t *bl = lv_obj_get_child(bmeCheckBtn, 0);
    if (bl != NULL) lv_obj_set_style_text_font(bl, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(bmeCheckBtn, bmeCheckCb, LV_EVENT_CLICKED, NULL);

  ackValue = lv_label_create(leftCard);
  lv_label_set_text(ackValue, "");
  lv_obj_set_style_text_font(ackValue, FONT_SMALL, 0);
  lv_obj_set_style_text_color(ackValue, COLOR_TEXT_SECONDARY, 0);
  lv_obj_set_width(ackValue, LV_PCT(100));
  lv_label_set_long_mode(ackValue, LV_LABEL_LONG_WRAP);

  /* ---------------- right: stage grid, detail, reset ------------------ */
  lv_obj_t *rightCard = createCard(content, 370, 350);
  lv_obj_set_flex_flow(rightCard, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(rightCard, 3, 0);
  lv_obj_set_scrollbar_mode(rightCard, LV_SCROLLBAR_MODE_OFF);

  createSectionTitle(rightCard, "ROAST PROFILE CAPTURE");
  lv_obj_t *hint = lv_label_create(rightCard);
  lv_label_set_text(hint, "Tap stages while roasting; tap again to add.");
  lv_obj_set_style_text_font(hint, FONT_SMALL, 0);
  lv_obj_set_style_text_color(hint, COLOR_TEXT_SECONDARY, 0);

  lv_obj_t *grid = lv_obj_create(rightCard);
  lv_obj_set_size(grid, LV_PCT(100), 168);
  lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_all(grid, 0, 0);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN,
                        LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(grid, 6, 0);
  lv_obj_set_style_pad_column(grid, 4, 0);

  for (uint8_t i = 0; i < CAL_ROWS; i++) {
    lv_obj_t *btn = createButton(grid, STAGE_BTN_NAMES[i], 168, 36,
                                 &style_btn_nav);
    lv_obj_t *lbl = lv_obj_get_child(btn, 0);
    if (lbl != NULL) lv_obj_set_style_text_font(lbl, FONT_SMALL, 0);
    lv_obj_set_user_data(btn, (void *)(intptr_t)STAGE_ORDER[i]);
    lv_obj_add_event_cb(btn, stageCb, LV_EVENT_CLICKED, NULL);
    stageBtns[i] = btn;
    stageLabels[i] = lbl;
  }

  detailValue = lv_label_create(rightCard);
  lv_label_set_text(detailValue, "No stage capture yet.");
  lv_obj_set_style_text_font(detailValue, FONT_SMALL, 0);
  lv_obj_set_style_text_color(detailValue, COLOR_TEXT_PRIMARY, 0);
  lv_obj_set_width(detailValue, LV_PCT(100));
  lv_obj_set_height(detailValue, 42);
  lv_label_set_long_mode(detailValue, LV_LABEL_LONG_WRAP);

  progressValue = lv_label_create(rightCard);
  lv_label_set_text(progressValue, "Required stages: 0 / 0");
  lv_obj_set_style_text_font(progressValue, FONT_SMALL, 0);
  lv_obj_set_style_text_color(progressValue, COLOR_TEXT_SECONDARY, 0);

  resetBtn = createButton(rightCard, LV_SYMBOL_TRASH " RESET PROFILE",
                          LV_PCT(100), 34, &style_btn_danger);
  lv_obj_add_event_cb(resetBtn, resetProfileCb, LV_EVENT_CLICKED, NULL);

  /* ---------------- bottom: separate calibration-roast controls -------- */
  lv_obj_t *roastBar = createCard(scr, SCREEN_WIDTH - 2 * SIDE_PADDING, 54);
  lv_obj_align(roastBar, LV_ALIGN_TOP_LEFT, SIDE_PADDING,
               SCREEN_HEIGHT - 54 - 10);
  lv_obj_set_style_pad_all(roastBar, 6, 0);
  lv_obj_set_style_pad_left(roastBar, 10, 0);
  lv_obj_set_style_pad_right(roastBar, 10, 0);
  lv_obj_set_flex_flow(roastBar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(roastBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(roastBar, 6, 0);

  lv_obj_t *roastTitle = lv_label_create(roastBar);
  lv_label_set_text(roastTitle, "CAL ROAST");
  lv_obj_add_style(roastTitle, &style_text_label, 0);

  roastProfileDropdown = lv_dropdown_create(roastBar);
  {
    char options[512];
    snprintf(options, sizeof(options), "-- select --");
    for (uint8_t i = 0; i < GEN_PROFILE_COUNT; i++) {
      strncat(options, "\n", sizeof(options) - strlen(options) - 1);
      strncat(options, GEN_PROFILES[i].label,
              sizeof(options) - strlen(options) - 1);
    }
    lv_dropdown_set_options(roastProfileDropdown, options);
  }
  lv_obj_set_size(roastProfileDropdown, 164, 36);
  lv_obj_set_style_text_font(roastProfileDropdown, FONT_SMALL, 0);
  lv_obj_set_style_bg_color(roastProfileDropdown, COLOR_BG_BUTTON, 0);
  lv_obj_set_style_text_color(roastProfileDropdown, COLOR_TEXT_PRIMARY, 0);
  lv_obj_add_event_cb(roastProfileDropdown, roastProfileCb,
                      LV_EVENT_VALUE_CHANGED, NULL);

  roastModeBtn = createButton(roastBar, "MANUAL", 70, 36, &style_btn_nav);
  {
    lv_obj_t *ml = lv_obj_get_child(roastModeBtn, 0);
    if (ml != NULL) lv_obj_set_style_text_font(ml, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(roastModeBtn, roastModeManualCb, LV_EVENT_CLICKED, NULL);

  roastDutyMinusBtn = createButton(roastBar, "-", 32, 36, &style_btn_nav);
  {
    lv_obj_t *dl = lv_obj_get_child(roastDutyMinusBtn, 0);
    if (dl != NULL) lv_obj_set_style_text_font(dl, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(roastDutyMinusBtn, roastDutyMinusCb, LV_EVENT_CLICKED,
                      NULL);

  roastDutyValue = lv_label_create(roastBar);
  lv_label_set_text(roastDutyValue, "DUTY 0%");
  lv_obj_set_width(roastDutyValue, 68);
  lv_obj_set_style_text_font(roastDutyValue, FONT_SMALL, 0);
  lv_obj_set_style_text_color(roastDutyValue, COLOR_TEXT_PRIMARY, 0);

  roastDutyPlusBtn = createButton(roastBar, "+", 32, 36, &style_btn_nav);
  {
    lv_obj_t *pl = lv_obj_get_child(roastDutyPlusBtn, 0);
    if (pl != NULL) lv_obj_set_style_text_font(pl, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(roastDutyPlusBtn, roastDutyPlusCb, LV_EVENT_CLICKED,
                      NULL);

  roastStartBtn = createButton(roastBar, "START", 98, 36, &style_btn_success);
  {
    lv_obj_t *sl = lv_obj_get_child(roastStartBtn, 0);
    if (sl != NULL) lv_obj_set_style_text_font(sl, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(roastStartBtn, roastStartCb, LV_EVENT_CLICKED, NULL);

  roastStopBtn = createButton(roastBar, "STOP", 98, 36, &style_btn_danger);
  {
    lv_obj_t *xl = lv_obj_get_child(roastStopBtn, 0);
    if (xl != NULL) lv_obj_set_style_text_font(xl, FONT_SMALL, 0);
  }
  lv_obj_add_event_cb(roastStopBtn, roastStopCb, LV_EVENT_CLICKED, NULL);

  cachedProfile = LINK_PROFILE_NONE;
  cacheDirty = true;
  seenCalSerial = 0;
  detailStage = STAGE_CHARGE;
  lastAckSerial = 0;
  roastProfileSyncing = false;
  confirmOverlay = NULL;
  confirmProfile = LINK_PROFILE_NONE;

  return scr;
}

/* ---- update ------------------------------------------------------------- */

void updateCalibrationScreen() {
  if (!lv_obj_is_valid(profileValue)) return;

  LinkState st;
  bool connected = false;
  uint8_t stateSerial = 0;
  hmiSnapshot(st, connected, stateSerial);
  (void)stateSerial;

  LinkCalCapture cap;
  uint32_t calSerial = 0;
  bool haveCal = hmiCopyCalCapture(cap, calSerial);
  if (haveCal && calSerial != seenCalSerial) {
    seenCalSerial = calSerial;
    detailStage = cap.stage;
    cacheDirty = true;
  }

  uint8_t opProfile = LINK_PROFILE_NONE;
  uint8_t opMode = MODE_MANUAL;
  uint8_t opDuty = 0;
  int16_t opSpC10 = 0;
  hmiOperatorSnapshot(opProfile, opMode, opSpC10, opDuty);
  (void)opSpC10;

  const uint8_t profile =
      (sessionLive(st) && st.profileIdx < GEN_PROFILE_COUNT)
          ? st.profileIdx
          : opProfile;
  if (lv_obj_is_valid(roastProfileDropdown)) {
    const uint16_t wantSel =
        (profile < GEN_PROFILE_COUNT) ? (uint16_t)(profile + 1) : 0;
    if (lv_dropdown_get_selected(roastProfileDropdown) != wantSel) {
      /* set_selected emits VALUE_CHANGED; do not treat UI sync as a command. */
      roastProfileSyncing = true;
      lv_dropdown_set_selected(roastProfileDropdown, wantSel);
      roastProfileSyncing = false;
    }
  }
  if (profile != cachedProfile || cacheDirty) {
    if (profile < GEN_PROFILE_COUNT) {
      calStoreLoadProfile(profile, cache);
    } else {
      memset(&cache, 0, sizeof(cache));
    }
    cachedProfile = profile;
    cacheDirty = false;
  }

  char text[96];
  if (profile < GEN_PROFILE_COUNT) {
    lv_label_set_text(profileValue, GEN_PROFILES[profile].label);
  } else {
    lv_label_set_text(profileValue, "none");
  }

  snprintf(text, sizeof(text), "%s  %lu:%02lu",
           connected ? hmiRoastStateText(st.roastState) : "offline",
           (unsigned long)(st.sessionMs / 60000UL),
           (unsigned long)((st.sessionMs / 1000UL) % 60UL));
  lv_label_set_text(roastValue, text);

  /* live inputs */
  if (!connected || st.tempC10 == INT16_MIN) {
    lv_label_set_text(tempValue, "--");
  } else {
    char t[20];
    uiFmtTenths(t, sizeof(t), st.tempC10, false, " C");
    lv_label_set_text(tempValue, t);
  }

  const uint32_t sum = st.redHz + st.greenHz + st.blueHz;
  const uint32_t ratio1000 =
      sum ? (uint32_t)(((uint64_t)st.redHz * 1000UL) / sum) : 0;
  snprintf(text, sizeof(text), "score %u  %s", (unsigned)st.roastScore,
           hmiColorStatusText(st.colorStatus));
  lv_label_set_text(colorValue, text);
  snprintf(text, sizeof(text), "%lu.%03lu  clear %lu Hz",
           (unsigned long)(ratio1000 / 1000UL),
           (unsigned long)(ratio1000 % 1000UL), (unsigned long)st.clearHz);
  lv_label_set_text(ratioValue, text);

  if (st.gasOhmMilli == INT32_MIN) {
    lv_label_set_text(gasValue, "not available");
  } else {
    char gas[24];
    uiFmtGasKOhm(gas, sizeof(gas), st.gasOhmMilli, " kOhm");
    lv_label_set_text(gasValue, gas);
  }

  if (st.enoseTempC10 == INT16_MIN || st.humidityPct10 == INT16_MIN) {
    lv_label_set_text(bmeEnvValue, "--");
  } else {
    char et[16];
    char eh[16];
    uiFmtTenths(et, sizeof(et), st.enoseTempC10, false, " C");
    uiFmtTenths(eh, sizeof(eh), st.humidityPct10, false, " %");
    snprintf(text, sizeof(text), "%s / %s", et, eh);
    lv_label_set_text(bmeEnvValue, text);
  }

  /* hardware buttons: TCS3200 dark/white only while no roast runs */
  const bool idle = connected && !sessionLive(st);
  setEnabled(darkBtn, idle);
  setEnabled(whiteBtn, idle);
  setEnabled(bmeCheckBtn, connected);

  /* separate calibration-roast controls */
  if (lv_obj_is_valid(roastDutyValue)) {
    snprintf(text, sizeof(text), "DUTY %u%%", (unsigned)opDuty);
    lv_label_set_text(roastDutyValue, text);
  }
  setButtonColor(roastModeBtn,
                 (opMode == MODE_MANUAL) ? COLOR_ACCENT : COLOR_BG_BUTTON);
  const bool liveSession =
      connected && (st.roastState == ROAST_RUNNING || st.roastState == ROAST_HOLD);
  const bool dutyEnabled =
      connected && (liveSession ? (st.mode == MODE_MANUAL) : !sessionLive(st));
  setEnabled(roastProfileDropdown, idle);
  setEnabled(roastModeBtn, idle);
  setEnabled(roastDutyMinusBtn, dutyEnabled);
  setEnabled(roastDutyPlusBtn, dutyEnabled);
  setEnabled(roastStartBtn,
             idle && profile < GEN_PROFILE_COUNT && opMode == MODE_MANUAL);
  setEnabled(roastStopBtn, liveSession);

  /* stage grid */
  const bool live = connected &&
                    (st.roastState == ROAST_RUNNING || st.roastState == ROAST_HOLD);
  const bool cooling = connected && st.roastState == ROAST_COOLING;
  uint8_t required = 0;
  uint8_t done = 0;

  for (uint8_t i = 0; i < CAL_ROWS; i++) {
    const uint8_t stage = STAGE_ORDER[i];
    const bool relevant = stageRelevant(profile, stage);
    CalStageSummary summary;
    const bool have =
        profile < GEN_PROFILE_COUNT &&
        calStageSummary(cache.stages[stage], summary) && summary.present;

    if (relevant) {
      required++;
      if (have) done++;
    }

    if (lv_obj_is_valid(stageLabels[i])) {
      if (have) {
        snprintf(text, sizeof(text), "%s x%u", STAGE_BTN_NAMES[i],
                 (unsigned)summary.count);
        lv_label_set_text(stageLabels[i], text);
      } else {
        lv_label_set_text(stageLabels[i], STAGE_BTN_NAMES[i]);
      }
    }

    const bool allowed =
        relevant && (live || (cooling && stage == STAGE_DONE));
    setEnabled(stageBtns[i], allowed);
    if (!relevant) {
      setButtonColor(stageBtns[i], COLOR_BG_BUTTON);
    } else if (have) {
      setButtonColor(stageBtns[i], COLOR_SUCCESS);
    } else {
      setButtonColor(stageBtns[i], COLOR_BG_BUTTON);
    }
  }

  snprintf(text, sizeof(text), "Required stages: %u / %u",
           (unsigned)done, (unsigned)required);
  lv_label_set_text(progressValue, text);

  /* detail for the last captured stage */
  if (profile >= GEN_PROFILE_COUNT) {
    lv_label_set_text(detailValue, "No profile selected.");
  } else {
    const uint8_t idx = detailStage;
    CalStageSummary summary;
    if (idx < CAL_STAGE_COUNT &&
        calStageSummary(cache.stages[idx], summary) && summary.present) {
      char temp[16];
      char gas[20];
      uiFmtTenths(temp, sizeof(temp), summary.tempC10, false, " C");
      uiFmtGasKOhm(gas, sizeof(gas), summary.gasOhmMilli, " kOhm");
      snprintf(text, sizeof(text), "%s x%u  T %s\nratio %u.%03u  gas %s",
               STAGE_BTN_NAMES[idx], (unsigned)summary.count, temp,
               (unsigned)(summary.ratio1000 / 1000U),
               (unsigned)(summary.ratio1000 % 1000U), gas);
      lv_label_set_text(detailValue, text);
    } else {
      lv_label_set_text(detailValue, "No stage capture yet.");
    }
  }

  /* last calibration ack (hardware baseline / refusals) */
  LinkAck ack;
  uint8_t ackSerial = 0;
  if (hmiCopyAck(ack, ackSerial) && ackSerial != lastAckSerial) {
    lastAckSerial = ackSerial;
    if (ack.opcode >= OP_CAL_COLOR_DARK && ack.opcode <= OP_CAL_CAPTURE) {
      if (ack.opcode == OP_CAL_BME_CHECK) {
        snprintf(text, sizeof(text), "BME check: %s", ack.text);
      } else {
        snprintf(text, sizeof(text), "Last: %s (%s)", ack.text,
                 ack.result == ACK_OK ? "ok" : "refused");
      }
      lv_label_set_text(ackValue, text);
    }
  }
}
