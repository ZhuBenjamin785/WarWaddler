#pragma once

#include <stdarg.h>
#include <stdio.h>

class CsvBuffer {
public:
    CsvBuffer(char* output, size_t capacity) : output(output), capacity(capacity) {}

    void append(const char* format, ...) {
        if (used >= capacity) return;
        va_list values;
        va_start(values, format);
        const int length = vsnprintf(output + used, capacity - used, format, values);
        va_end(values);
        used = length < 0 || static_cast<size_t>(length) >= capacity - used ? capacity : used + length;
    }

    size_t size() const { return used < capacity ? used : 0; }

private:
    char* output;
    size_t capacity, used = 0;
};
