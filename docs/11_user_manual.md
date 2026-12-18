# 11 — Operator user manual

Audience: the researcher/operator running the prototype machine.
Read [13 — Known limitations](13_known_limitations.md) before interpreting any
value. There is **no browser, no PC and no app**: everything below happens on
the touch panel (`src/esp/HMI/`), which talks to the controller over ESP-NOW.

## 1. Powering up and pairing

1. Power the controller first, then the panel. The controller prints
   `# controller MAC AA:BB:CC:DD:EE:FF` on the USB serial port (115200), and the
   panel prints its own MAC the same way.
2. Each board must know the other's MAC. The controller reads `HMI_PEER_MAC` in
   `CONF.h`; the panel reads `CONTROLLER_PEER_MAC` in `esp_now_link.h`. Paste
   each MAC into the other firmware and reflash, **or** leave both zero and use
   the handshake: press **RE-PAIR** on the panel's diagnostics screen. That sends
   `OP_PAIR`, both ends forget their stored peer, and the panel adopts the first
   controller that answers its beacon with a valid STATE frame. The diagnostics
   screen shows both MACs so you can verify which board you are talking to.
3. Within 5 s of boot the panel must show live values. If the header reads
   `OFFLINE`, the radio link is not up — see §9 and docs/12.
4. The boot screen appears for 3 s, then the dashboard loads.

Nothing here needs an access point, an internet connection or a laptop. USB
serial is a **service port only**: it is for bench work (docs/05), and while a
roast is live the serial path cannot drive the heater, the D8 roasting-drum
relay or the TB6600 bean dispenser.

## 2. Screen map

| Screen | What it is for |
|---|---|
| **Boot** | splash, firmware version, 3 s timer |
| **Dashboard** | live values: temperature + target, RoR, applied duty, stage (confirmed/estimated), session time, profile, `temp/colour/gas` quality, raw sensor channels, endpoint banner, link state |
| **Control** | bean/roast profile picker, stage confirmation, manual duty **cap** slider, D8 drum relay toggle (idle only), START / STOP, and **DISPENSE** after cooling completes |
| **Curves** (analytics) | live charts: temperature + target, RoR, colour (clear channel), gas |
| **Diagnostics** (diag) | link state, pairing, self/peer MAC, frame age, sensor quality, TB6600 bean-dispenser controls, **manual heater/drum relay toggles**, **ACTIVE FAULTS**, **LATCHED FAULTS**, controller event log, RESET FAULTS, **SENSOR CALIBRATION** |
| **Sensor calibration** | TCS3200 dark/white baseline (idle only), BME688 check, and per-profile roast-stage capture buttons with NVS-backed averaging |

The **bottom bar** on the dashboard is always present during a session:
`START`, `HOLD`/`RESUME`, and `STOP` — the machine-stopping action is one tap
away from anywhere (REQ-GUI-010). The 220 V emergency stop is a separate,
physical switch; there is no panel E-STOP button.

## 3. Before every roast (pre-flight)

1. **Hardware checks.** Probe seated and reading a plausible ambient value;
   colour window clean; sampling tube clear; roasting-drum DC motor and relay
   free; TB6600/NEMA17 bean dispenser clear; E-stop reachable; the independent
   thermal cutoff present and untripped.
2. **Link.** Dashboard header shows a connected icon, not `OFFLINE`, and
   Diagnostics shows `connected`, `paired: yes`, and a frame age of "just now".
3. **Faults.** Diagnostics shows `none` under both ACTIVE and LATCHED faults.
   A latched fault blocks START until it is acknowledged **while the batch is
   cool** (RESET FAULTS refuses otherwise and tells you why).
4. **Quality.** Dashboard quality line reads `temp ok  colour …  gas …`. Colour
   is reported as `uncalibrated` by design — there is no colour calibration in
   this repository (docs/07), so colour is a trend, never a measurement.
5. **Profile.** Every shipped profile is `PROVISIONAL`, and the firmware ships
   in **timer roast mode** (`GEN_TIMER_ROAST_DEMO = 1`): the bean/roast profile
   selects a row from `GenTimerProfiles.h` and that table drives the stage
   timings, the per-phase **target temperature** and the drop. The heater is
   closed-loop — the PID drives the SSR duty to hold the bean temperature at
   the target for the current phase. The colour, gas and acoustic sensors keep
   reporting on the dashboard and Curves but do not set the target. See §4.
6. **Recording.** There is none. No SD card, no session file — whatever you see
   on Curves is lost when the panel powers off (docs/01 §J). Photograph the
   screens if you need evidence.

## 4. Starting a roast

This build runs the **timer roast demo engine**. The profile you pick selects one
row of `GenTimerProfiles.h` (see docs/02 §3A), and that row fixes everything:

| Field in the row | What it does |
|---|---|
| `turningPointS`, `colourChangeS`, `firstCrackS`, `mediumRoastS`, `secondCrackS`, `darkRoastS` | the instant, in seconds from START, at which each stage is entered. A `0` skips that stage |
| `dropS` | roast end — the controller goes to COOLING by itself, no operator confirmation |
| `earlyTargetC`, `midTargetC`, `developmentTargetC` | the **target bean temperature** (°C) before 45 % of the roast, from 45 % to 75 %, and after 75 %. The PID holds the thermocouple at the target for the active phase |
| `coolingS` | how long cooling runs |

The heater is closed-loop: the PID drives the SSR duty to hold the bean
temperature at the target for the current phase. The stage card on the dashboard
shows the stage name with `timer` underneath, so it is always clear the stage
advances on the clock, while the temperature is held by the PID.

1. Open **Control** and pick a bean/roast combination from the profile grid; the
   `current:` line confirms what is loaded. The profile is the only choice that
   changes the roast.
2. Optionally move the **duty cap** slider. A non-zero value only *lowers* the
   PID ceiling — it slows a batch down but can never change the target
   temperature. Leave it at 0 to let the profile run as written.
3. Press **START**. If the controller refuses, the reason appears immediately as
   a popup — see §7.
4. The profile is now **fixed for the life of the session**; changing it is
   refused until the roast ends (REQ-CTRL-005).

The **MANUAL / AUTOMATIC** buttons are still on the Control screen because the
sensor engine (`GEN_TIMER_ROAST_DEMO = 0` in `GenConfig.h`) uses them. In timer
mode they have no effect on the heater: the target always comes from the profile
row and the PID always closes the loop on the thermocouple.

## 5. During the roast

* Watch **temperature against target** and the **RoR** curve on Curves. Charts
  only advance while telemetry is arriving, and they restart when you re-open
  the screen.
* **Stage** advances automatically only where the sensors support it (turning
  point from the temperature history). Everything else is yours: pick the stage
  on the Control screen and press **CONFIRM**. First and second crack should
  always be confirmed by an operator — the acoustic path is disabled by default.
* The stage card shows the stage name and `confirmed` or `estimated`. Never
  quote an estimate as an observation; the method behind it is in the event log.
* **HOLD** sets duty to 0 % while monitoring and the 37 rpm D8 roasting-drum
  DC motor continues mixing; **RESUME** returns to the previous mode with a
  clean controller state.
* **STOP** ends the roast **immediately** in the shipped timer demo mode: the
  heater SSR duty and the 37 rpm D8 roasting-drum relay both turn off at once
  and the session goes straight to `DONE`, so the dashboard **START** button
  reappears right away and you can start the next batch. The session clock
  freezes at the moment you press STOP, so it keeps showing the roast duration.
  (The old behaviour — drum kept mixing through a fixed cool-down — only
  happens on the sensor-engine build, `GEN_TIMER_ROAST_DEMO = 0`.)
* Use the **physical 220 V emergency stop** if there is any doubt about the
  heater. It removes power independently of the panel; the firmware E-stop
  input (`CMD,ESTOP`) remains available for testing but is not a panel button.
* If the temperature probe fails, the heater drops **on the controller**, the
  session is aborted to cooling, and an event is pushed to the panel. Heating
  does not resume by itself when the probe comes back — a fresh START is needed.
* If the link drops, the header shows `OFFLINE`/`LINK LOST`; the controller
  removes heater authority after 5 s of silence by itself, without the panel
  asking it to.

## 6. Ending the roast

* Maximum duration ends the run by itself; every other endpoint criterion only
  raises a **pending endpoint**, which you confirm with the endpoint button.
  Until you confirm, nothing ends the roast (REQ-STAGE-007).
* The completion popup appears only after the stopping conditions are met
  (REQ-GUI-006) and shows the session time. It is the only summary you get:
  there is no export and no file (REQ-GUI-007 `PARTIAL`, REQ-GUI-008
  `NOT-IMPLEMENTED`).
* Record the trial-sheet entries from docs/10 by hand or from photographs.

## 7. Refusals you will see

The controller answers every command with an ACK and a reason string; the panel
turns that into a popup. Typical texts:

| Message | Meaning | Action |
|---|---|---|
| `SAFETY_LATCHED` | a latched fault is present | clear it on Diagnostics while cool |
| `PROFILE_NOT_ELIGIBLE` / auto refused | the profile is `PROVISIONAL`, `autoEligible = 0` | use MANUAL |
| `BAD_PROFILE` / `BAD_ARG` | index or value out of range | reselect on the Control screen |
| `SESSION_ACTIVE` | a session is already running, or serial tried to drive outputs during one | stop it first |
| `STATE`-class refusal (e.g. resume while not on hold) | the command does not apply to the current state | check the state on the dashboard |
| `ESTOP_STILL_ACTIVE` | the E-stop input is still held | release the switch, then retry |
| `RESET` refused while hot | latched fault and the batch is above the release temperature | wait for it to cool |

## 7A. Manual relay controls

On **Diagnostics → MANUAL RELAYS (idle only)** the panel has an on/off switch
for each relay:

* **HEATER SSR D6/D7** — manual heater SSR output. It is enabled only with a
  live controller link, no active/held/cooling roast, no latched fault, and a
  valid thermocouple reading. The same safety interlocks still drop the output
  if the probe becomes invalid or the link goes quiet.
* **DRUM RELAY D8 active-low** — manual output for the 37 rpm DC roasting-drum
  motor. It is enabled only while no roast is live, with a live link and no
  latched fault, and drops automatically on a fault latch or when both command
  links go quiet. The **DRUM RELAY D8 (on/off)** switch on the Control screen
  drives the same active-low output while idle. During a live roast the D8
  relay is owned automatically by the controller: on through `RUNNING`, `HOLD`
  and `COOLING`, then off when cooling reaches `DONE`.

Both switches show the controller's reported output state (not a local
optimistic state). During a roast the controller owns the outputs; the switches
are disabled and any manual relay request is refused with `SESSION_ACTIVE`.

### Bean dispenser (TB6600/NEMA17, after roasting)

The TB6600/NEMA17 motor is now the **coffee-bean dispenser**, not the roasting
drum. It is never driven during a live roast or cooling. Once cooling completes
(the controller state is `DONE`), the Control screen's action row offers
**DISPENSE** alongside **START**:

1. Confirm the beans are cool and a container is under the dispenser.
2. Press **DISPENSE** to run the NEMA17 forward; the button turns red and reads
   **STOP DISP.** while the controller reports the dispenser running.
3. Press **STOP DISP.** to stop dispensing. The motor is single-direction only;
   there is no reverse command.

The button is hidden while `IDLE` (so green beans cannot be dumped by accident)
and during the roast. Diagnostics also provides **BEAN DISPENSER (TB6600,
idle/done)** STOP / DISPENSE buttons for bench testing. Any latch, E-stop, live
roast, or loss of both command links stops and clears the dispenser; starting a
roast also stops it. The controller rejects dispenser commands during a live
session with `SESSION_ACTIVE`.

On the Mega USB service port the manual controls are available:
`SET,SSR,0|1` (alias of `SET,HEATER,0|1`), `SET,DRUM,0|1` (aliases
`SET,MOTOR,0|1` and `SET,RELAY,0|1`, with `SET,FAN,<0..100>` kept as a legacy
alias) for the D8 drum relay, and `SET,DISPENSE,0|1` for the TB6600/NEMA17 bean
dispenser. A recognized command refreshes the serial watchdog; with no panel
attached, repeat it within 3 s to keep the output on.

## 7B. Sensor calibration screen

Open **Diagnostics → SENSOR CALIBRATION**. The controller owns capture,
command validation and safety interlocks; this screen only sends operator
requests (including its separate roast bar) and displays telemetry. The
controller can refuse any request.

* **Hardware baseline (idle only).** With the drum stopped and no roast
  session active, use **COLOUR DARK** (sensor covered / dark reference) and
  **COLOUR WHITE** (white reference under the normal lamp). These call the
  controller's TCS3200 reference capture and persist the baseline in the
  controller's EEPROM. **BME688 CHECK** reports `BME_OK` or `BME_WARMING` /
  `BME_INVALID`. The last acknowledgement is shown beneath the buttons.
* **Separate calibration-roast controls.** The bottom **ROAST** bar on this
  screen has its own profile dropdown, **MANUAL** mode selector, duty `−`/`+`
  buttons, **START**, and **STOP**. Select the bean profile and duty (5 % steps,
  capped at the controller ceiling), tap **MANUAL**, then **START**. The
  controller still owns every interlock and can refuse the command; **STOP**
  sends the normal stop/cooldown command during a running or held roast.
  Raw-sensor baseline buttons remain idle-only while this bar starts/stops the
  calibration roast.
* **Roast-stage capture.** Select the bean species/roast profile on the
  Control screen or in the calibration **ROAST** bar, start the roast (from
  either screen), and keep this calibration screen open while it runs. At
  each traditional stage press the matching button:
  `CHARGE`, `TURN PT`, `COLOUR CHG`, `1ST CRACK`, `MEDIUM`, `2ND CRACK`,
  `DARK ROAST`, or `DROP/DONE`. Buttons irrelevant to the profile's roast
  level (e.g. `2ND CRACK` for a Light profile) stay disabled.
  `DROP/DONE` also remains available during cooling.
* **Multiple captures (aggregate).** Pressing a stage button again during
  another roast adds another observation to that profile+stage. The button
  shows `xN`, and the detail line shows the running averages for temperature,
  browning ratio and BME gas resistance. Captures are stored in the panel's
  NVS and survive reboot.
* **Reset.** **RESET PROFILE** clears every stage capture for the currently
  selected profile after a confirmation popup. It is refused while a roast is
  active.

Required stages by roast level: Light — Charge, Turning Point, Colour Change,
First Crack, Drop; Medium — add Medium; Dark — add Medium, Second Crack and
Dark Roast.

## 8. Faults

Bits shown under ACTIVE and LATCHED on the Diagnostics screen:

| Bit | Meaning | What the machine does |
|---|---|---|
| `F_TEMP_INVALID` | no usable thermocouple reading | heater off, session aborted to cooling |
| `F_TEMP_STALE` | readings stopped arriving | same as above |
| `F_OVER_TEMP` | process limit reached | **latched**, heater off until reset while cool |
| `F_LOCAL_OVERTEMP` | firmware backstop (`CONF.h`) | heater off; clears on hysteresis |
| `F_ROR_RUNAWAY` | RoR above limit for 3 consecutive sensor ticks | **latched** |
| `F_ESTOP` | E-stop input or operator command | **latched**; release gated on temperature |
| `F_HMI_LINK_LOST` | no panel frame for 5 s | heater authority removed |
| `F_HOST_TIMEOUT` | no recognised serial frame for 3 s after a host was live | heater authority removed |
| `F_ENOSE_HOT` | e-nose sensor above its limit | **warning only** — no heater interlock |

Latched faults need **RESET FAULTS** while the machine is cool; active faults
clear when their condition clears. A trip always clears the duty request too, so
the heater never restarts by itself.

## 9. Common panel symptoms

Full table in docs/12. The three you will hit most:

| Symptom | Likely cause | Action |
|---|---|---|
| `OFFLINE` and `--` everywhere | peer MAC wrong, boards on different channels, or the panel booted before the controller | check both MACs, reflash, power the controller first |
| Charts frozen | no telemetry since the screen was opened | check link age on Diagnostics |
| Values stuck at `--` | controller has no valid probe | see §8, check the thermocouple wiring |

## 10. After the roast

1. Confirm cooling finished and the batch is cool before touching anything.
2. Record the trial sheet (docs/10) from what you saw; nothing is stored.
3. Clean the colour window and note it in the maintenance log.
4. If you used the USB service port, note that a session already active makes
   `SET_HEATER`/`SET_DRUM`/`SET_DISPENSE` (and legacy aliases) fail with
   `SESSION_ACTIVE` - that is intentional.

## 11. Maintenance schedule

| Interval | Task |
|---|---|
| Every roast | clean the colour window, check the sampling tube, check the probe connector |
| Every 10 roasts | verify the thermocouple in ice/boiling water; inspect wiring and terminals |
| Monthly | inspect the SSR heatsinks and the enclosure earth |
| Before each trial campaign | trip the hardware thermal cutoff deliberately; verify earth continuity |
| Whenever firmware is re-flashed | re-check the pairing (both MACs), re-run the pre-flight checks, and run a supervised no-bean roast before trusting automatic mode |
