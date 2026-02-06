/*
 * KonkiLED core implementation (split from monolith).
 *
 * Static effect.
 */

#include "konki_core.hpp"

namespace konki {

void Core::render_static_(uint32_t n)
{
    const konki_rgb8_t c = settings_.static_color;
    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

} // namespace konki

