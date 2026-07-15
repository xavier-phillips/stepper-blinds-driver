#include <Arduino.h>
#include "FastAccelStepper.h" // Ensure FastAccelStepper is installed

// --- Pin Definitions (ESP32-C6-Super-Mini1) ---
constexpr uint8_t PIN_DIR    = 0;  // GP0 -> MOT_DIR
constexpr uint8_t PIN_STEP   = 1;  // GP1 -> MOT_STEP
constexpr uint8_t PIN_SPREAD = 3;  // GP3 -> MOT_DIAG -> SPREAD 
constexpr uint8_t PIN_EN     = 4;  // GP4 -> MOT_EN

// Instantiate the Engine and Stepper Pointer
FastAccelStepperEngine engine = FastAccelStepperEngine();
FastAccelStepper *stepper = NULL;

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n--- Starting Ultra-Conservative Blinds Test ---");

    // Enable Hardware StealthChop      (Low = Silent)
    pinMode(PIN_SPREAD, OUTPUT);
    digitalWrite(PIN_SPREAD, LOW);

    // 1. Initialize the FastAccelStepper Engine
    engine.init();

    // 2. Attach the Step Pin
    stepper = engine.stepperConnectToPin(PIN_STEP);

    if (stepper) {
        // Configure Direction Pin
        stepper->setDirectionPin(PIN_DIR);

        // Configure Enable Pin (Active LOW for TMC2209)
        // The second parameter 'true' tells the library LOW = ENABLED
        stepper->setEnablePin(PIN_EN, true); 
        stepper->enableOutputs(); // Turn on motor torque

        // --- ULTRA-CONSERVATIVE ACCELERATION & SPEED ---
        // Speed: 150 Steps/sec (Very slow crawl, ultra-high torque)
        stepper->setSpeedInHz(150); 

        // Acceleration: 50 Steps/sec² 
        // Because speed is 150 and accel is 50, it takes a full 3 seconds 
        // to gently build up to speed. NO INSTANT JERK!
        stepper->setAcceleration(50); 

        Serial.println("Stepper initialized! Starting first movement in 2 seconds...");
        delay(2000);

        // Command the first slow move (5,000 steps)
        stepper->moveTo(10000); 

    } else {
        Serial.println("ERROR: Failed to initialize FastAccelStepper on PIN 1!");
    }
}

void loop() {
    if (stepper) {
        // Check if the motor has finished its current move
        if (!stepper->isRunning()) {
            Serial.println("Destination reached. Pausing for 2 seconds...");
            delay(2000); // Wait 2 seconds at the top/bottom
            
            // Toggle back and forth between position 0 and position 5000
            if (stepper->getCurrentPosition() == 0) {
                Serial.println("Moving FORWARD to 5000 steps...");
                stepper->moveTo(10000);
            } else {
                Serial.println("Moving REVERSE to 0 steps...");
                stepper->moveTo(0);
            }
        }
    }
}