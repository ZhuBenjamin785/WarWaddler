#include "UsbRecordings.h"
#include <Arduino.h>
#include <SD.h>
#include <mbedtls/sha256.h>

namespace usbRecordings {
namespace {
constexpr size_t chunkSize = 512;
constexpr uint32_t timeoutMs = 120000;
File reading;
mbedtls_sha256_context hash;
uint32_t length, remaining, lastCommand;
char name[13], receipt[65], input[112];
size_t used;
bool overflow;

bool recordingName(const char* value) {
    if (strlen(value) != 12 || (value[0] != 'R' && value[0] != 'r') || strcasecmp(value + 8, ".csv") != 0)
        return false;
    for (int i = 1; i < 8; ++i) if (!isxdigit(static_cast<unsigned char>(value[i]))) return false;
    return true;
}

bool reply(const char* text) {
    const size_t length = strlen(text);
    return Serial.write(reinterpret_cast<const uint8_t*>(text), length) == length;
}

void listRecordings() {
    File root = SD.open("/");
    if (!root || !root.isDirectory()) { reply("ERR could not read the SD card\n"); return; }
    while (File entry = root.openNextFile()) {
        const char* basename = entry.name();
        if (basename && *basename == '/') ++basename;
        if (basename && !entry.isDirectory() && recordingName(basename)) {
            char row[48];
            snprintf(row, sizeof(row), "FILE %s %lu\n", basename, static_cast<unsigned long>(entry.size()));
            if (!reply(row)) return;
        }
        entry.close();
    }
    reply("END\n");
}

void openRecording(const char* requested) {
    reset();
    if (!recordingName(requested)) { reply("ERR invalid recording name\n"); return; }
    char path[14];
    snprintf(path, sizeof(path), "/%s", requested);
    reading = SD.open(path, FILE_READ);
    if (!reading || reading.isDirectory() || mbedtls_sha256_starts_ret(&hash, 0) != 0) {
        reset();
        reply("ERR could not open the recording\n");
        return;
    }
    memcpy(name, requested, sizeof(name));
    length = remaining = reading.size();
    char header[32];
    snprintf(header, sizeof(header), "DATA %lu\n", static_cast<unsigned long>(length));
    if (!reply(header)) reset();
}

void nextChunk() {
    if (!reading) { reply("ERR no recording is open\n"); return; }
    if (remaining == 0) {
        unsigned char digest[32];
        reading.close();
        if (mbedtls_sha256_finish_ret(&hash, digest) != 0) {
            reset();
            reply("ERR could not verify the recording\n");
            return;
        }
        for (size_t i = 0; i < sizeof(digest); ++i) snprintf(receipt + 2 * i, 3, "%02x", unsigned(digest[i]));
        char answer[70];
        snprintf(answer, sizeof(answer), "SHA %s\n", receipt);
        if (!reply(answer)) reset();
        return;
    }
    const size_t count = remaining < chunkSize ? remaining : chunkSize;
    uint8_t frame[24 + chunkSize];
    const size_t header = snprintf(reinterpret_cast<char*>(frame), 24, "CHUNK %u\n", unsigned(count));
    uint8_t* payload = frame + header;
    if (reading.read(payload, count) != int(count) || mbedtls_sha256_update_ret(&hash, payload, count) != 0) {
        reset();
        reply("ERR could not read the recording\n");
        return;
    }
    if (Serial.write(frame, header + count) != header + count) { reset(); return; }
    remaining -= count;
}

void removeVerified(char* command) {
    char* space = strchr(command, ' ');
    if (!space) { reply("ERR missing verification receipt\n"); return; }
    *space++ = 0;
    if (reading || !*receipt || strcmp(command, name) != 0 || strcmp(space, receipt) != 0) {
        reply("ERR recording was not verified\n");
        return;
    }
    char path[14];
    snprintf(path, sizeof(path), "/%s", name);
    File current = SD.open(path, FILE_READ);
    const bool unchanged = current && !current.isDirectory() && current.size() == length;
    if (current) current.close();
    reset();
    reply(unchanged && SD.remove(path) ? "REMOVED\n" : "ERR verified copy saved, but SD removal failed\n");
}

void dispatch(char* command, bool recording, bool (*mountCard)()) {
    if (strncmp(command, "WW1 ", 4) != 0) return;
    command += 4;
    lastCommand = millis();
    if (strncmp(command, "HELLO ", 6) == 0 && strlen(command + 6) == 16) {
        for (const char* p = command + 6; *p; ++p)
            if (!isxdigit(static_cast<unsigned char>(*p))) return;
        reset();
        char hello[29];
        snprintf(hello, sizeof(hello), "\nWW1 READY %s\n", command + 6);
        reply(hello);
    } else if (strcmp(command, "PING") == 0) {
        reply("PONG\n");
    } else if (recording) {
        reset();
        reply("ERR stop waddling before importing\n");
    } else if (!mountCard()) {
        reset();
        reply("ERR could not mount the SD card\n");
    } else if (strcmp(command, "LIST") == 0) {
        reset();
        listRecordings();
    } else if (strncmp(command, "OPEN ", 5) == 0) openRecording(command + 5);
    else if (strcmp(command, "NEXT") == 0) nextChunk();
    else if (strncmp(command, "COMMIT ", 7) == 0) removeVerified(command + 7);
    else reply("ERR unknown import command\n");
}
}

void begin() {
    mbedtls_sha256_init(&hash);
    Serial.setTxBufferSize(2048);
    Serial.begin(115200);
    Serial.setTxTimeoutMs(180);
}

void reset() {
    if (reading) reading.close();
    *name = *receipt = 0;
    length = remaining = 0;
}

bool busy() { return reading || *receipt; }

void poll(bool recording, bool (*mountCard)()) {
    if (busy() && millis() - lastCommand > timeoutMs) reset();
    for (int n = 0; n < 128 && Serial.available(); ++n) {
        const int value = Serial.read();
        if (value == '\n') {
            input[used] = 0;
            if (!overflow) dispatch(input, recording, mountCard);
            used = 0;
            overflow = false;
        } else if (value >= 32 && value <= 126 && !overflow && used < sizeof(input) - 1) {
            input[used++] = char(value);
        } else if (value != '\r') overflow = true;
    }
}
}
