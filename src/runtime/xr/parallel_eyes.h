// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Both eyes looking straight ahead, for a headset whose displays turn away from
// each other (PICO's by five degrees each). Used by the quest layer on a PICO and,
// where the player asks (VENTURE_EYES=parallel), by the runtime on a PC. A Quest's do not, and games made for
// it draw as if none did: far things stood at other places for each eye, and the
// sides that the turn adds to the view were missing. The game draws both eyes
// parallel, each with the wider outer side its display reaches, and the runtime
// turns the pictures onto the displays by the poses they were drawn with.
#include <openxr/openxr.h>

namespace venture::xr {
// Changes the two views of a stereo system in place; false where they are
// parallel already.
bool parallel_eyes(XrView (&views)[2]);
}  // namespace venture::xr
