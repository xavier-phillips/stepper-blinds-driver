// ============================================================================
//  MatterInterface.h — ESP32-C6 Automated Window Blinds
//  Matter WindowCovering (ROLLERSHADE) abstraction layer.
// ============================================================================
#pragma once

#include <Arduino.h>

typedef void (*LiftCommandCallback)(uint8_t targetPercent);

class MatterInterface {
public:
    MatterInterface();
    
    // Note: Uses file-scope statics for Matter callbacks, so only a single instance is supported.
    bool init(LiftCommandCallback onLiftCommand, uint8_t initialPercent);
    void update(uint8_t currentPercent, bool isStopped);
    
    bool isOnline() const;
    bool isCommissioned() const;
    void printPairingCode() const;

private:
    bool     _initialized;
    bool     _wasCommissioned;
    bool     _wasConnected;
    uint8_t  _lastReportedPercent;
    uint32_t _lastMatterUpdateMs;
    uint32_t _lastCommissioningReminderMs;
};