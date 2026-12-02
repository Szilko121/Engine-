#pragma once

namespace sz {
// Editor-only override; the scene camera remains authoritative when disabled.
struct DDGIPreviewSettings {
    bool overrideCamera=false, enabled=true, relocation=true, classification=true;
    float spacing=2.0f, intensity=1.0f, hysteresis=.95f;
    int rays=128, debug=0;
};
} // namespace sz
