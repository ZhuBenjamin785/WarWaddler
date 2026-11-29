#pragma once
#include "WaddleLife.h"

namespace waddleBrain { class BrainFiles; }
namespace waddleLife {
void loadLife(Life& life, uint32_t now, uint64_t identity);
bool saveLife(Life& life, Snapshot& snapshot);
const char* exportLife(waddleBrain::BrainFiles& files, const Snapshot& snapshot);
}
