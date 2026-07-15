// ============================================================================
//  MotorControl.cpp — ESP32-C6 Automated Window Blinds (v4.1 Smart Homing)
// ============================================================================

#include "MotorControl.h"
#include <string.h>
#include <esp_system.h>

MotorControl::MotorControl()
    : _driver(&Serial1, R_SENSE, DRIVER_ADDRESS)
    , _stepper(nullptr)
    , _stallThresholdUp(DEFAULT_STALL_UP)
    , _stallThresholdDown(DEFAULT_STALL_DOWN)
    , _totalTravel(DEFAULT_TRAVEL_STEPS)
    , _state(SystemState::UNINITIALIZED)
    , _isCalibrated(false)
    , _positionKnown(false)
    , _faultReason(FaultReason::NONE)
    , _quickHome(false)
    , _hasPendingTarget(false)
    , _pendingTargetPercent(0)
    , _wigglePhase(WigglePhase::DOWN)
    , _tunePhase(TunePhase::UP)
    , _limitSearchPhase(LimitSearchPhase::APPROACH)
    , _suspectedLimitPos(0)
    , _phaseStartPos(0)
    , _phaseStartMs(0)
    , _phaseTimeoutMs(0)
    , _stallDebounceCount(0)
    , _lastSgPollMs(0)
    , _moveStartMs(0)
    , _moveTimeoutMs(0)
    , _sgSum(0)
    , _sgCount(0)
    , _sgRollingIdx(0)
    , _sgRollingCount(0)
    , _sgRollingSum(0)
    , _bootTimerActive(false)
    , _bootTimerStart(0)
    , _lastSavedPos(-1)
    , _nvsCalibrationDirty(false)
    , _lastUartHealthCheckMs(0)
    , _consecutiveQuickHomeFails(0)
    , _verifyRetryCount(0)
    , _quickHomeCount(0)
    , _lossOfLoadTriggered(false)
{
    // Initialize rolling window array to prevent unexpected data access
    memset(_sgRollingWindow, 0, sizeof(_sgRollingWindow));
}

void MotorControl::init() {
    // PIN_EN is already secured early in setup()
    
    handlePowerCycleReset();

    _driver.begin();
    delay(10);
    
    // Initialize stepper engine completely even if UART test hasn't passed,
    // so we don't leave `_stepper` as a nullptr locking out later recoveries.
    _engine.init();
    _stepper = _engine.stepperConnectToPin(PIN_STEP);
    if (_stepper) {
        _stepper->setDirectionPin(PIN_DIR);
        _stepper->setSpeedInHz(MOTOR_SPEED);
        _stepper->setAcceleration(MOTOR_ACCEL);
    } else {
        Serial.println("[Motor] FAULT: Failed to connect stepper to pin!");
        triggerFault(FaultReason::UART_ERROR);
        return;
    }

    bool homed = loadState();

    uint8_t connResult = _driver.test_connection();
    if (connResult == 0) {
        Serial.println("[Motor] TMC2209 UART link verified.");
    } else {
        Serial.println("[Motor] FAULT: TMC2209 UART connection failed!");
        triggerFault(FaultReason::UART_ERROR);
        return;
    }

    configureDriver();

    if (homed) {
        Serial.println("[Motor] Restored position from NVS — skipping calibration.");
        _state = SystemState::READY;
        enableMotor(); // Lock motor to safe holding current
    } else {
        _stepper->setCurrentPosition(0); // Zero it out unconditionally ONLY if we didn't restore from NVS
        Serial.println("[Motor] No saved position — initiating homing sequence.");
        // Pass `true` to quick-home if thresholds exist in memory
        beginHoming(true);
    }
}

void MotorControl::handlePowerCycleReset() {
    esp_reset_reason_t reason = esp_reset_reason();
    
    // Increment boot count ONLY for physical power cycles or hard resets,
    // avoiding brownouts or software crashes wiping user settings.
    if (reason == ESP_RST_POWERON || reason == ESP_RST_EXT) {
        _prefs.begin(NVS_NAMESPACE, false);
        uint8_t bootCount = _prefs.getUChar(NVS_KEY_BOOTS, 0);
        bootCount++;
        
        Serial.printf("[Motor] Valid reset reason (%d). Boot count: %u/%u\n", reason, bootCount, BOOT_COUNT_THRESHOLD);
        
        if (bootCount >= BOOT_COUNT_THRESHOLD) {
            Serial.println("[Motor] !!! RAPID BOOT SEQUENCE DETECTED !!! Wiping motor calibration.");
            _prefs.end();
            wipeCalibration(); 
        }
        
        _prefs.putUChar(NVS_KEY_BOOTS, bootCount);
        _prefs.end();
        
        _bootTimerActive = true;
    } else {
        Serial.printf("[Motor] Reset reason (%d) ignored for boot count.\n", reason);
    }
}

void MotorControl::startBootTimer() {
    if (_bootTimerActive) {
        _bootTimerStart = millis();
    }
}

void MotorControl::tickBootTimer() {
    if (_bootTimerActive && (millis() - _bootTimerStart >= BOOT_COUNT_WINDOW_MS)) {
        _bootTimerActive = false;
        _prefs.begin(NVS_NAMESPACE, false);
        _prefs.putUChar(NVS_KEY_BOOTS, 0);
        _prefs.end();
        Serial.println("[Motor] Boot window passed. Resetting boot count.");
    }
}

void MotorControl::triggerFault(FaultReason reason) {
    _state = SystemState::FAULT;
    _faultReason = reason;
    _positionKnown = false;
    
    // Explicitly maintain holding torque for all faults (including UART_ERROR) 
    // to prevent gravity drop. The driver automatically drops to ihold when steps stop.
    Serial.println("[Motor] Fault detected: Maintaining ihold torque to prevent gravity drop.");
    enableMotor();
    
    if (_quickHome) {
        _consecutiveQuickHomeFails++;
        if (_consecutiveQuickHomeFails >= 2) {
            Serial.println("[Motor] Multiple quick-home failures detected. Forcing full recalibration on next attempt.");
            _isCalibrated = false;
            _nvsCalibrationDirty = true;
            _consecutiveQuickHomeFails = 0;
            saveState();
        }
    }
    
    _hasPendingTarget = false;
}

void MotorControl::configureDriver() {
    _driver.toff(4);
    _driver.rms_current(MOTOR_CURRENT_MA); // This automatically sets ihold to 50% of irun
    _driver.mstep_reg_select(true);
    _driver.microsteps(MICROSTEPS);
    _driver.en_spreadCycle(false);
    _driver.pwm_autoscale(true);
    _driver.TCOOLTHRS(0xFFFFF);
}

void MotorControl::enableMotor() { 
    // TMC2209 automatically drops to standstill current (ihold) when steps stop.
    // Driving PIN_EN LOW maintains holding torque to prevent gravity backdriving.
    digitalWrite(PIN_EN, LOW); 
}

void MotorControl::disableMotor() {
    // Explicitly release driver torque
    digitalWrite(PIN_EN, HIGH);
}

void MotorControl::update() {
    // Runtime UART Health Check
    if (_state == SystemState::WIGGLE_TEST || _state == SystemState::AUTOTUNING || 
        _state == SystemState::HOMING_UP || _state == SystemState::AUTOCALIBRATE_DOWN || 
        _state == SystemState::MOVING) {
        
        uint32_t now = millis();
        if (now - _lastUartHealthCheckMs > 1000) {
            _lastUartHealthCheckMs = now;
            if (_driver.test_connection() != 0) {
                Serial.println("[Motor] FAULT: UART connection lost mid-operation!");
                if (_stepper) _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
                triggerFault(FaultReason::UART_ERROR);
                return;
            }
        }
    }

    switch (_state) {
        case SystemState::UNINITIALIZED: break;
        case SystemState::WIGGLE_TEST: handleWiggleTest(); break;
        case SystemState::AUTOTUNING: handleAutoTuning(); break;
        case SystemState::HOMING_UP: handleLimitSearch(false); break;
        case SystemState::AUTOCALIBRATE_DOWN: handleLimitSearch(true); break;
        case SystemState::READY: break;
        case SystemState::MOVING: handleMoving(); break;
        case SystemState::FAULT: break;
    }
    
    // Check dynamic wall-clock timeout for homing phases
    if (_state == SystemState::WIGGLE_TEST || _state == SystemState::AUTOTUNING || 
        _state == SystemState::HOMING_UP || _state == SystemState::AUTOCALIBRATE_DOWN) {
        checkHomingTimeout();
    }
}

void MotorControl::checkHomingTimeout() {
    if (millis() - _phaseStartMs > _phaseTimeoutMs) {
        Serial.println("[Motor] FAULT: Homing phase timed out (wall-clock)!");
        if (_stepper) _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
        triggerFault(FaultReason::TIMEOUT);
    }
}

// ============================================================================
//  Smart Homing Phases
// ============================================================================

void MotorControl::beginHoming(bool quick) {
    if (_state != SystemState::UNINITIALIZED && _state != SystemState::READY && _state != SystemState::FAULT) return;
    
    if (_state == SystemState::FAULT && _faultReason == FaultReason::UART_ERROR) {
        if (_driver.test_connection() != 0) {
            Serial.println("[Motor] FAULT: TMC2209 UART connection still dead. Ignoring homing command.");
            return;
        } else {
            Serial.println("[Motor] UART recovered. Clearing fault.");
            _faultReason = FaultReason::NONE;
            // Restore driver registers before starting movement again
            configureDriver();
        }
    }

    // Test UART connection again just in case
    if (_driver.test_connection() != 0) {
        Serial.println("[Motor] FAULT: TMC2209 UART connection failed during re-home!");
        triggerFault(FaultReason::UART_ERROR);
        return;
    }

    _quickHome = (quick && _isCalibrated);

    // Force periodic full recalibration to refresh stall thresholds against drift
    if (_quickHome) {
        _quickHomeCount++;
        if (_quickHomeCount >= QUICK_HOME_FULL_RECAL_INTERVAL) {
            Serial.println("[Motor] Periodic full recalibration to refresh stall thresholds.");
            _quickHome = false;
            _quickHomeCount = 0;
        }
    }

    _positionKnown = false;
    _prefs.begin(NVS_NAMESPACE, false);
    if (_prefs.getBool(NVS_KEY_HOMED, false) != false) {
        _prefs.putBool(NVS_KEY_HOMED, false);
    }
    _prefs.end();

    enableMotor();
    _driver.en_spreadCycle(false);

    if (_quickHome) {
        Serial.println("\n[Motor] === QUICK RE-HOME (TOP ONLY) ===");
        startHomingUp();
    } else {
        Serial.println("\n[Motor] === SMART CALIBRATION SWEEP START ===");
        startWiggleTest();
    }
}

void MotorControl::startWiggleTest() {
    if (!_stepper) return;
    Serial.println("[Motor] Phase 1: Wiggle Test (Safe Clearance Probing)...");
    _state = SystemState::WIGGLE_TEST;
    _wigglePhase = WigglePhase::DOWN;
    _phaseStartMs = millis();
    // Update timeout constraint scaling to account for the slower WIGGLE_SPEED
    _phaseTimeoutMs = static_cast<uint32_t>((WIGGLE_STEPS * 1000 / WIGGLE_SPEED) * 2.0f) + 5000;
    _phaseStartPos = 0;
    _stallDebounceCount = 0;
    resetSgRollingWindow();
    
    // Slow down for tight binary limit-probe checks
    _stepper->setSpeedInHz(WIGGLE_SPEED);
    _stepper->setCurrentPosition(0);
    _stepper->moveTo(WIGGLE_STEPS); // Down
}

void MotorControl::handleWiggleTest() {
    if (!_stepper) return;
    uint32_t now = millis();
    bool poll = (now - _lastSgPollMs >= SG_POLL_INTERVAL_MS);
    if (poll) _lastSgPollMs = now;

    int32_t pos = _stepper->getCurrentPosition();

    if (_wigglePhase == WigglePhase::DOWN) {
        // Enforce tight WIGGLE_IGNORE_STEPS for minimal blind spots
        if (poll && abs(pos - _phaseStartPos) > WIGGLE_IGNORE_STEPS) {
            if (checkStallDebounced(_stallThresholdDown)) {
                Serial.println("[Motor] Start near bottom limit detected! Backing off UP.");
                _stepper->forceStopAndNewPosition(pos);
                _wigglePhase = WigglePhase::BACKOFF_UP;
                _phaseStartPos = pos;
                resetSgRollingWindow();
                _stepper->moveTo(pos - WIGGLE_BACKOFF);
                return;
            }
        }
        if (!_stepper->isRunning()) {
            _wigglePhase = WigglePhase::UP;
            _stepper->setCurrentPosition(0);
            _phaseStartPos = 0;
            _stallDebounceCount = 0;
            resetSgRollingWindow();
            _stepper->moveTo(-WIGGLE_STEPS); // Up
        }
    } else if (_wigglePhase == WigglePhase::BACKOFF_UP) {
        if (poll && abs(pos - _phaseStartPos) > WIGGLE_IGNORE_STEPS) {
            if (checkStallDebounced(_stallThresholdUp)) {
                Serial.println("[Motor] FAULT: Stalled during wiggle backoff UP!");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
        if (!_stepper->isRunning()) {
            _wigglePhase = WigglePhase::UP;
            _stepper->setCurrentPosition(0);
            _phaseStartPos = 0;
            _stallDebounceCount = 0;
            resetSgRollingWindow();
            _stepper->moveTo(-WIGGLE_STEPS); // Up
        }
    } else if (_wigglePhase == WigglePhase::UP) {
        if (poll && abs(pos - _phaseStartPos) > WIGGLE_IGNORE_STEPS) {
            if (checkStallDebounced(_stallThresholdUp)) {
                Serial.println("[Motor] Start near top limit detected! Backing off DOWN.");
                _stepper->forceStopAndNewPosition(pos);
                _wigglePhase = WigglePhase::BACKOFF_DOWN;
                _phaseStartPos = pos;
                resetSgRollingWindow();
                _stepper->moveTo(pos + WIGGLE_BACKOFF);
                return;
            }
        }
        if (!_stepper->isRunning()) startAutoTuning();
    } else if (_wigglePhase == WigglePhase::BACKOFF_DOWN) {
        if (poll && abs(pos - _phaseStartPos) > WIGGLE_IGNORE_STEPS) {
            if (checkStallDebounced(_stallThresholdDown)) {
                Serial.println("[Motor] FAULT: Stalled during wiggle backoff DOWN!");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
        if (!_stepper->isRunning()) startAutoTuning();
    }
}

void MotorControl::startAutoTuning() {
    if (!_stepper) return;
    Serial.println("[Motor] Phase 2: Asymmetrical Gravity Auto-Tuning...");
    _state = SystemState::AUTOTUNING;
    _tunePhase = TunePhase::UP;
    _phaseStartMs = millis();
    _phaseTimeoutMs = static_cast<uint32_t>((AUTOTUNE_STEPS * 1000 / MOTOR_SPEED) * 2.0f) + 5000;
    _sgSum = 0; _sgCount = 0;
    resetSgRollingWindow();
    _stepper->setSpeedInHz(MOTOR_SPEED);
    _stepper->setCurrentPosition(0);
    _phaseStartPos = 0;
    _stepper->moveTo(-AUTOTUNE_STEPS); // Up
}

void MotorControl::handleAutoTuning() {
    if (!_stepper) return;
    uint32_t now = millis();
    bool poll = (now - _lastSgPollMs >= SG_POLL_INTERVAL_MS);
    if (poll) _lastSgPollMs = now;

    if (_tunePhase == TunePhase::UP) {
        if (poll && abs(_stepper->getCurrentPosition() - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            uint16_t sg = _driver.SG_RESULT();
            if (sg < MIN_STALL_THRESHOLD) {
                _stallDebounceCount++;
                if (_stallDebounceCount >= STALL_DEBOUNCE_COUNT) {
                    Serial.println("[Motor] FAULT: Obstruction detected during Auto-Tune UP!");
                    _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
                    triggerFault(FaultReason::OBSTRUCTION);
                    return;
                }
            } else {
                _stallDebounceCount = 0;
                if (sg >= MIN_VALID_SG_READING) {
                    _sgSum += sg;
                    _sgCount++;
                }
            }
        }
        if (!_stepper->isRunning()) {
            uint32_t baseline;
            if (_sgCount > 0) {
                baseline = _sgSum / _sgCount;
                _stallThresholdUp = static_cast<uint16_t>(baseline * AUTOTUNE_MARGIN_UP);
            } else {
                Serial.println("[Motor] WARNING: No valid SG readings during autotune UP! Load too light?");
                _stallThresholdUp = DEFAULT_STALL_UP;
                baseline = static_cast<uint32_t>(_stallThresholdUp / AUTOTUNE_MARGIN_UP);
            }
            
            if (_stallThresholdUp < MIN_STALL_THRESHOLD) _stallThresholdUp = MIN_STALL_THRESHOLD;
            if (_stallThresholdUp > MAX_STALL_THRESHOLD) _stallThresholdUp = MAX_STALL_THRESHOLD;
            
            Serial.printf("[Motor] Tune UP Complete: Base=%u -> Thr=%u\n", (unsigned int)baseline, (unsigned int)_stallThresholdUp);
            _tunePhase = TunePhase::DOWN;
            _sgSum = 0; _sgCount = 0;
            _stepper->setCurrentPosition(0);
            _phaseStartPos = 0;
            _stallDebounceCount = 0;
            _phaseStartMs = millis();
            resetSgRollingWindow();
            _stepper->moveTo(AUTOTUNE_STEPS); // Down
        }
    } else if (_tunePhase == TunePhase::DOWN) {
        if (poll && abs(_stepper->getCurrentPosition() - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            uint16_t sg = _driver.SG_RESULT();
            if (sg < MIN_STALL_THRESHOLD) {
                _stallDebounceCount++;
                if (_stallDebounceCount >= STALL_DEBOUNCE_COUNT) {
                    Serial.println("[Motor] FAULT: Obstruction detected during Auto-Tune DOWN!");
                    _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
                    triggerFault(FaultReason::OBSTRUCTION);
                    return;
                }
            } else {
                _stallDebounceCount = 0;
                if (sg >= MIN_VALID_SG_READING) {
                    _sgSum += sg;
                    _sgCount++;
                }
            }
        }
        if (!_stepper->isRunning()) {
            uint32_t baseline;
            if (_sgCount > 0) {
                baseline = _sgSum / _sgCount;
                _stallThresholdDown = static_cast<uint16_t>(baseline * AUTOTUNE_MARGIN_DOWN);
            } else {
                Serial.println("[Motor] WARNING: No valid SG readings during autotune DOWN! Load too light?");
                _stallThresholdDown = DEFAULT_STALL_DOWN;
                baseline = static_cast<uint32_t>(_stallThresholdDown / AUTOTUNE_MARGIN_DOWN);
            }
            
            if (_stallThresholdDown < MIN_STALL_THRESHOLD) _stallThresholdDown = MIN_STALL_THRESHOLD;
            if (_stallThresholdDown > MAX_STALL_THRESHOLD) _stallThresholdDown = MAX_STALL_THRESHOLD;
            
            Serial.printf("[Motor] Tune DOWN Complete: Base=%u -> Thr=%u\n", (unsigned int)baseline, (unsigned int)_stallThresholdDown);
            startHomingUp();
        }
    }
}

void MotorControl::startHomingUp() {
    if (!_stepper) return;
    Serial.println("[Motor] Phase 3: Finding Top Limit (Double-Tap Verified)...");
    _state = SystemState::HOMING_UP;
    _limitSearchPhase = LimitSearchPhase::APPROACH;
    _phaseStartMs = millis();
    _phaseTimeoutMs = static_cast<uint32_t>((MAX_HOMING_STEPS * 1000 / MOTOR_SPEED) * 1.5f) + 5000;
    _phaseStartPos = _stepper->getCurrentPosition();
    _stallDebounceCount = 0;
    _verifyRetryCount = 0;
    resetSgRollingWindow();
    _stepper->setSpeedInHz(MOTOR_SPEED);
    _stepper->setCurrentPosition(0);
    _stepper->runBackward(); // Negative infinity
}

void MotorControl::startAutoCalibrateDown() {
    if (!_stepper) return;
    Serial.println("[Motor] Phase 4: Finding Bottom Limit / Windowsill...");
    _stepper->setCurrentPosition(0); // Safely buffered 0
    
    _state = SystemState::AUTOCALIBRATE_DOWN;
    _phaseStartMs = millis();
    uint32_t maxSteps = (OVERRIDE_TRAVEL_STEPS > 0) ? OVERRIDE_TRAVEL_STEPS : MAX_CALIBRATION_STEPS;
    _phaseTimeoutMs = static_cast<uint32_t>((maxSteps * 1000 / MOTOR_SPEED) * 1.5f) + 5000;
    
    _phaseStartPos = 0;
    _stallDebounceCount = 0;
    _verifyRetryCount = 0;
    resetSgRollingWindow();
    
    if (OVERRIDE_TRAVEL_STEPS > 0) {
        Serial.printf("[Motor] Hardcoded fallback length %ld steps. Sweeping with stall protection.\n", (long)OVERRIDE_TRAVEL_STEPS);
        _stepper->setSpeedInHz(MOTOR_SPEED);
        _stepper->moveTo(OVERRIDE_TRAVEL_STEPS);
        _limitSearchPhase = LimitSearchPhase::WAIT_OVERRIDE;
    } else {
        _limitSearchPhase = LimitSearchPhase::APPROACH;
        _stepper->setSpeedInHz(MOTOR_SPEED);
        _stepper->runForward(); // Positive infinity
    }
}

void MotorControl::handleLimitSearch(bool isDown) {
    if (!_stepper) return;
    
    uint32_t now = millis();
    bool poll = (now - _lastSgPollMs >= SG_POLL_INTERVAL_MS);
    if (poll) _lastSgPollMs = now;
    int32_t pos = _stepper->getCurrentPosition();

    // Infinite homing safety bound check (account for configured override if present)
    int32_t maxDownSteps = (OVERRIDE_TRAVEL_STEPS > 0) ? OVERRIDE_TRAVEL_STEPS : MAX_CALIBRATION_STEPS;
    
    if (isDown && pos > maxDownSteps) {
        Serial.println("[Motor] FAULT: Bottom limit not found within safety bounds!");
        _stepper->forceStopAndNewPosition(pos);
        triggerFault(FaultReason::LIMIT_NOT_FOUND);
        return;
    } else if (!isDown && abs(pos) > MAX_HOMING_STEPS) {
        Serial.println("[Motor] FAULT: Top limit not found within safety bounds!");
        _stepper->forceStopAndNewPosition(pos);
        triggerFault(FaultReason::LIMIT_NOT_FOUND);
        return;
    }

    uint16_t primaryThreshold = isDown ? _stallThresholdDown : _stallThresholdUp;
    uint16_t backoffThreshold = isDown ? _stallThresholdUp : _stallThresholdDown;
    int32_t backoffSteps = isDown ? -BOTTOM_BACKOFF_STEPS : TOP_BACKOFF_STEPS;
    int32_t verifyBackoff = isDown ? -DOUBLE_TAP_BACKOFF : DOUBLE_TAP_BACKOFF;

    if (_limitSearchPhase == LimitSearchPhase::WAIT_OVERRIDE) {
        if (poll && abs(pos - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            if (checkStallDebounced(primaryThreshold)) {
                Serial.println("[Motor] FAULT: Obstruction detected during override travel sweep!");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
        if (!_stepper->isRunning()) {
            finalizeCalibration(pos); // Stop exactly here, do not back off.
        }
    } else if (_limitSearchPhase == LimitSearchPhase::APPROACH) {
        if (poll && abs(pos - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            bool lossOfLoad = false;
            bool stall = isDown ? checkStallWithLoadLoss(primaryThreshold, lossOfLoad) 
                                : checkStallDebounced(primaryThreshold);
                                
            if (stall || lossOfLoad) {
                _suspectedLimitPos = pos;
                _stepper->forceStopAndNewPosition(pos);
                _limitSearchPhase = LimitSearchPhase::VERIFY_BACKOFF;
                _phaseStartPos = pos;
                resetSgRollingWindow();
                _stepper->moveTo(_suspectedLimitPos + verifyBackoff);
                Serial.printf("[Motor] Potential %s %s found. Verifying...\n", 
                              isDown ? "Bottom" : "Top",
                              lossOfLoad ? "Windowsill" : "Limit");
            }
        }
    } else if (_limitSearchPhase == LimitSearchPhase::VERIFY_BACKOFF) {
        if (poll && abs(pos - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            // Moving opposite direction: pass `false` to avoid corrupting rolling window
            if (checkStallDebounced(backoffThreshold, false)) {
                Serial.println("[Motor] FAULT: Obstruction detected during limit backoff!");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
        if (!_stepper->isRunning()) {
            _limitSearchPhase = LimitSearchPhase::VERIFY_APPROACH;
            _phaseStartPos = pos;
            _stallDebounceCount = 0;
            resetSgRollingWindow();
            _stepper->setSpeedInHz(MOTOR_SPEED);
            if (isDown) _stepper->runForward();
            else _stepper->runBackward();
        }
    } else if (_limitSearchPhase == LimitSearchPhase::VERIFY_APPROACH) {
        if (poll && abs(pos - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            bool lossOfLoad = false;
            bool stall = isDown ? checkStallWithLoadLoss(primaryThreshold, lossOfLoad) 
                                : checkStallDebounced(primaryThreshold);
                                
            if (stall || lossOfLoad) {
                if (abs(pos - _suspectedLimitPos) <= DOUBLE_TAP_TOLERANCE) {
                    Serial.printf("[Motor] *** %s LIMIT CONFIRMED ***\n", isDown ? "BOTTOM" : "TOP");
                    _stepper->forceStopAndNewPosition(pos);
                    if (!isDown) {
                        _stepper->setCurrentPosition(0);
                        pos = 0;
                    }
                    _stepper->setSpeedInHz(MOTOR_SPEED);
                    _limitSearchPhase = LimitSearchPhase::BACKOFF;
                    _phaseStartPos = pos;
                    resetSgRollingWindow();
                    _stepper->moveTo(pos + backoffSteps);
                } else {
                    Serial.println("[Motor] FAULT: Unexpected obstruction detected during limit verification!");
                    _stepper->forceStopAndNewPosition(pos);
                    triggerFault(FaultReason::OBSTRUCTION);
                    return;
                }
            }
        }
        
        // Failsafe: passed the point without stalling -> Friction false positive
        bool missed = isDown ? (pos > (_suspectedLimitPos + DOUBLE_TAP_TOLERANCE)) 
                             : (pos < (_suspectedLimitPos - DOUBLE_TAP_TOLERANCE));
        if (missed) {
            _verifyRetryCount++;
            if (_verifyRetryCount >= MAX_VERIFY_RETRIES) {
                Serial.println("[Motor] FAULT: Too many false limit events. Surface may have periodic friction.");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
            Serial.printf("[Motor] False limit event ignored (%u/%u). Resuming search.\n",
                          _verifyRetryCount, MAX_VERIFY_RETRIES);
            _stepper->setSpeedInHz(MOTOR_SPEED);
            _limitSearchPhase = LimitSearchPhase::APPROACH;
            _phaseStartPos = pos;
            _stallDebounceCount = 0;
            resetSgRollingWindow();
            if (isDown) _stepper->runForward();
            else _stepper->runBackward();
        }
    } else if (_limitSearchPhase == LimitSearchPhase::BACKOFF) {
        if (poll && abs(pos - _phaseStartPos) > HOMING_IGNORE_STEPS) {
            // Moving opposite direction: pass `false` to avoid corrupting rolling window
            if (checkStallDebounced(backoffThreshold, false)) {
                Serial.println("[Motor] FAULT: Obstruction detected during limit safe buffer backoff!");
                _stepper->forceStopAndNewPosition(pos);
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
        if (!_stepper->isRunning()) {
            if (isDown) {
                finalizeCalibration(_stepper->getCurrentPosition());
            } else {
                if (_quickHome) {
                    // Re-zero at the buffered top position to match the coordinate
                    // convention established by startAutoCalibrateDown() during full
                    // calibration (raw position 0 == buffered top, not the true hard
                    // stop).
                    _stepper->setCurrentPosition(0);
                    finalizeCalibration(_totalTravel);
                }
                else startAutoCalibrateDown();
            }
        }
    }
}

void MotorControl::finalizeCalibration(int32_t totalTravel) {
    // Sanity check to prevent Division By Zero corruption if stall happens instantly
    if (totalTravel < MIN_USABLE_TRAVEL_STEPS) {
        Serial.println("\n[Motor] FAULT: Usable travel too short!");
        triggerFault(FaultReason::TRAVEL_TOO_SHORT);
        return;
    }

    _totalTravel = totalTravel;
    _isCalibrated = true;
    _positionKnown = true;
    _nvsCalibrationDirty = true;
    _consecutiveQuickHomeFails = 0;

    // Reset quick-home counter after full calibration (thresholds are fresh)
    if (!_quickHome) {
        _quickHomeCount = 0;
    }
    _quickHome = false;

    _driver.en_spreadCycle(false); 
    
    Serial.println("\n[Motor] === CALIBRATION COMPLETE ===");
    Serial.printf("[Motor] Usable Travel Range: 0 to %ld steps\n", (long)_totalTravel);
    
    saveState();
    enableMotor();
    _state = SystemState::READY;
    
    if (_hasPendingTarget) {
        uint8_t target = _pendingTargetPercent;
        _hasPendingTarget = false;
        moveToPercent(target);
    }
}

// ============================================================================
//  Rolling Average & Debounce Helpers
// ============================================================================

void MotorControl::resetSgRollingWindow() {
    _sgRollingIdx = 0;
    _sgRollingCount = 0;
    _sgRollingSum = 0;
}

void MotorControl::pushSgReading(uint16_t val) {
    _sgRollingSum += val;
    if (_sgRollingCount == SG_ROLLING_WINDOW_SIZE) {
        _sgRollingSum -= _sgRollingWindow[_sgRollingIdx];
    } else {
        _sgRollingCount++;
    }
    _sgRollingWindow[_sgRollingIdx] = val;
    _sgRollingIdx = (_sgRollingIdx + 1) % SG_ROLLING_WINDOW_SIZE;
}

uint32_t MotorControl::getSgRollingAverage() {
    return _sgRollingCount == 0 ? 0 : (_sgRollingSum / _sgRollingCount);
}

bool MotorControl::checkStallOrLossOfLoad(uint16_t sg, uint16_t threshold, bool& outLossOfLoad) {
    bool stall = (sg < threshold);
    outLossOfLoad = false;
    if (_sgRollingCount == SG_ROLLING_WINDOW_SIZE) {
        if (sg > getSgRollingAverage() * LOSS_OF_LOAD_SPIKE_RATIO) outLossOfLoad = true;
    }
    return stall || outLossOfLoad;
}

bool MotorControl::checkStallWithLoadLoss(uint16_t threshold, bool& outLossOfLoad, bool updateRollingWindow) {
    uint16_t sg = _driver.SG_RESULT();
    bool tempLoss = false;
    if (checkStallOrLossOfLoad(sg, threshold, tempLoss)) {
        // Record the classification from the first trigger in the debounce sequence
        // so we don't misreport "Limit" when the initial event was loss-of-load.
        if (_stallDebounceCount == 0) {
            _lossOfLoadTriggered = tempLoss;
        }
        _stallDebounceCount++;
        if (_stallDebounceCount >= STALL_DEBOUNCE_COUNT) {
            _stallDebounceCount = 0;
            outLossOfLoad = _lossOfLoadTriggered;
            _lossOfLoadTriggered = false;
            return true;
        }
    } else {
        _stallDebounceCount = 0;
        _lossOfLoadTriggered = false;
        if (updateRollingWindow) {
            pushSgReading(sg);
        }
    }
    outLossOfLoad = false;
    return false;
}

bool MotorControl::checkStallDebounced(uint16_t threshold, bool updateRollingWindow) {
    uint16_t sg = _driver.SG_RESULT();
    if (sg < threshold) {
        _stallDebounceCount++;
        if (_stallDebounceCount >= STALL_DEBOUNCE_COUNT) {
            _stallDebounceCount = 0;
            return true;
        }
    } else {
        _stallDebounceCount = 0;
        if (updateRollingWindow) {
            pushSgReading(sg);
        }
    }
    return false;
}

// ============================================================================
//  Normal Movement
// ============================================================================

void MotorControl::queueTargetPercent(uint8_t percent) {
    _pendingTargetPercent = percent;
    _hasPendingTarget = true;
}

void MotorControl::moveToPercent(uint8_t percent) {
    if (_state != SystemState::READY && _state != SystemState::MOVING) {
        queueTargetPercent(percent);
        return;
    }
    if (percent > 100) percent = 100;

    if (!_stepper) return;
    int32_t targetSteps = percentToSteps(percent);
    if (_stepper->targetPos() == targetSteps) return;

    Serial.printf("[Motor] Moving to %u%% (step %ld → %ld)\n",
                  percent, (long)_stepper->getCurrentPosition(), (long)targetSteps);

    // Invalidate NVS position on READY->MOVING transition so a mid-move
    // power loss triggers re-homing instead of trusting the stale pre-move position.
    // Cost: 1 NVS write per move command (not per step). ~27 year endurance at 10 moves/day.
    if (_state == SystemState::READY) {
        _prefs.begin(NVS_NAMESPACE, false);
        if (_prefs.getBool(NVS_KEY_HOMED, false) != false) {
            _prefs.putBool(NVS_KEY_HOMED, false);
        }
        _prefs.end();
    }

    enableMotor();
    _stepper->setSpeedInHz(MOTOR_SPEED);
    _stepper->setAcceleration(MOTOR_ACCEL);
    _stepper->moveTo(targetSteps);
    
    uint32_t dist = abs(targetSteps - _stepper->getCurrentPosition());
    _moveTimeoutMs = static_cast<uint32_t>((dist * 1000 / MOTOR_SPEED) * 1.5f) + 5000; // 1.5x + 5s margin
    _moveStartMs = millis();
    
    // Always reset stall debounce on a new move command to prevent 
    // same-direction mid-move retargets from falsely tripping.
    _stallDebounceCount = 0;
    _phaseStartPos = _stepper->getCurrentPosition();
    resetSgRollingWindow();
    
    _state = SystemState::MOVING;
}

void MotorControl::handleMoving() {
    if (!_stepper) return;
    
    uint32_t now = millis();
    
    if (now - _moveStartMs > _moveTimeoutMs) {
        Serial.println("[Motor] FAULT: Normal movement timed out (wall-clock)!");
        _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
        
        triggerFault(FaultReason::TIMEOUT);
        return;
    }
    
    bool poll = (now - _lastSgPollMs >= SG_POLL_INTERVAL_MS);
    
    if (poll) {
        _lastSgPollMs = now;
        
        // Obstruction detection during normal movement
        // Only monitor after initial acceleration phase to avoid false positives
        if (abs(_stepper->getCurrentPosition() - _phaseStartPos) > MOVE_IGNORE_STEPS) {
            
            bool isMovingUp = (_stepper->targetPos() < _stepper->getCurrentPosition());
            uint16_t currentThreshold = isMovingUp ? _stallThresholdUp : _stallThresholdDown;
            
            if (checkStallDebounced(currentThreshold)) {
                Serial.println("[Motor] FAULT: Obstruction detected during normal movement!");
                _stepper->forceStopAndNewPosition(_stepper->getCurrentPosition());
                
                triggerFault(FaultReason::OBSTRUCTION);
                return;
            }
        }
    }

    if (!_stepper->isRunning()) {
        _positionKnown = true;
        saveState();
        enableMotor();
        _state = SystemState::READY;
    }
}

// ============================================================================
//  Factory Reset
// ============================================================================

void MotorControl::wipeCalibration() {
    Serial.println("[Motor] !!! WIPING MOTOR CALIBRATION !!!");
    // Explicitly maintain holding torque to prevent gravity drop on reset
    enableMotor(); 
    
    // Safely wipe motor calibration namespace without destroying Matter credentials
    _prefs.begin(NVS_NAMESPACE, false);
    _prefs.clear();
    _prefs.end();
    
    delay(500);
    ESP.restart();
}

// ============================================================================
//  Position Helpers
// ============================================================================

uint8_t MotorControl::getCurrentPercent() const {
    // Return physical percentage even if uncalibrated/faulted as long as travel is known
    // This allows the Matter app to correctly surface mid-travel faults.
    if (!_stepper || _totalTravel == 0) return 0;
    int32_t pos = _stepper->getCurrentPosition();
    if (pos <= 0) return 0;
    if (pos >= _totalTravel) return 100;
    // Round to nearest percent
    return static_cast<uint8_t>((static_cast<int64_t>(pos) * 100 + (_totalTravel / 2)) / _totalTravel);
}
int32_t MotorControl::getCurrentPosition() const { return _stepper ? _stepper->getCurrentPosition() : 0; }
int32_t MotorControl::getTotalTravel() const { return _totalTravel; }
bool MotorControl::isCalibrated() const { return _isCalibrated; }
bool MotorControl::isPositionKnown() const { return _positionKnown; }
SystemState MotorControl::getState() const { return _state; }
FaultReason MotorControl::getFaultReason() const { return _faultReason; }

const char* MotorControl::getStateName() const {
    switch (_state) {
        case SystemState::UNINITIALIZED:      return "UNINITIALIZED";
        case SystemState::WIGGLE_TEST:        return "WIGGLE_TEST";
        case SystemState::AUTOTUNING:         return "AUTOTUNING";
        case SystemState::HOMING_UP:          return "HOMING_UP";
        case SystemState::AUTOCALIBRATE_DOWN: return "AUTOCALIBRATE_DOWN";
        case SystemState::READY:              return "READY";
        case SystemState::MOVING:             return "MOVING";
        case SystemState::FAULT:              return "FAULT";
        default:                              return "UNKNOWN";
    }
}

int32_t MotorControl::percentToSteps(uint8_t percent) const {
    // Round to nearest step
    return static_cast<int32_t>((static_cast<int64_t>(percent) * _totalTravel + 50) / 100);
}

// ============================================================================
//  NVS Persistence
// ============================================================================

void MotorControl::saveState() {
    if (!_stepper) return;
    _prefs.begin(NVS_NAMESPACE, false);
    
    if (_prefs.getUInt(NVS_KEY_VERSION, 0) != NVS_SCHEMA_VERSION) {
        _prefs.putUInt(NVS_KEY_VERSION, NVS_SCHEMA_VERSION);
    }
    
    if (_nvsCalibrationDirty) {
        if (_isCalibrated) {
            _prefs.putLong(NVS_KEY_TRAVEL, _totalTravel);
            _prefs.putUShort(NVS_KEY_STALL_UP, _stallThresholdUp);
            _prefs.putUShort(NVS_KEY_STALL_DN, _stallThresholdDown);
        } else {
            // Actively strip wiped values if rehoming failed
            _prefs.remove(NVS_KEY_TRAVEL);
            _prefs.remove(NVS_KEY_STALL_UP);
            _prefs.remove(NVS_KEY_STALL_DN);
        }
        _nvsCalibrationDirty = false;
    }
    
    int32_t currentPos = _stepper->getCurrentPosition();
    if (currentPos != _lastSavedPos) {
        _prefs.putLong(NVS_KEY_POSITION, currentPos);
        _lastSavedPos = currentPos;
    }
    
    if (_prefs.getBool(NVS_KEY_HOMED, false) != _positionKnown) {
        _prefs.putBool(NVS_KEY_HOMED, _positionKnown);
    }
    _prefs.end();
}

bool MotorControl::loadState() {
    _prefs.begin(NVS_NAMESPACE, true);

    if (_prefs.getUInt(NVS_KEY_VERSION, 0) != NVS_SCHEMA_VERSION) {
        Serial.println("[Motor] NVS Schema mismatch or missing. Forcing recalibration.");
        _prefs.end();
        return false;
    }

    _stallThresholdUp   = _prefs.getUShort(NVS_KEY_STALL_UP, DEFAULT_STALL_UP);
    if (_stallThresholdUp < MIN_STALL_THRESHOLD) _stallThresholdUp = MIN_STALL_THRESHOLD;
    if (_stallThresholdUp > MAX_STALL_THRESHOLD) _stallThresholdUp = MAX_STALL_THRESHOLD;

    _stallThresholdDown = _prefs.getUShort(NVS_KEY_STALL_DN, DEFAULT_STALL_DOWN);
    if (_stallThresholdDown < MIN_STALL_THRESHOLD) _stallThresholdDown = MIN_STALL_THRESHOLD;
    if (_stallThresholdDown > MAX_STALL_THRESHOLD) _stallThresholdDown = MAX_STALL_THRESHOLD;

    int32_t savedTravel = _prefs.getLong(NVS_KEY_TRAVEL, 0);
    if (savedTravel >= MIN_USABLE_TRAVEL_STEPS && savedTravel <= MAX_CALIBRATION_STEPS) {
        _totalTravel = savedTravel;
        _isCalibrated = true;
    } else {
        _totalTravel = DEFAULT_TRAVEL_STEPS;
        _isCalibrated = false;
    }

    bool homed = _prefs.getBool(NVS_KEY_HOMED, false);
    if (homed && _isCalibrated) {
        int32_t savedPos = _prefs.getLong(NVS_KEY_POSITION, 0);
        if (savedPos < 0 || savedPos > _totalTravel) {
            _prefs.end();
            return false;
        }
        _lastSavedPos = savedPos;
        if (_stepper) _stepper->setCurrentPosition(savedPos);
        _positionKnown = true;
    } else {
        homed = false;
        _positionKnown = false;
    }

    _prefs.end();
    return homed;
}