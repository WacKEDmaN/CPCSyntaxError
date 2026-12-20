// CPCSyntaxError — CPC lightgun geometry and protocol helpers.
#pragma once
#include "common.h"

namespace cpcse {

inline constexpr int LIGHTGUN_VIEW_WIDTH = 768;
inline constexpr int LIGHTGUN_VIEW_HEIGHT = 544;
// THE WEST PHASER's light line (joystick up) is a pulse on each line the gun sees, from the
// moment the beam passes the aim. Crazy Shot (its own game; the code at &18DC) shows the
// shape: it polls for the pulse every 8 usec, then samples the line from 36 usec after it to
// the next line's pulse, and uses only where each pulse STARTS. So a pulse lasts at least 8
// usec and less than 36; which length between those changes nothing it reads.
inline constexpr int WESTPHASER_PULSE_USEC = 16;

bool westphaserBeamHit(double beamX, double beamY, double aimX, double aimY);
// The beam's character is the one under a light pen (its 16 picture pixels hold the aim).
bool lightPenBeamAtAim(double beamX, double beamY, double aimX, double aimY);
bool gunstickBeamAtAim(double beamX, double beamY, double aimX, double aimY, int characterWidth = 16);

} // namespace cpcse
