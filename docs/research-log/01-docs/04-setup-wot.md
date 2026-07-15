# Auto-Blinds Setup: Weaknesses, Opportunities, and Threats (WOT)

This document serves as a log of the apparent fragilities and pain points encountered during the physical assembly and setup process of the auto-blinds project.

## Weaknesses (Current Setup Fragility)
* **TMC2209 UART Soldering Trap**: Most third-party TMC2209 modules ship in "Standalone" mode. If a user fails to solder the tiny UART bridge pads on the bottom of the PCB, the UART pin is physically disconnected. This results in the StallGuard sensor returning `0`, which the firmware interprets as an immediate hard stall. This instantly triggers a false positive during homing, trapping the system in an endless downward calibration loop.
* **ESP32-C6 USB CDC Quirks**: By default, the ESP32-C6 routes Serial output to hardware UART pins, not the USB-C port. Users must manually enable `USB CDC On Boot` in the Arduino IDE. Failing to do this results in a completely silent Serial Monitor, preventing them from retrieving the Matter pairing code.
* **NVS Corruption Vulnerability**: If power is interrupted exactly while the Matter SDK is provisioning or the IDE is flashing the NVS partition, it becomes corrupted. This causes the board to crash instantly on boot. Users must know to manually enable `Erase All Flash Before Sketch Upload` to recover the board.
* **Windows mDNS Failures**: The setup guide's "Connect" step relies heavily on mDNS (`http://blinds-XXXX.local`). Windows natively struggles with `.local` resolution. When this fails, the setup guide's hand-off breaks entirely, leaving the user unable to access the Web UI.
* **Lack of Hardware Feedback**: The ESP32-C6 Super Mini does not have a hardwired power LED. When users switch from USB power to their 12V buck converter, there is no physical indication that the board is receiving power or booting up.

## Opportunities (Improvements & Mitigations)
* **UART Disconnect Detection**: The firmware should actively detect a broken UART connection. If `_driver.test_connection()` returns an error, or if `sg_result()` is a flat `0` across multiple polls during autotuning, the firmware should abort the homing sequence entirely, disable the motor, and flash an error state, rather than assuming a `0` means it hit the window frame.
* **Direct IP Fallback**: We have updated the periodic `[Status]` serial log to print the raw `192.168.x.x` IP address. This completely circumvents the mDNS issue for Windows users, allowing them to access the dashboard directly.
* **Onboard RGB Status LED**: The ESP32-C6 Super Mini has an onboard WS2812 RGB LED. We should implement a status indicator library to show the current state (e.g., Pulsing Blue = BLE Pairing, Solid Green = Matter Online, Flashing Red = UART/Motor Error). This would instantly solve the "is it powered on / what is it doing?" problem when the serial monitor isn't connected.
* **ESP Web Tools**: Transitioning the setup process away from the Arduino IDE entirely. Hosting a pre-compiled `.bin` file on a webpage using ESP Web Tools would eliminate 90% of user errors (USB CDC settings, partition schemes, library versions, and NVS erasing).

## Threats (External Factors)
* **TMC2209 Hardware Fragmentation**: There are countless clones and revisions of the TMC2209 StepStick (e.g., BigTreeTech v1.2 vs v1.3). Some map the UART to pin 4, others to pin 5. Some require solder jumpers, others have it pre-bridged with a 1k resistor. This fragmentation makes it impossible to provide a single, universal hardware wiring diagram.
* **Matter Security Strictness**: The Matter protocol mandates a strict 15-minute BLE pairing window and generates a brand new 11-digit setup code and discriminator every time the NVS is erased. If a user leaves `Erase All Flash` enabled while troubleshooting, they will invalidate their previous pairing code, causing Google Home/Apple Home to silently fail to discover the device.
