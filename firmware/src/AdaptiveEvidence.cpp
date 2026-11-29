#include "LearningEngine.h"
#include <math.h>

namespace waddleBrain {
void AdaptiveEvidence::update(float utility, bool newOuting, float alpha) {
    age = 0;
    if (!samples) {
        mean = utility;
        weightSquares = outingSquares = outingWeight = 1;
    } else {
        const float keep = 1 - alpha;
        const float delta = utility - mean;
        mean += alpha * delta;
        moment = keep * (moment + alpha * delta * delta);
        weightSquares = keep * keep * weightSquares + alpha * alpha;

        const float previous = newOuting ? 0 : keep * outingWeight;
        outingSquares = fminf(1, keep * keep * outingSquares + 2 * previous * alpha + alpha * alpha);
        outingWeight = previous + alpha;
    }
    if (samples < UINT8_MAX) ++samples;
}

void AdaptiveEvidence::advance(uint32_t opportunities) {
    if (samples) age = opportunities > uint32_t(UINT16_MAX - age) ? UINT16_MAX : age + opportunities;
}

bool AdaptiveEvidence::valid(uint32_t measured) const {
    if (!samples) return mean == 0 && moment == 0 && weightSquares == 0 && outingSquares == 0 &&
        outingWeight == 0 && age == 0;
    if (samples > measured || !(mean >= 0 && mean <= 1) || !(moment >= 0 && moment <= .251f) ||
        !(weightSquares > 0 && weightSquares <= 1) || !(outingSquares >= weightSquares - .00001f && outingSquares <= 1) ||
        !(outingWeight >= 0 && outingWeight <= 1.00001f) || outingWeight * outingWeight > outingSquares + .00001f)
        return false;
    if (samples == 1) return !moment && weightSquares == 1 && outingSquares == 1;
    return weightSquares < 1 && weightSquares * samples >= .9999f;
}

float AdaptiveEvidence::variance() const { return samples > 1 ? moment / (1 - weightSquares) : -1; }

float AdaptiveEvidence::effective() const {
    if (!samples) return 0;
    const float recent = fminf(float(samples), fminf(1 / weightSquares, 1 / outingSquares));
    return recent / (1 + float(age) / 24);
}

float AdaptiveEvidence::uncertainty() const {
    if (!samples) return .65f;
    const float sd = samples > 1 ? sqrtf(variance()) : .5f;
    const float width = (.13f + .80f * sd) / sqrtf(fmaxf(.25f, effective())) + .10f * age / (24 + age);
    return fminf(.65f, fmaxf(.025f, width));
}

EvidenceStrength AdaptiveEvidence::strength(bool prior) const {
    if (!samples) return prior ? EvidenceStrength::Limited : EvidenceStrength::Unknown;
    const float support = effective();
    if (samples < 4 || support < 1.5f || age >= 36) return EvidenceStrength::Limited;
    if (samples >= 12 && support >= 4 && age < 24 && uncertainty() <= .18f) return EvidenceStrength::Established;
    return EvidenceStrength::Developing;
}

bool LearningEntry::decisionReady(uint32_t minimum) const {
    return experiences >= minimum;
}

float LearningEntry::decisionUtility(uint32_t minimum) const {
    if (!adaptive.samples) return experiences ? estimatedReward : -1;
    if (adaptive.samples >= minimum || experiences == adaptive.samples) return adaptive.mean;
    const float adaptiveShare = float(adaptive.samples) / minimum;
    return estimatedReward + adaptiveShare * (adaptive.mean - estimatedReward);
}
}
