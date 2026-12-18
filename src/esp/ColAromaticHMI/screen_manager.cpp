#include "screen_manager.h"

#include <Arduino.h>

#include "alert_popup.h"
#include "analytics_screen.h"
#include "boot_screen.h"
#include "calibration_screen.h"
#include "control_screen.h"
#include "dashboard_screen.h"
#include "diagnostics_screen.h"
#include "lvgl_v8_port.h"
#include "ui_styles.h"
#include "ui_theme.h"

/*
 * Screen transitions deliberately free the outgoing screen before building the
 * incoming one. The LVGL heap on this panel is only 48 kB (see lv_conf.h); a
 * cross-fade keeps both screens alive and the DIAGNOSTICS screen was large
 * enough to exhaust it, which reset the panel. The tiny blank screen below is
 * the only thing that exists during the swap, so the allocator never has to
 * hold two full screens at once.
 */

static ScreenId currentScreen = SCREEN_BOOT;
static ScreenId pendingScreen = SCREEN_COUNT;
static bool transitionPending = false;
static lv_obj_t *blankScreen = NULL;

static lv_obj_t *createScreen(ScreenId id) {
  switch (id) {
    case SCREEN_BOOT: return createBootScreen();
    case SCREEN_DASHBOARD: return createDashboardScreen();
    case SCREEN_CONTROL: return createControlScreen();
    case SCREEN_ANALYTICS: return createAnalyticsScreen();
    case SCREEN_DIAGNOSTICS: return createDiagnosticsScreen();
    case SCREEN_CALIBRATION: return createCalibrationScreen();
    default: return NULL;
  }
}

static const char *screenName(ScreenId id) {
  switch (id) {
    case SCREEN_BOOT: return "BOOT";
    case SCREEN_DASHBOARD: return "DASHBOARD";
    case SCREEN_CONTROL: return "CONTROL";
    case SCREEN_ANALYTICS: return "ANALYTICS";
    case SCREEN_DIAGNOSTICS: return "DIAGNOSTICS";
    case SCREEN_CALIBRATION: return "CALIBRATION";
    default: return "UNKNOWN";
  }
}

/* Runs from the LVGL task after the button event has returned, so deleting the
   screen that owns the button is safe. */
static void performTransition(void *arg) {
  (void)arg;
  lvgl_port_lock(-1);

  const ScreenId id = pendingScreen;
  pendingScreen = SCREEN_COUNT;
  transitionPending = false;
  if (id >= SCREEN_COUNT) {
    lvgl_port_unlock();
    return;
  }

  /* An open alert lives on lv_layer_top(), so it would otherwise survive the
     transition and compete with the new screen for the same small LVGL heap.
     The condition that opened it is re-evaluated on the new screen. */
  dismissAlert();

  lv_obj_t *old = lv_scr_act();
  if (blankScreen != NULL) {
    lv_scr_load(blankScreen);  // the old screen is no longer active
  }
  if (old != NULL && old != blankScreen) {
    lv_obj_del(old);           // free its widgets before allocating the next
  }

  lv_obj_t *next = createScreen(id);
  if (next == NULL) {
    /* The old screen is already gone; leave the blank screen up and mark the
       state unknown so updateCurrentScreen() never touches stale pointers. */
    currentScreen = SCREEN_COUNT;
    Serial.println("[HMI] screen creation failed");
    lvgl_port_unlock();
    return;
  }

  /* Load without an animation: an in-flight screen animation keeps a
     reference to the screen we are about to delete, and this panel cannot
     afford the extra objects anyway. */
  lv_scr_load(next);
  currentScreen = id;
  Serial.printf("[HMI] screen: %s\n", screenName(id));

  lvgl_port_unlock();
}

void screenManagerInit() {
  lvgl_port_lock(-1);

  blankScreen = lv_obj_create(NULL);
  if (blankScreen != NULL) {
    lv_obj_add_style(blankScreen, &style_screen_bg, 0);
    lv_obj_set_scrollbar_mode(blankScreen, LV_SCROLLBAR_MODE_OFF);
  }

  lv_obj_t *boot = createScreen(SCREEN_BOOT);
  if (boot != NULL) {
    lv_scr_load(boot);
    currentScreen = SCREEN_BOOT;
    Serial.println("[HMI] screen: BOOT");
  }
  lvgl_port_unlock();
}

void loadScreen(ScreenId id) {
  if (id >= SCREEN_COUNT || id == currentScreen) return;

  /* A request that arrives while a swap is already queued replaces the
     destination instead of queueing a second swap. */
  pendingScreen = id;
  if (transitionPending) return;

  transitionPending = true;
  lvgl_port_lock(-1);
  lv_async_call(performTransition, NULL);
  lvgl_port_unlock();
}

ScreenId getCurrentScreen() { return currentScreen; }

void updateCurrentScreen() {
  lvgl_port_lock(-1);
  switch (currentScreen) {
    case SCREEN_BOOT: updateBootScreen(); break;
    case SCREEN_DASHBOARD: updateDashboardScreen(); break;
    case SCREEN_CONTROL: updateControlScreen(); break;
    case SCREEN_ANALYTICS: updateAnalyticsScreen(); break;
    case SCREEN_DIAGNOSTICS: updateDiagnosticsScreen(); break;
    case SCREEN_CALIBRATION: updateCalibrationScreen(); break;
    default: break;  // the boot screen is static
  }
  lvgl_port_unlock();
}

void backBtnCallback(lv_event_t *e) {
  (void)e;
  if (currentScreen == SCREEN_CALIBRATION) {
    loadScreen(SCREEN_DIAGNOSTICS);
  } else {
    loadScreen(SCREEN_DASHBOARD);
  }
}
