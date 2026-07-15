// ============================================================================
//  Config.h — ESP32-C6 Automated Window Blinds (v4.1 Smart Homing)
//  Central configuration: pins, motion profile defaults, limits, NVS.
// ============================================================================
#pragma once

#include <cstdint>

// ============================================================================
//  Pin Definitions (ESP32-C6 Mini)
// ============================================================================

constexpr uint8_t PIN_EN     = 14;  // TMC2209 Enable (Active LOW)
constexpr uint8_t PIN_SPREAD = 15;  // SPREAD pin — MUST be OUTPUT LOW at boot
constexpr uint8_t PIN_STEP   = 20;  // Step pulse output
constexpr uint8_t PIN_DIR    = 21;  // Direction output
constexpr uint8_t PIN_UART   = 18;  // TMC2209 UART (half-duplex: RX & TX)

// ============================================================================
//  TMC2209 Driver Configuration
// ============================================================================

constexpr uint8_t  DRIVER_ADDRESS   = 0;       // UART address (MS1=LOW, MS2=LOW)
constexpr float    R_SENSE          = 0.11f;   // Current sense resistor (Ohms)
constexpr uint16_t MOTOR_CURRENT_MA = 800;     // RMS current (milliamps)
constexpr uint16_t MICROSTEPS       = 16;      // UART-controlled microstepping

// ============================================================================
//  Motion Profile
// ============================================================================

constexpr float MOTOR_SPEED       = 300.0f;   // steps/sec — silent for NEMA 17
constexpr float MOTOR_ACCEL       = 200.0f;   // steps/sec² — gentle ramp

// ============================================================================
//  Travel Limits & Fallbacks
// ============================================================================

constexpr int32_t DEFAULT_TRAVEL_STEPS  = 50000;   // Fallback before calibration
constexpr int32_t MAX_HOMING_STEPS      = 150000;  // Absolute safety limit for homing
constexpr int32_t MAX_CALIBRATION_STEPS = 200000;  // Safety limit for downward sweep
constexpr int32_t MIN_USABLE_TRAVEL_STEPS = 1000;  // Minimum valid travel range

// Limit Buffers (Matter 0% and 100% inner bounds)
constexpr int32_t TOP_BACKOFF_STEPS     = 500; // Steps to reverse after top stall
constexpr int32_t BOTTOM_BACKOFF_STEPS  = 500; // Steps to reverse after bottom stall

// Long Blind Fallback Plan
// If set to > 0, downward sweep is skipped. Blind sets bottom exactly here.
constexpr int32_t OVERRIDE_TRAVEL_STEPS = 0;   

// ============================================================================
//  Smart Homing & Auto-Tuning Parameters
// ============================================================================

// StallGuard Thresholds
constexpr uint16_t DEFAULT_STALL_UP   = 50;  // Default fallback for lifting
constexpr uint16_t DEFAULT_STALL_DOWN = 80;  // Default fallback for dropping

constexpr uint16_t MIN_STALL_THRESHOLD = 10;   // Absolute minimum allowable SG threshold
constexpr uint16_t MAX_STALL_THRESHOLD = 250;  // Absolute maximum allowable SG threshold
constexpr uint16_t MIN_VALID_SG_READING = 20;  // Readings below this are ignored in autotune baseline

// Note: Very short blinds (< 300 steps) get zero stall protection during the 
// first 300 steps of every homing phase due to the inrush ignore window.
constexpr int32_t HOMING_IGNORE_STEPS  = 300; // Ignore SG during motor inrush (covers accel ramp)
constexpr uint8_t STALL_DEBOUNCE_COUNT = 3;   // Consecutive readings required
constexpr uint32_t SG_POLL_INTERVAL_MS = 10;  // SG polling period (ms)

// Phase 1: Wiggle Test (Safe Start)
// Note: Window must be at least MIN_USABLE_TRAVEL_STEPS (1000) to safely perform this sequence.
constexpr float   WIGGLE_SPEED         = 100.0f; // steps/sec — deliberately slow, binary-probe only
constexpr int32_t WIGGLE_IGNORE_STEPS  = (int32_t)((WIGGLE_SPEED * WIGGLE_SPEED) / (2.0f * MOTOR_ACCEL)) + 20; // ramp + margin
constexpr int32_t WIGGLE_STEPS         = 500;    // Probe distance to check for hard limits
constexpr int32_t WIGGLE_BACKOFF       = 500;    // Escape distance if limit is hit

// Phase 2: Asymmetric Auto-Tune
constexpr int32_t AUTOTUNE_STEPS       = 500;   // Distance to measure baseline
constexpr float   AUTOTUNE_MARGIN_UP   = 0.30f; // Lifting threshold is 30% of lifting baseline
constexpr float   AUTOTUNE_MARGIN_DOWN = 0.20f; // Dropping threshold is 20% of dropping baseline

// Kinematics sanity checking for SG polling
constexpr int32_t ACCEL_RAMP_STEPS = (int32_t)((MOTOR_SPEED * MOTOR_SPEED) / (2.0f * MOTOR_ACCEL));
static_assert(HOMING_IGNORE_STEPS > ACCEL_RAMP_STEPS, "HOMING_IGNORE_STEPS must cover the acceleration ramp distance");
static_assert(WIGGLE_STEPS > WIGGLE_IGNORE_STEPS, "WIGGLE_STEPS must exceed WIGGLE_IGNORE_STEPS for stall check to poll");
static_assert(WIGGLE_STEPS >= AUTOTUNE_STEPS, "WIGGLE_STEPS must be >= AUTOTUNE_STEPS to ensure autotune runs in verified safe space");

// Normal-move stall ignore window (tighter than homing — thresholds already tuned)
constexpr int32_t MOVE_IGNORE_STEPS = ACCEL_RAMP_STEPS;
static_assert(MOVE_IGNORE_STEPS >= ACCEL_RAMP_STEPS, "MOVE_IGNORE_STEPS must cover the acceleration ramp");

// Phase 3 & 4: Double-Tap Verification (Friction Rejection)
constexpr int32_t DOUBLE_TAP_BACKOFF   = 400;   // Distance to back off before verifying
constexpr int32_t DOUBLE_TAP_TOLERANCE = 50;    // Acceptable verification step variance
constexpr uint8_t MAX_VERIFY_RETRIES   = 3;     // Max false-positive retries before faulting

static_assert(DOUBLE_TAP_BACKOFF > DOUBLE_TAP_TOLERANCE, "DOUBLE_TAP_BACKOFF must exceed DOUBLE_TAP_TOLERANCE");
static_assert(DOUBLE_TAP_BACKOFF > HOMING_IGNORE_STEPS, "DOUBLE_TAP_BACKOFF must exceed HOMING_IGNORE_STEPS to allow stall polling");

// Phase 4: Windowsill Loss-of-Load Detection
constexpr uint8_t SG_ROLLING_WINDOW_SIZE = 10;  // Baseline window size
constexpr float   LOSS_OF_LOAD_SPIKE_RATIO = 1.5f; // SG_RESULT spike ratio indicating weight loss

// ============================================================================
//  Power-Cycle Factory Reset
// ============================================================================

constexpr uint32_t BOOT_COUNT_WINDOW_MS = 10000; // Clear boot count if on longer than this
constexpr uint8_t  BOOT_COUNT_THRESHOLD = 5;     // Number of rapid power cycles to trigger a reset
constexpr uint8_t  QUICK_HOME_FULL_RECAL_INTERVAL = 50; // Force full recalibration every N quick-homes

// ============================================================================
//  NVS Persistence Keys
// ============================================================================

constexpr uint32_t    NVS_SCHEMA_VERSION = 1;
constexpr const char* NVS_KEY_VERSION  = "schema_v";
constexpr const char* NVS_NAMESPACE    = "blinds";
constexpr const char* NVS_KEY_HOMED    = "homed";
constexpr const char* NVS_KEY_POSITION = "position";
constexpr const char* NVS_KEY_TRAVEL   = "travel";
constexpr const char* NVS_KEY_STALL_UP = "stall_up";
constexpr const char* NVS_KEY_STALL_DN = "stall_dn";
constexpr const char* NVS_KEY_BOOTS    = "boots";

// ============================================================================
//  Debug / Status / System
// ============================================================================

constexpr uint32_t STATUS_PRINT_INTERVAL_MS   = 2000;  // Periodic Serial status (ms)
constexpr uint32_t MATTER_PAIRING_REMINDER_MS = 15000; // Reminder interval for pairing code (ms)
constexpr uint32_t HOMING_DEBUG_INTERVAL_MS   = 200;   // SG debug prints during homing (ms)