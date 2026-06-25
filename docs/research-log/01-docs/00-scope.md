## Problem
Opening blinds automatically has a range of benefits: 
 - Easier to wake up in mornings, and aligns circadian rhythm
 - Provides more sunlight during day (for an office, this helps improve mood, among other health benefits)

Commercial options have some limitations:
 - Can be very expensive
 - Cheaper models are very loud when in operation (>50dB)

## Goal
1. Low-cost (<$100)
2. Compatible with beaded-chain blinds
3. Near-silent (<40dB)

## Features
1. Actuate beaded-chain with positional control (e.g. set to 50%)
	1. High precision is not crucial, aside from the start and end positions. However, end position is a mechanical limit (blinds cannot go further than highest position).
2. Controlled via Google Home or Home Assistant for scheduled automations.
3. Device should be compact
4. Powered externally with power supply (extremely clean, minimal, easy to hide cable)
5. Buttons should be minimised for aesthetic
	1. Possible structure
		1. Ver. 1 - up/ down pushbuttons, power toggle. accessible port for microcontroller. no pcb (wires)
		2. Ver. 2 - power toggle only - small, hidden same-color micro latch switch. hidden port for microcontroller (possibly a friction fit soft tpu plastic cover for it or similar, like a port cover, same color). pcb.
6. Easily replaceable components (motor, pcb, microcontroller). highest priority for replicability is the cog/sprocket for the beaded chain which MUST be hot swappable in seconds 
7. Custom PCB for final product
8. Clean, minimal box design with all internals hidden, mountable to a wall with standard screws