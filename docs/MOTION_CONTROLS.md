# DS player-space motion pointing

Lilt uses JibbSmart's **player-space turn** mapping, not a fixed yaw/roll sum.
Turn the controller left/right relative to gravity; pitch remains controller-local.
This handles flat, upright, inverted and intermediate holding positions without
choosing a local yaw or roll axis.

## References and dependency

- [Player Space Gyro (and Alternatives) Explained](https://gyrowiki.jibbsmart.com/blog:player-space-gyro-and-alternatives-explained)
  by Julian “Jibb” Smart explains the mapping and gravity estimation.
- The original [JibbSmart/JoyShockMapper](https://github.com/JibbSmart/JoyShockMapper)
  is older; the article links the maintained Electronicks fork. Its
  [`PLAYER_TURN` implementation](https://github.com/Electronicks/JoyShockMapper/blob/bb69784488937e0a5e21988b966eccd9f04d504e/JoyShockMapper/src/main.cpp#L489-L499)
  uses a relaxation factor of **2** (a 60-degree buffer).
- [GamepadMotionHelpers](https://github.com/JibbSmart/GamepadMotionHelpers/tree/f1a76007ec058122a4bb6f19c816c6c0c7b7f12a)
  by Julian “Jibb” Smart is pinned to that commit, with an archive checksum in
  `CMakeLists.txt`. It provides both sensor fusion and player-space conversion.
  Its MIT license is installed as `LICENSE-GamepadMotionHelpers.txt`.

## Mapping and sensor fusion

`src/motion.hpp` adapts SDL's Y-up motion coordinates to GamepadMotionHelpers:

- SDL gyro radians/second are converted to degrees/second for the library.
- SDL acceleration in m/s² is converted to g-force.
- A plausible first accelerometer reading seeds the gravity vector.
- The upstream `GamepadMotionHelpers::Motion` predicts gravity from gyro rotation
  and corrects it with its shake-aware accelerometer filter. We use this
  lower-level fusion object to seed gravity directly, without a synthetic warm-up.
- Gravity is normalized before `CalculatePlayerSpaceGyro`, with relaxation **2**.
  Gravity determines the horizontal direction; the yaw/roll vector length
  determines magnitude, pinched toward zero near ambiguous/off-axis turns.
- Vertical movement uses local pitch. Rates are converted back to radians/second.

This uses the SDL driver's sensor calibration where provided; no additional
automatic bias calibration is enabled. Gravity tracking and gyro calibration
are separate concerns.

`Input::snapshot_motion` reads both sensors and advances fusion once per frontend
frame. Repeated Libretro input polls do not integrate motion again. Sensor
enablement, gravity state and touch state reset on pause, focus loss, P1
reassignment, disconnect, or core unload. An event-pump cycle after activation
avoids initializing from SDL's old disabled-sensor readings.

A brief invalid/missing accelerometer reading does not discard known gravity:
gyro prediction continues until the accelerometer returns. If no gravity has
been established (including gyro-only controllers), the fallback is ordinary
local yaw/pitch, not an invented player-space orientation.

## Preserved pointer behavior

The mapped Touch Joystick action and pointer joystick still operate the same
cursor; no extra physical button is reserved. Mouse arbitration, DS touch-region
clipping, layout cycling and pause/resume release rules are unchanged.

X/Y sensitivity percentages and the existing pointer gain remain unchanged.
At 100%, a processed angular rate of 1 radian/second produces 0.8 displayed-axis
units/second before the existing output deadzone. This is a 2D DS cursor scale,
**not** JoyShockMapper's camera-angle “natural sensitivity.”

`tests/motion_tests.cpp` checks the reference formula over multiple orientations,
normalization, SI unit conversion, fusion through a 90-degree pitch, acceleration
impulses, missing/invalid samples, and lifecycle resets. Virtual SDL sensor tests
cover both sensors, a gyro-only fallback, and the pointer path into the core.
