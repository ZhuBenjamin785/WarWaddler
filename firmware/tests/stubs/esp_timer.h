#pragma once
#include <stdint.h>
namespace lifeFixtures {
inline int64_t& microseconds() { static int64_t value = 0; return value; }
}
inline int64_t esp_timer_get_time() { return lifeFixtures::microseconds(); }
