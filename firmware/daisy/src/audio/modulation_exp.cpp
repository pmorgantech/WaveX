#include "modulation_exp.hpp"

namespace WaveX::AudioEngine {
WAVEX_BACKGROUND_DATA ModulationExpTable modulation_exp_table;

void InitModulationExpTable() {
    static bool initialized = false;
    if (!initialized) {
        modulation_exp_table.Init();
        initialized = true;
    }
}
}  // namespace WaveX::AudioEngine
