#include "gameplay/AimGuide.hpp"

#include <vector>

#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"

namespace spindle::gameplay {

ThrowPreview previewThrow(const Playfield& field, const Rotor& rotor, std::uint64_t tick) {
    ThrowPreview out;
    if (field.status() != FieldStatus::Playing) return out;
    Playfield f = field;
    Rotor r = rotor;
    f.takeShieldBreaks();
    f.takeBounces();
    for (int n = 0; n < kPreviewTickLimit; ++n) {
        const std::uint64_t t = tick + 1 + static_cast<std::uint64_t>(n);
        const double before = r.state().angle;
        r.advance(geom::kTickSeconds);
        const double delta = collision::wrapAngle(r.state().angle - before);
        if (n == 0 && !f.fire(t)) return out;
        const bool twinBefore = f.twinArmed();
        f.step(t, geom::kTickSeconds, before, delta);
        out.ticks = n + 1;
        if (f.takeShieldBreaks() > 0 || f.takeBounces() > 0 || f.status() == FieldStatus::Failed) {
            out.valid = true;
            out.touches = true;
            out.relAngle = collision::wrapAngle(geom::kAttachAngle - r.state().angle);
            return out;
        }
        if (f.inFlight() == 0) {
            // The fired needle lands last (needles in flight land in launch order); a twin sticks right after it.
            const std::vector<double>& a = f.attachedAngles();
            const std::size_t back = twinBefore && !f.twinArmed() ? 2 : 1;
            if (a.size() < back) return out;
            out.valid = true;
            out.relAngle = a[a.size() - back];
            return out;
        }
    }
    return out;
}

} // namespace spindle::gameplay
