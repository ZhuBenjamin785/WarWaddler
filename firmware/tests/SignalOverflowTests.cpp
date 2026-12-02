#include "SignalOverflow.h"
#include <assert.h>
#include <chrono>
#include <string.h>

namespace {
class TempDisk final : public SignalOverflow::Device {
public:
    TempDisk() : file(tmpfile()) { assert(file); }
    ~TempDisk() { fclose(file); }
    bool read(uint16_t block, void* out) override {
        if (failReads) return false;
        if (!seek(block) || fread(out, SignalOverflow::blockBytes, 1, file) != 1) return false;
        if (corrupt) static_cast<unsigned char*>(out)[3] ^= 1;
        return true;
    }
    bool write(uint16_t block, const void* in) override {
        return !failWrites && seek(block) && fwrite(in, SignalOverflow::blockBytes, 1, file) == 1;
    }
    bool failWrites = false, failReads = false, corrupt = false;
private:
    FILE* file;
    bool seek(uint16_t block) { return fseek(file, (block - 1L) * SignalOverflow::blockBytes, SEEK_SET) == 0; }
};

uint64_t key(uint32_t serial) {
    // Distinct synthetic identifiers including equal address-like inputs in two radio domains.
    return UINT64_C(0x9e3779b97f4a7c15) * uint64_t(serial + 1);
}

void counts() {
    TempDisk disk;
    SignalOverflow overflow(disk);
    SignalHistory history;
    SignalHistory::Place here;
    uint32_t known = 0, wifi = 0, ble = 0;
    char label[16];
    formatSignalCount(label, true, 0, true);
    assert(!strcmp(label, "0"));
    const auto start = std::chrono::steady_clock::now();
    for (uint32_t i = 0; i < 110000; ++i) {
        assert(history.observe(key(i), here, 1, &overflow) == SignalHistory::FirstSeen);
        if (i % 2) ++ble;
        else ++wifi;
        known = wifi + ble;
        switch (known) {
            case 999: case 1023: case 1024: case 1025: case 5000: case 10000: case 99999: {
                char expect[16];
                snprintf(expect, sizeof(expect), "%lu", static_cast<unsigned long>(known));
                formatSignalCount(label, true, known, true);
                assert(!strcmp(label, expect) && strlen(label) <= 5);
                break;
            }
        }
    }
    const auto inserted = overflow.statistics();
    const auto midpoint = std::chrono::steady_clock::now();
    assert(known == 110000 && wifi == 55000 && ble == 55000 && !overflow.failed());
    assert(inserted.indexed == known - SignalHistory::exactCapacity);
    formatSignalCount(label, true, known, true);
    assert(!strcmp(label, "99999+"));
    formatSignalCount(label, true, 1024, false);
    assert(!strcmp(label, ">=1024"));
    formatSignalCount(label, false, 0, false);
    assert(!strcmp(label, "N/A"));
    for (uint32_t i = 0; i < known; ++i)
        assert(history.observe(key(i), here, 1, &overflow) == SignalHistory::Duplicate);
    const auto finish = std::chrono::steady_clock::now();
    const double insertMs = std::chrono::duration<double, std::milli>(midpoint - start).count();
    const double repeatMs = std::chrono::duration<double, std::milli>(finish - midpoint).count();
    printf("Exact 110000 unique and 110000 repeats. Host inserts %.1f ms, repeats %.1f ms, %u sectors (%u bytes), "
           "%lu reads + %lu writes at insertion, RAM %u + %u bytes.\n", insertMs, repeatMs, unsigned(inserted.blocks),
           unsigned(inserted.blocks * SignalOverflow::blockBytes), static_cast<unsigned long>(inserted.reads),
           static_cast<unsigned long>(inserted.writes), unsigned(sizeof(history)), unsigned(sizeof(overflow)));
    SignalHistory::Place west, east;
    west.set(1.0, 179.99995);
    east.set(1.0, -179.99995);
    const uint64_t seen = key(known - 1234);
    assert(history.observe(seen, west, 1, &overflow) == SignalHistory::Moved);
    assert(history.observe(seen, east, 1, &overflow) == SignalHistory::Duplicate);
    assert(overflow.statistics().indexed == inserted.indexed);
    history.clear();
    overflow.clear();
    assert(overflow.statistics().blocks == 0 && !overflow.failed());
    assert(history.observe(seen, here, 1, &overflow) == SignalHistory::FirstSeen);
}

void storageFailures() {
    SignalHistory::Place here;
    for (unsigned failure = 0; failure < 3; ++failure) {
        TempDisk disk;
        SignalHistory history;
        SignalOverflow overflow(disk);
        for (unsigned i = 0; i < 9000; ++i)
            assert(history.observe(key(i), here, 1, &overflow) == SignalHistory::FirstSeen);
        disk.failWrites = failure == 0;
        disk.failReads = failure == 1;
        disk.corrupt = failure == 2;
        uint32_t i = 9000;
        while (!overflow.failed() && i < 10000) history.observe(key(i++), here, 1, &overflow);
        assert(overflow.failed());
        assert(history.observe(key(11000), here, 1, &overflow) == SignalHistory::Unindexed);
        assert(history.observe(key(11000), here, 1, &overflow) == SignalHistory::Duplicate);
        assert(history.observe(key(0), here, 1, &overflow) == SignalHistory::Duplicate);
    }
}

void storageLimit() {
    TempDisk disk;
    SignalOverflow index(disk);
    SignalHistory::Place here;
    uint32_t seen = 0;
    while (index.observe(key(seen), here, 1) == SignalHistory::FirstSeen) {
        ++seen;
        assert(seen <= SignalOverflow::maximumBlocks * 31);
    }
    assert(index.failed() && index.statistics().blocks == SignalOverflow::maximumBlocks);
    assert(index.statistics().indexed == seen && seen >= 100000);
    assert(sizeof(SignalOverflow) <= 10500);
    printf("Bounded pressure test confirmed %lu overflow identifiers before the %u-block limit.\n",
           static_cast<unsigned long>(seen), unsigned(SignalOverflow::maximumBlocks));
}
}

int main() {
    counts();
    storageFailures();
    storageLimit();
    puts("Signal milestones, duplicates, radio domains, position, media faults and scratch limits passed.");
}

