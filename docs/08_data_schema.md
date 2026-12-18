# 08 — Data schema

**There is no recorded data.** This document therefore describes the schemas
that actually exist in the running system: the frames on the two links, the
enums they carry, and the compiled tables. It replaces the host-era schema
document, which described CSV/JSON session files that no longer have anything to
write them.

| What you might expect | Reality |
|---|---|
| Session metadata file (REQ-LOG-001) | `NOT-IMPLEMENTED` |
| Time-series CSV (REQ-LOG-002) | `NOT-IMPLEMENTED` — no SD writer |
| CSV/JSON export (REQ-LOG-003) | `NOT-IMPLEMENTED` |
| Research summary (REQ-LOG-005) | `NOT-IMPLEMENTED` |
| Event log | exists, but only as a **volatile ring buffer** on the panel (`hmi_data.*`) |

All field names below are the C identifiers in
`src/arduino/ColAromaticMainController/LinkFrames.h` (the panel carries an
identical copy in `src/esp/ColAromaticHMI/LinkFrames.h`). The structs describe
the **in-memory snapshot**; they are no longer memcpy'd onto the wire.

## 1. Wire conventions (both directions)

| Convention | Value | Why |
|---|---|---|
| Transport | UART, 115200 baud, 8N1 | Mega Serial1 (18/19) ↔ panel UART2 header (GPIO44/43) |
| Encoding | ASCII text, one record per line, `\n` terminated | readable in any serial terminal |
| Separator | comma; a text field is always last | text may contain spaces, not CR/LF |
| Reader | `readStringUntil('\n')` then trim | no blocking 1 s default; bounded timeout |
| Writer | `println()` | CR/LF terminates every record |
| Integrity | line tag + field count; unknown/malformed lines are dropped | no CRC on a short cable; a bad line changes nothing |
| Retransmission | `LINK_CMD_REPEATS` (3) identical `C` lines | a repeated sequence number is applied once |
| Watchdog | beacon/state silence (5 s) | panel loss removes heater authority |

## 2. Record tags

| Tag | Direction | Layout |
|---|---|---|
| `B` | panel → controller | `B,<uptimeMs>,<hmiVersion>` |
| `S` | controller → panel | `S,<32 integers>` (field order = `LinkState` order) |
| `C` | panel → controller | `C,<seq>,<opcode>,<a>,<b>` |
| `A` | controller → panel | `A,<seq>,<faults>,<result>,<opcode>,<text>` |
| `V` | controller → panel | `V,<sessionMs>,<value>,<type>,<a>,<b>,<text>` |
| `K` | controller → panel | `K,<26 integers>` (field order = `LinkCalCapture` order) |

A line is discarded unless its tag is known, every numeric field parses, and
the expected count is present (REQ-FW-004). A `C` sequence number that has
already been applied is re-ACKed rather than re-applied (REQ-FW-007). A `K`
line is emitted once after an accepted `OP_CAL_CAPTURE`; the panel also drops a
repeated `calSeq`.

**Persistent data:** roast-stage calibration captures are stored on the HMI in
ESP32 NVS (`Preferences` namespace `colcal`, one versioned blob per profile).
They are observations for later profile work, not session recordings.

## 3. Record kinds and payloads

| Tag | Name | Direction | Payload |
|---|---|---|---|
| `B` | `LINK_BEACON` | HMI → controller | `LinkBeacon` |
| `S` | `LINK_STATE` | controller → HMI | `LinkState` |
| `C` | `LINK_CMD` | HMI → controller | `LinkCmd` |
| `A` | `LINK_ACK` | controller → HMI | `LinkAck` |
| `V` | `LINK_EVENT` | controller → HMI | `LinkEvent` |
| `K` | `LINK_CAL_CAPTURE` | controller → HMI | `LinkCalCapture` |

### 3.1 `LinkBeacon` (HMI → controller)

| Field | Type | Meaning |
|---|---|---|
| `uptimeMs` | u32 | panel uptime |
| `hmiVersion` | u16 | panel firmware version |
| `reserved` | u16 | — |

### 3.2 `LinkState` (controller → HMI), sent every `LINK_STATE_PERIOD_MS` (500 ms)

| Field | Type | Unit / sentinel | Meaning |
|---|---|---|---|
| `uptimeMs` | u32 | ms | controller uptime |
| `sessionMs` | u32 | ms | roast elapsed (0 when idle) |
| `tempC10` | i16 | °C ×10, `INT16_MIN` = n/a | filtered temperature |
| `rorCpm10` | i16 | °C/min ×10, `INT16_MIN` = n/a | rate of rise |
| `setpointC10` | i16 | °C ×10 | current target (colour setpoint, trajectory or operator value) |
| `tempQuality` | u8 | `LinkTempQuality` | `TEMP_OK/DEGRADED/INVALID/STALE` |
| `roastState` | u8 | `LinkRoastState` | `IDLE/RUNNING/HOLD/COOLING/DONE` |
| `mode` | u8 | `LinkMode` | `MODE_MANUAL` / `MODE_AUTO` |
| `stage` | u8 | `LinkStage` | charge … done (8 labels) |
| `stageMethod` | u8 | `LinkStageMethod` | operator / temp minimum / colour trend / profile endpoint / acoustic / session |
| `stageConfirmed` | u8 | 0/1 | 1 = operator confirmed, 0 = estimated |
| `dutyCmd` | u8 | % | requested duty |
| `dutyApp` | u8 | % | applied duty after ceiling and min on/off shaping |
| `drumPct` | u8 | 0 or 100 | active-low D8 roasting-drum DC-motor relay: on/off only, never PWM |
| `relayOn` | u8 | 0/1 | actual heater SSR pin state |
| `profileIdx` | u8 | index into `GEN_PROFILES`, `LINK_PROFILE_NONE` = none | selected profile |
| `endpointPending` | u8 | 0/1 | controller is waiting for an operator confirmation |
| `faultsActive` | u16 | `LinkFaultBit` mask | currently active faults |
| `faultsLatched` | u16 | `LinkFaultBit` mask | latched until a cool reset |
| `clearHz` | u32 | Hz | TCS3200 clear channel, raw and uncalibrated |
| `gasOhmMilli` | i32 | mΩ, `INT32_MIN` = n/a | BME688 gas resistance |
| `colorStatus` | u8 | `LinkColorStatus` | calibration state (informational) |
| `roastScore` | u8 | 0..100, `255` = n/a | colour-based roast proxy |
| `dispenserOn` | u8 | 0/1 | TB6600/NEMA17 bean dispenser running (post-roast/idle only) |
| `dispenserDir` | u8 | 1 | dispense direction (single-direction motor) |
| `redHz`, `greenHz`, `blueHz` | u32 | Hz | raw TCS3200 channels |
| `humidityPct10`, `enoseTempC10` | i16 | % ×10, °C ×10; `INT16_MIN` = n/a | BME688 humidity and sensor temperature |
| `pressureHpa10` | u16 | hPa ×10, 0 = n/a | BME688 pressure |
| `dispenserSpeedSps` | i16 | steps/s | commanded dispenser speed |
| `reserved1` | u16 | — | zero; reserved for growth without a version bump |

### 3.3 `LinkCmd` (HMI → controller)

| Field | Type | Meaning |
|---|---|---|
| `opcode` | u8 | `LinkOpcode` (§4) |
| `a` | u8 | argument 0 (duty %, profile index, mode, stage, dispenser command) |
| `b` | i16 | argument 1 (setpoint °C ×10, dispenser speed override) |

### 3.4 `LinkAck` (controller → HMI)

| Field | Type | Meaning |
|---|---|---|
| `cmdSeq` | u32 | `seq` of the command being acknowledged |
| `faults` | u16 | fault mask at ack time |
| `result` | u8 | `ACK_OK` / `ACK_GATING` / `ACK_STATE` / `ACK_ARG` / `ACK_PROFILE` |
| `opcode` | u8 | echoed opcode |
| `text[24]` | char | human-readable refusal reason, NUL padded |

### 3.5 `LinkEvent` (controller → HMI)

| Field | Type | Meaning |
|---|---|---|
| `sessionMs` | u32 | roast elapsed when it happened |
| `value` | u16 | event-specific numeric evidence (e.g. applied duty ×10) |
| `type` | u8 | `LinkEventType` (§4) |
| `a`, `b` | u8 | event-specific (stage index, fault bit, end status) |
| `text[28]` | char | stage name / fault code / reason, NUL padded |

Events reach the panel's diagnostics screen and its volatile ring buffer.

### 3.6 `LinkCalCapture` (controller → HMI), `K` record

Sent at most once per accepted `OP_CAL_CAPTURE`, before the command ACK.

| Field | Type | Unit / sentinel | Meaning |
|---|---|---|---|
| `calSeq` | u32 | — | monotonic capture sequence (dedup on the panel) |
| `profileIdx` | u8 | index into `GEN_PROFILES` | active species/roast profile |
| `stage` | u8 | `LinkStage` | captured traditional roast stage |
| `sessionMs` | u32 | ms | roast elapsed when captured |
| `tempC10` | i16 | °C ×10 | filtered bean temperature |
| `rorCpm10` | i16 | °C/min ×10 | rate of rise at capture |
| `setpointC10` | i16 | °C ×10 | controller setpoint at capture |
| `dutyPct`, `drumPct` | u8 | % | commanded duty and active-low D8 roasting-drum relay state (`0`/`100`) |
| `redHz`, `greenHz`, `blueHz`, `clearHz` | u32 | Hz | raw TCS3200 channels |
| `ratio1000` | u16 | ×1000 | red / (red + green + blue) |
| `roastScore`, `colorStatus` | u8 | — | colour proxy and `LinkColorStatus` |
| `gasOhmMilli` | i32 | mΩ | BME688 gas resistance |
| `enoseTempC10`, `humidityPct10` | i16 | °C ×10, % ×10 | BME688 temperature and humidity |
| `pressureHpa10` | u16 | hPa ×10 | BME688 pressure |
| `enoseFlag`, `enoseWarmup`, `tempQuality`, `sampleCount`, `validFlags` | u8 | — | validity/quality evidence; `validFlags` bits 0 temp, 1 colour, 2 BME, 3 warm-up |
| `reserved` | u8 | — | zero |

The controller rejects a capture when no roast is live (except `DONE` during
cooling), when no profile is selected, or when temperature/colour/BME data is
invalid. The panel accumulates captures per profile+stage in NVS; the reset
control clears the selected profile after a confirmation popup.

## 4. Enumerations

| Enum | Values |
|---|---|
| `LinkFrameKind` | `BEACON=1`, `STATE=2`, `CMD=3`, `ACK=4`, `EVENT=5` |
| `LinkOpcode` | `START=1`, `HOLD=2`, `RESUME=3`, `COOL=4`, `ESTOP=5`, `RESET=6`, `SET_DUTY=7`, `SET_MODE=8`, `SELECT_PROFILE=9`, `CONFIRM_STAGE=10`, `CONFIRM_ENDPOINT=11`, `SET_SETPOINT=12`, `SET_FAN=13` (legacy percentage alias for the D8 roasting-drum relay), `PAIR=14` (argument must be `HMI_PAIR_MAGIC` 0x5A), `SET_DISPENSER=15` (`a`: 0 stop, 1 run; 2 rejected; idle/done only), `CAL_COLOR_DARK=16` (idle only), `CAL_COLOR_WHITE=17` (idle only), `CAL_BME_CHECK=18`, `CAL_CAPTURE=19` (`a` = `LinkStage`), `SET_HEATER_RELAY=20` (idle only; `a` = 0 off / 1 on), `SET_DRUM_RELAY=21` (idle only; `a` = 0 off / 1 on, active-low D8 roasting-drum relay) |
| `LinkAckResult` | `OK=0`, `GATING=1` (safety/latch/probe/link gate), `STATE=2` (wrong roast state), `ARG=3`, `PROFILE=4` |
| `LinkEventType` | `STAGE_CHANGE=1`, `FAULT_TRIP=2`, `COOLING_START=3`, `SESSION_END=4`, `ENDPOINT_PENDING=5`, `CRACK=6`, `SESSION_START=7`, `ROAST_HEARTBEAT=8`, `COOLING_UNVERIFIED=9`, `HEATER_COMMAND=10`, `DISPENSER=11`, `CAL_CAPTURE=12`, `DRUM_RELAY=13` |
| `LinkStage` | `CHARGE=0`, `TURNING_POINT=1`, `COLOR_CHANGE=2`, `FIRST_CRACK=3`, `MEDIUM_ROAST=4`, `SECOND_CRACK=5`, `DARK_ROAST=6`, `DONE=7` |
| `LinkStageMethod` | `OPERATOR=0`, `TEMP_MINIMUM=1`, `COLOR_TREND=2`, `PROFILE_ENDPOINT=3`, `ACOUSTIC=4`, `SESSION=5` |
| `LinkRoastState` | `IDLE=0`, `RUNNING=1`, `HOLD=2`, `COOLING=3`, `DONE=4` |
| `LinkMode` | `MANUAL=0`, `AUTO=1` |
| `LinkTempQuality` | `OK=0`, `DEGRADED=1`, `INVALID=2`, `STALE=3` |
| `LinkColorStatus` | `UNCALIBRATED=0`, `PROVISIONAL=1`, `VALIDATED=2`, `INVALID=3` |
| `LinkFaultBit` (u16 mask) | `F_TEMP_INVALID` 1<<0, `F_TEMP_STALE` 1<<1, `F_OVER_TEMP` 1<<2, `F_LOCAL_OVERTEMP` 1<<3, `F_ROR_RUNAWAY` 1<<4, `F_ESTOP` 1<<5, `F_HMI_LINK_LOST` 1<<6, `F_ENOSE_HOT` 1<<7 (warning only), `F_HOST_TIMEOUT` 1<<8, `F_MOTOR` 1<<9 (dispenser driver fault / not configured) |

## 5. USB serial frames (ASCII)

The bench port's schema is docs/05 §1: `T`, `C`, `E`, `H`, `K`, `ERR` frames and
the `#` banner, all comma-separated, one per line. The same conventions apply
(no substitution for missing values — the field is empty), but timestamps are
`millis()` and a consumer must use its own receipt time for staleness.

## 6. Compiled tables

### 6.1 `GenProfile` (`GenProfiles.h`, 12 entries)

| Field | Type | Meaning |
|---|---|---|
| `id`, `label` | str | e.g. `arabica-medium`, `Arabica / Medium` |
| `roastLevel` | u8 | 0 light, 1 medium, 2 dark |
| `status` | u8 | 0 provisional, 1 draft, 2 under_calibration, 3 validated, 4 deprecated — **all 12 are 0** |
| `traj`, `trajCount` | `GenTrajPoint*` | measured target trajectory; `NULL` on all 12 today |
| `chargeC`, `turnPointC`, `firstCrackC`, `secondCrackC` | °C | reference points; `NAN` = not measured |
| `endpointMethod` | u8 | 0 operator, 1 colour, 2 temperature, 3 time |
| `endpointTargetC`, `endpointMaxDurationS`, `endpointDeltaETol` | — | endpoint criterion; `NAN` where unused |
| `operatorConfirmRequired` | u8 | 1 on all 12 |
| `maxDutyPct`, `setpointMaxC` | % / °C | profile caps; `NAN` = none |
| `autoEligible` | u8 | **0 on all 12** — automatic mode cannot start |

`NAN` is the schema's "not measured" marker: `RoastControl` treats it as absent,
never as zero.

### 6.2 `FuzzyTable` (`Fuzzy.*` + `ColorSetpoint.cpp` + `GenFuzzy.h`)

Inputs (`id`, `umin`, `umax`, `enabled`, terms), rules (`id`, antecedent list of
`{input, term, negate}`, weight, consequent index) and output terms
(`name`, point list). Two tables exist: the colour→setpoint table in
`ColorSetpoint.cpp` (enabled, used) and the temperature→duty table in
`GenFuzzy.h` (present, not referenced by the shipped control law — docs/06 §4).

## 7. Extending the schema

1. Edit **both** copies of `LinkFrames.h` (`src/esp/ColAromatic/` and
   `src/esp/HMI/`) — they must stay byte-identical.
2. Prefer a `reserved` field over a layout change; a layout change requires a
   `LINK_VERSION` bump and reflashing **both** boards.
3. Add any new enum value at the end of its enum.
4. Update this document and docs/05 in the same change.
5. If a recorder is ever added (docs/01 §J), this document becomes the source of
   the column definitions — that is what it is here for.
