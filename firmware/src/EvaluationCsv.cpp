#include "PerformanceEvaluator.h"
#include "CsvBuffer.h"

namespace {
void field(CsvBuffer& row, uint32_t value) {
    row.append(",%lu", static_cast<unsigned long>(value));
}

void optionalDecimal(CsvBuffer& row, bool valid, float value) {
    if (valid) row.append(",%.5f", value);
    else row.append(",N/A");
}

void batteryFields(CsvBuffer& row, const BatterySamples& battery) {
    field(row, battery.count);
    if (battery.count) {
        field(row, battery.first);
        field(row, battery.last);
        field(row, battery.low);
        field(row, battery.high);
    } else row.append(",N/A,N/A,N/A,N/A");
}
}

const char evaluationCsvHeader[] =
    "session_id,start_elapsed_ms,end_elapsed_ms,duration_ms,operating_profile,end_reason,"
    "movement_mode,mean_speed_mph,radio_activity,imu_motion,battery_pct,gps_fix_fraction,context_samples,context_change_mask,"
    "presented_observations,recorded_observations,observable_drops,unconfirmed_observations,sd_errors,"
    "scan_cycles,scan_active_ms,scan_failures,result_batches,result_work_us,sd_syncs,sd_sync_us,"
    "heap_samples,min_heap_bytes,max_heap_bytes,polls,excess_poll_ms,longest_poll_gap_ms,"
    "gps_live_ms,gps_fix_ms,gps_excess_poll_ms,gps_valid_sentences,gps_checksum_errors,"
    "battery_pct_samples,first_pct,last_pct,min_pct,max_pct,"
    "battery_mv_samples,first_mv,last_mv,min_mv,max_mv,battery_measurement_confidence,"
    "reliability,energy,processing,gps_quality,reward,confidence,reliability_constraint,"
    "full_window,sufficient_evidence,comparable,suitable_for_learning,reward_version,contributor_mask,"
    "effective_reliability_weight,effective_energy_weight,effective_processing_weight,effective_gps_weight\n";

size_t formatEvaluationRow(char* buffer, size_t capacity, const char* session, uint32_t sessionStart,
                           const PerformanceEvaluation& evaluation) {
    CsvBuffer row(buffer, capacity);
    row.append("%s", session);
    field(row, evaluation.startMs - sessionStart);
    field(row, evaluation.endMs - sessionStart);
    field(row, evaluation.durationMs());
    row.append(",%s,%s", profileName(evaluation.profile), evaluationEndName(evaluation.reason));

    const auto& context = evaluation.context;
    row.append(",%s", movementModeName(context.movement));
    optionalDecimal(row, context.meanSpeedMph.valid, context.meanSpeedMph.value);
    row.append(",%s,%s", context.activity.valid ? radioActivityName(context.activity.value) : "N/A",
               context.imuMotion.valid ? physicalMotionName(context.imuMotion.value) : "N/A");
    if (context.batteryPercent.valid) field(row, context.batteryPercent.value);
    else row.append(",N/A");
    optionalDecimal(row, context.gpsFixFraction.valid, context.gpsFixFraction.value);
    field(row, context.samples);
    field(row, context.changes);

    const auto& raw = evaluation.raw;
    const uint32_t counts[] = {
        raw.recorded + raw.dropped + raw.unconfirmed, raw.recorded, raw.dropped, raw.unconfirmed, raw.sdErrors,
        raw.scanCycles, raw.cycleMs, raw.scanFailures, raw.resultBatches, raw.resultWorkUs, raw.sdSyncs, raw.sdSyncUs,
        raw.heapSamples,
    };
    for (const auto value : counts) field(row, value);
    if (raw.heapSamples) {
        field(row, raw.minHeap);
        field(row, raw.maxHeap);
    } else row.append(",N/A,N/A");
    const uint32_t timings[] = {
        raw.polls, raw.stallMs, raw.longestPollGapMs, raw.gpsLiveMs, raw.gpsFixMs,
        raw.gpsStallMs, raw.gpsSentences, raw.gpsChecksumErrors,
    };
    for (const auto value : timings) field(row, value);
    batteryFields(row, raw.percent);
    batteryFields(row, raw.millivolts);
    optionalDecimal(row, true, evaluation.batteryConfidence);
    for (const auto& score : evaluation.scores) optionalDecimal(row, score.valid, score.value);
    optionalDecimal(row, evaluation.reward.valid, evaluation.reward.value);
    optionalDecimal(row, true, evaluation.confidence);
    row.append(",%s", reliabilityName(evaluation.reliability));
    field(row, evaluation.fullWindow);
    field(row, evaluation.sufficientEvidence);
    field(row, evaluation.comparable);
    field(row, evaluation.suitableForLearning);
    field(row, evaluation.rewardVersion);
    field(row, evaluation.contributors);
    for (const auto weight : evaluation.effectiveWeights) optionalDecimal(row, true, weight);
    row.append("\n");
    return row.size();
}
