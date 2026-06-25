> [!IMPORTANT]
> The biggest constraints for the motor are the <40dB requirement and the cost (total cost <$100)

## What impacts motor noise?
 - DC Brushed Motors - Brush scratching
 - Geared Motors - Vibrations and friction
 - Magnetic hum & coil whine

Overall, the magnitude of these sounds is also proportional to the RPM of the motor, so a slower RPM motor is ideal (and has the additional advantage of making the change in light level more gradual)

## Findings

| Rank | Motor Setup                              | Category   | Torque (Nm) | Max RPM | RPM Notes     | Self-Locking | Approx. Noise Level (dB) | Dimensions (mm)    | Volume (cm³) |
| :--- | :--------------------------------------- | :--------- | :---------- | :------ | :------------ | :----------- | :----------------------- | :----------------- | :----------- |
| 1    | NEMA 17 (Standard 42mm) + TMC2209        | Stepper    | 0.40        | 400     | Variable      | No           | 38                       | 42.3 x 42.3 x 40.0 | 71.57        |
| 2    | JGY-370 Worm Gear Motor (12V)            | Brushed DC | 1.00        | 40      | Gearbox Fixed | Yes          | 42                       | 76.8 x 32.0 x 25.2 | 61.93        |
| 3    | NEMA 17 (5:1 Planetary Geared) + TMC2209 | Stepper    | 1.50        | 80      | Variable      | No           | 43                       | 42.3 x 42.3 x 61.3 | 109.68       |
| 4    | 35BYJ46 Geared Stepper (12V)             | Stepper    | 0.30        | 30      | Variable      | No           | 38                       | 35.0 x 35.0 x 17.2 | 21.07        |
| 5    | BGM4108 Gimbal Motor + SimpleFOC         | BLDC       | 0.20        | 400     | Variable      | No           | 32                       | 46.0 x 46.0 x 24.0 | 50.78        |
| 6    | 12V 28BYJ-48 (Modified to Bipolar)       | Stepper    | 0.10        | 15      | Variable      | No           | 35                       | 28.0 x 28.0 x 19.0 | 14.90        |
| 7    | 25GA-370 Gear Motor (12V)                | Brushed DC | 0.50        | 60      | Gearbox Fixed | No           | 45                       | 25.0 x 25.0 x 52.0 | 32.50        |
| 8    | NEMA 14 + TMC2209 Driver                 | Stepper    | 0.15        | 400     | Variable      | No           | 38                       | 35.0 x 35.0 x 26.0 | 31.85        |
| 9    | N20 Micro Gearmotor (12V, 60 RPM)        | Brushed DC | 0.25        | 60      | Gearbox Fixed | No           | 45                       | 26.0 x 12.0 x 10.0 | 3.12         |
| 10   | MG996R Continuous Rotation Servo         | Servo      | 0.90        | 100     | Variable      | No           | 50                       | 40.7 x 19.7 x 42.9 | 34.40        |
## Shortlist

### 1. NEMA 17 + TMC2209
This motor is extremely well documented and has a low noise level when paired with the TMC2209 controller. 

### 2. JGY-370 Worm Gear Motor
This is a slightly louder, more powerful alternative to the NEMA, the second best option if the NEMA turns out to be underpowered in torque (0.40 Nm vs 1.00 Nm). Has an additional benefit of being self-locking. Slightly above the noise limit by 2dB which is an acceptable margin.

### 3. NEMA 17 (5:1 Planetary Geared) + TMC2209
Same motor as Option 1, but geared to increase torque and reduce max RPM. Similar noise level and torque to Option 2, but ranked lower due to increased complexity.