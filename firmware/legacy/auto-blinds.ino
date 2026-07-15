// ============================================================================
//
//  auto-blinds.ino — ESP32-C6 Automated Window Blinds (v4.1)
//
//  Production firmware for Matter-over-WiFi controlled roller blinds.
//  Fully autonomous, zero-UI appliance architecture.
//
// ============================================================================

#include "Config.h"
#include "MotorControl.h"
#include "MatterInterface.h"

#include <esp_task_wdt.h>

// ============================================================================
//  Global Instances
// ============================================================================

static MotorControl    motorControl;
static MatterInterface matterInterface;
static uint32_t lastStatusPrintMs = 0;

// ============================================================================
//  Matter → Motor Command Handler
// ============================================================================

static void onLiftCommand(uint8_t targetPercent) {
    SystemState state = motorControl.getState();
    
    if (state == SystemState::FAULT) {
        if (motorControl.getFaultReason() == FaultReason::OBSTRUCTION) {
            // Require deliberate full open/close commands to recover from physical obstruction
            if (targetPercent == 0 || targetPercent == 100) {
                Serial.println("[App] Obstruction fault recovery via deliberate full-travel command.");
                motorControl.queueTargetPercent(targetPercent);
                motorControl.beginHoming(true);
            } else {
                Serial.println("[App] IGNORING command: Obstruction fault requires 0% or 100% command to clear.");
            }
        } else {
            Serial.println("[App] FAULT state Matter command recovery. Initiating homing sequence.");
            motorControl.queueTargetPercent(targetPercent);
            motorControl.beginHoming(true);
        }
    } else if (state == SystemState::READY || state == SystemState::MOVING) {
        // Seamlessly retarget if we are mid-move or idle
        motorControl.moveToPercent(targetPercent);
    } else if (!motorControl.isPositionKnown()) {
        // Queue target for execution after current homing/calibration completes.
        // beginHoming() is state-guarded and returns immediately if already in progress.
        Serial.println("[App] Queuing Matter command — will execute after current homing/calibration completes.");
        motorControl.queueTargetPercent(targetPercent);
        motorControl.beginHoming(true);
    }
}

// ============================================================================
//  Setup
// ============================================================================

void setup() {
    // 1. Hardware strapping & safety (MUST be first)
    pinMode(PIN_SPREAD, OUTPUT);
    digitalWrite(PIN_SPREAD, LOW); // Strap SPREAD pin to GND to enable StealthChop
    pinMode(PIN_EN, OUTPUT);
    digitalWrite(PIN_EN, LOW); // Secure driver enable early to lock motor and prevent gravity drop

    // 2. Serial & Watchdog (Start WDT as early as possible)
    Serial.begin(115200);
    delay(500);
    
    esp_err_t wdt_err = esp_task_wdt_add(NULL);
    if (wdt_err != ESP_OK) {
        Serial.printf("[Setup] WARNING: esp_task_wdt_add failed (%d). TWDT may not be initialized in this core version.\n", wdt_err);
    }
    
    Serial.println("\n============================================");
    Serial.println("  Auto-Blinds Firmware v4.1.0");
    Serial.println("  Smart Asymmetric Double-Tap Homing");
    Serial.println("============================================");

    // 3. TMC2209 UART
    Serial1.begin(115200, SERIAL_8N1, PIN_UART, PIN_UART);

    // 4. Subsystems
    motorControl.init();
    
    if (!matterInterface.init(onLiftCommand, motorControl.getCurrentPercent())) {
        // Graceful degradation instead of crash-reboot loop to prevent field-bricking.
        Serial.println("[Setup] FAULT: Matter subsystem failed to initialize. Running in local-only degraded mode.");
    }

    // Now that boot sequence (including variable Matter network time) is finished, 
    // begin the power-cycle counting window.
    motorControl.startBootTimer();

    Serial.println("--------------------------------------------");
    Serial.printf("[Setup] State: %s\n", motorControl.getStateName());
    Serial.println("--------------------------------------------\n");
}

// ============================================================================
//  Main Loop (fully non-blocking)
// ============================================================================

void loop() {
    esp_task_wdt_reset();

    // 1. Listen for user keyboard input (instantly outputs Matter code on demand)
    if (Serial.available() > 0) {
        while (Serial.available() > 0) { 
            Serial.read(); // Clear input buffer
        }
        matterInterface.printPairingCode();
    }

    // 2. Core Updates
    motorControl.tickBootTimer();
    motorControl.update();
    
    bool isStopped = (motorControl.getState() == SystemState::READY || motorControl.getState() == SystemState::FAULT);
    
    // Suppress nonsense percentage reporting to Matter during calibration sweeps.
    // If we're mid-homing, hold the last known percentage until position is re-established.
    // NOTE: gated on isPositionKnown() alone — do NOT OR this with isStopped.
    // isStopped is also true for FAULT, and a fault can occur before homing/calibration
    // has ever established a position, which would otherwise let this branch latch a
    // bogus percentage right as isStopped forces an immediate, un-throttled Matter report.
    static uint8_t lastValidPercent = motorControl.getCurrentPercent();
    if (motorControl.isPositionKnown()) {
        lastValidPercent = motorControl.getCurrentPercent();
    }
    
    matterInterface.update(lastValidPercent, isStopped);

    // 3. Status Output / Console Handling
    uint32_t now = millis();
    bool isCommissioned = matterInterface.isCommissioned();
    
    // Keep 2-second logging if paired OR actively moving.
    // MUTE the 2-second logger if un-paired and completely idle, to stop log spam from burying the QR code.
    uint32_t currentPrintInterval = (isCommissioned || !isStopped) ? STATUS_PRINT_INTERVAL_MS : MATTER_PAIRING_REMINDER_MS;

    if (now - lastStatusPrintMs >= currentPrintInterval) {
        lastStatusPrintMs = now;
        
        // Print general status info only if we aren't deferring the console entirely to the 15s pairing reminder
        if (isCommissioned || !isStopped) {
            Serial.printf("[Status] %-18s | Pos: %3u%% (%6ld) | Travel: %ld%s | Matter: %s\n",
                          motorControl.getStateName(),
                          motorControl.getCurrentPercent(),
                          (long)motorControl.getCurrentPosition(),
                          (long)motorControl.getTotalTravel(),
                          motorControl.isPositionKnown() ? "" : "*",
                          matterInterface.isOnline() ? "ONLINE" : "offline");
        }
    }
    
    yield();
}