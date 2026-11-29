#include "LearningEngine.h"
#include <math.h>

namespace waddleBrain {
bool LearningEntry::update(float utility, float alpha) {
    if (experiences == UINT32_MAX || !(utility >= 0 && utility <= 1)) return false;
    ++experiences;
    estimatedReward += (utility - estimatedReward) / float(experiences);

    adaptive.update(utility, !currentOuting, alpha);
    if (!currentOuting) ++outings;
    ++currentOuting;
    if (currentOuting > largestOuting) largestOuting = currentOuting;

    ++measured;
    const float delta = utility - measuredMean;
    measuredMean += delta / float(measured);
    m2 += delta * (utility - measuredMean);
    if (m2 < 0) m2 = 0;
    return true;
}

bool LearningEntry::valid() const {
    if (!adaptive.valid(measured)) return false;
    if (!(estimatedReward >= 0 && estimatedReward <= 1) || (!experiences && estimatedReward != 0) ||
        measured > experiences || !(measuredMean >= 0 && measuredMean <= 1) ||
        !(m2 >= 0 && m2 <= float(measured) * .251f) || (measured < 2 && m2 != 0)) return false;
    if (!measured) return !outings && !largestOuting && !currentOuting && !measuredMean;
    if (!outings || !largestOuting || largestOuting > measured || outings > measured - largestOuting + 1 ||
        currentOuting > largestOuting) return false;
    return uint64_t(outings) * largestOuting >= measured;
}

float LearningEntry::variance() const { return measured >= 2 ? m2 / float(measured - 1) : -1.0f; }

float LearningEntry::uncertainty() const {
    if (!measured || !largestOuting) return .65f;
    const float cluster = float(measured) / float(largestOuting);
    const float effective = cluster < float(outings) ? cluster : float(outings);
    const float sd = measured >= 2 ? sqrtf(variance()) : .5f;
    const float legacy = float(experiences - measured) / float(experiences);
    const float width = (.13f + .8f * sd) / sqrtf(effective) + .28f * legacy;
    return fminf(.65f, fmaxf(.025f, width));
}

EvidenceStrength LearningEntry::strength() const {
    if (!experiences) return EvidenceStrength::Unknown;
    if (measured < 4 || outings < 2 || uint64_t(largestOuting) * 4 > uint64_t(measured) * 3)
        return EvidenceStrength::Limited;
    if (measured >= 12 && outings >= 4 && largestOuting <= measured / 2 &&
        uint64_t(measured) * 4 >= uint64_t(experiences) * 3 && uncertainty() <= .18f)
        return EvidenceStrength::Established;
    return EvidenceStrength::Developing;
}

const char* evidenceStrengthName(EvidenceStrength level) {
    switch (level) {
        case EvidenceStrength::Unknown: return "Unknown";
        case EvidenceStrength::Limited: return "Limited";
        case EvidenceStrength::Developing: return "Developing";
        case EvidenceStrength::Established: return "Established";
    }
    return "Unknown";
}
}

