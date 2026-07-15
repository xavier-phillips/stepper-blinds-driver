// ============================================================================
//  MotorControl.h — ESP32-C6 Automated Window Blinds (v4.1 Smart Homing)
//  TMC2209 UART + AccelStepper + Autonomous Smart Dual-Sensorless Homing
// ============================================================================
#pragma once

#include <Arduino.h>
#include <TMCStepper.h>
#include <FastAccelStepper.h>
#include <Preferences.h>
#include "Config.h"

// ============================================================================
//  System State Machine
// ============================================================================

enum class SystemState : uint8_t {
    UNINITIALIZED,
    WIGGLE_TEST,         // Probing space to prevent tuning against a limit
    AUTOTUNING,          // Measuring asymmetric lifting/dropping gravity baselines
    HOMING_UP,           // Finding absolute top hard stop with double-tap
    AUTOCALIBRATE_DOWN,  // Sweeping down to find stall or windowsill loss-of-load
    READY,               // Idle, accepting Matter commands
    MOVING,              // Executing a position command
    FAULT                // Error state (requires physical reboot or can be recovered via Matter command)
};

enum class FaultReason : uint8_t {
    NONE,
    UART_ERROR,
    OBSTRUCTION,
    TIMEOUT,
    LIMIT_NOT_FOUND,
    TRAVEL_TOO_SHORT
};

// ============================================================================
//  MotorControl Class
// ============================================================================

class MotorControl {
public:
    MotorControl();
    MotorControl(const MotorControl&) = delete;
    MotorControl& operator=(const MotorControl&) = delete;

    void init();
    void update();
    void startBootTimer();
    void tickBootTimer();

    void beginHoming(bool quick = false);
    void moveToPercent(uint8_t percent);
    void queueTargetPercent(uint8_t percent);
    void wipeCalibration();

    uint8_t     getCurrentPercent() const;
    int32_t     getCurrentPosition() const;
    int32_t     getTotalTravel() const;
    
    bool        isCalibrated() const;
    bool        isPositionKnown() const;
    
    SystemState getState() const;
    const char* getStateName() const;
    FaultReason getFaultReason() const;

private:
    TMC2209Stepper _driver;
    FastAccelStepperEngine _engine;
    FastAccelStepper*      _stepper;
    Preferences    _prefs;

    uint16_t _stallThresholdUp;
    uint16_t _stallThresholdDown;
    int32_t  _totalTravel;

    SystemState _state;
    bool        _isCalibrated;   // Defines if total travel and thresholds are known
    bool        _positionKnown;  // Defines if the current step position is trustworthy
    FaultReason _faultReason;
    bool        _quickHome;

    bool        _hasPendingTarget;
    uint8_t     _pendingTargetPercent;

    enum class WigglePhase : uint8_t { DOWN, BACKOFF_UP, UP, BACKOFF_DOWN };
    enum class TunePhase : uint8_t { UP, DOWN };
    enum class LimitSearchPhase : uint8_t { APPROACH, VERIFY_BACKOFF, VERIFY_APPROACH, BACKOFF, WAIT_OVERRIDE };

    WigglePhase      _wigglePhase;
    TunePhase        _tunePhase;
    LimitSearchPhase _limitSearchPhase;

    int32_t     _suspectedLimitPos;
    int32_t     _phaseStartPos;
    uint32_t    _phaseStartMs;
    uint32_t    _phaseTimeoutMs;
    uint8_t     _stallDebounceCount;
    uint32_t    _lastSgPollMs;
    
    uint32_t    _moveStartMs;
    uint32_t    _moveTimeoutMs;
    
    uint32_t    _sgSum;
    uint32_t    _sgCount;

    // Rolling window for Loss-of-Load detection
    uint16_t    _sgRollingWindow[SG_ROLLING_WINDOW_SIZE];
    uint8_t     _sgRollingIdx;
    uint8_t     _sgRollingCount;
    uint32_t    _sgRollingSum;

    bool     _bootTimerActive;
    uint32_t _bootTimerStart;
    int32_t  _lastSavedPos;
    bool     _nvsCalibrationDirty;
    uint32_t _lastUartHealthCheckMs;
    uint8_t  _consecutiveQuickHomeFails;
    uint8_t  _verifyRetryCount;
    uint8_t  _quickHomeCount;
    bool     _lossOfLoadTriggered;

    void    handlePowerCycleReset();
    void    configureDriver();
    void    enableMotor();
    void    disableMotor();
    void    triggerFault(FaultReason reason);
    
    void    handleWiggleTest();
    void    handleAutoTuning();
    void    handleLimitSearch(bool isDown);
    void    handleMoving();
    void    checkHomingTimeout();

    void    resetSgRollingWindow();
    void    pushSgReading(uint16_t val);
    uint32_t getSgRollingAverage();
    bool    checkStallOrLossOfLoad(uint16_t sg, uint16_t threshold, bool& outLossOfLoad);
    bool    checkStallWithLoadLoss(uint16_t threshold, bool& outLossOfLoad, bool updateRollingWindow = true);
    bool    checkStallDebounced(uint16_t threshold, bool updateRollingWindow = true);

    void    startWiggleTest();
    void    startAutoTuning();
    void    startHomingUp();
    void    startAutoCalibrateDown();
    void    finalizeCalibration(int32_t totalTravel);
    
    void    saveState();
    bool    loadState();
    int32_t percentToSteps(uint8_t percent) const;
};