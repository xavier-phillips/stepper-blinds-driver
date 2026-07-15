// ============================================================================
//  MatterInterface.cpp — ESP32-C6 Automated Window Blinds
// ============================================================================

#include "MatterInterface.h"
#include "Config.h"
#include <Matter.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

static MatterWindowCovering WindowBlinds;
static LiftCommandCallback s_liftCallback = nullptr;

static QueueHandle_t s_targetQueue = nullptr;

MatterInterface::MatterInterface()
    : _initialized(false)
    , _wasCommissioned(false)
    , _wasConnected(false)
    , _lastReportedPercent(0xFF)
    , _lastMatterUpdateMs(0)
    , _lastCommissioningReminderMs(0)
{}

bool MatterInterface::init(LiftCommandCallback onLiftCommand, uint8_t initialPercent) {
    s_liftCallback = onLiftCommand;
    
    s_targetQueue = xQueueCreate(1, sizeof(uint8_t));
    if (s_targetQueue == nullptr) {
        Serial.println("[Matter] FAULT: Failed to create target queue!");
        return false;
    }

    if (!WindowBlinds.begin(initialPercent, initialPercent, MatterWindowCovering::ROLLERSHADE)) {
        Serial.println("[Matter] FAULT: WindowBlinds.begin() failed!");
        return false;
    }

    WindowBlinds.onGoToLiftPercentage([](uint8_t percentage) -> bool {
        Serial.printf("[Matter] Lift command received: %u%%\n", percentage);
        if (s_targetQueue != nullptr) {
            xQueueOverwrite(s_targetQueue, &percentage);
        }
        return true;  
    });

    Matter.begin();
    Serial.println("[Matter] Stack initialized.");
    _initialized = true;

    if (!Matter.isDeviceCommissioned()) {
        _lastCommissioningReminderMs = millis();
        printPairingCode();
    } else {
        Serial.println("[Matter] Device already commissioned.");
        _wasCommissioned = true;
    }
    
    return true;
}

void MatterInterface::update(uint8_t currentPercent, bool isStopped) {
    if (!_initialized) return;

    uint8_t target;
    if (s_targetQueue != nullptr && xQueueReceive(s_targetQueue, &target, 0) == pdTRUE) {
        if (s_liftCallback != nullptr) s_liftCallback(target);
    }

    // --- Periodic un-paired reminder ---
    if (!Matter.isDeviceCommissioned()) {
        uint32_t currentTime = millis();
        if (currentTime - _lastCommissioningReminderMs >= MATTER_PAIRING_REMINDER_MS) {
            printPairingCode();
            _lastCommissioningReminderMs = currentTime;
        }
    }
    // -----------------------------------

    if (!_wasCommissioned && Matter.isDeviceCommissioned()) {
        _wasCommissioned = true;
        Serial.println("\n[Matter] Device commissioned successfully!");
    }

    bool nowConnected = Matter.isDeviceConnected();

    if (nowConnected && !_wasConnected) {
        Serial.println("[Matter] Connected to fabric — ready for commands.");
        _wasConnected = true;
        _lastReportedPercent = 0xFF; // Force report on reconnect
    } else if (!nowConnected && _wasConnected) {
        Serial.println("[Matter] Disconnected from fabric.");
        _wasConnected = false;
    }

    if (nowConnected) {
        if (currentPercent != _lastReportedPercent) {
            uint32_t now = millis();
            if (now - _lastMatterUpdateMs > 3000 || currentPercent == 0 || currentPercent == 100 || isStopped) {
                WindowBlinds.setLiftPercentage(currentPercent);
                _lastReportedPercent = currentPercent;
                _lastMatterUpdateMs = now;
            }
        }
    }
}

bool MatterInterface::isCommissioned() const {
    return _initialized && Matter.isDeviceCommissioned();
}

bool MatterInterface::isOnline() const {
    return isCommissioned() && Matter.isDeviceConnected();
}

void MatterInterface::printPairingCode() const {
    if (!isCommissioned()) {
        Serial.println();
        Serial.println("╔══════════════════════════════════════════════╗");
        Serial.println("║   MATTER DEVICE NOT YET COMMISSIONED         ║");
        Serial.println("║   Open your smart home app to add device.    ║");
        Serial.println("╚══════════════════════════════════════════════╝");
        Serial.print("  Manual Pairing Code : ");
        Serial.println(Matter.getManualPairingCode());
        Serial.print("  QR Code URL         : ");
        Serial.println(Matter.getOnboardingQRCodeUrl());
        Serial.println();
    } else {
        Serial.println("\n[System] Device is already commissioned.");
    }
}