#pragma once

namespace usbRecordings {
void begin();
void poll(bool recording, bool (*mountCard)());
void reset();
bool busy();
}
