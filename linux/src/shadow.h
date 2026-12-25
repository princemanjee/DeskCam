// Where a window is in the picture that the desktop gives of it.
#pragma once
#include "composer.h"

namespace deskcam {

// The part of `crop` without the shadow around the window. The shadow lets something through, the window does not:
// from the middle of each side it goes inwards to the first pixel that is not see-through (fourth byte 255). A
// line without one cuts nothing. `crop` must lie inside of the picture.
Rect WithoutShadow(const Picture& picture, const Rect& crop);

}
