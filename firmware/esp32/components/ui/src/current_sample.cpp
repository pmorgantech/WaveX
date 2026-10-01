#include "ui/current_sample.h"

#include "inter_mcu.h"

namespace wavex_ui {

namespace {
uint16_t s_current_sample_id = 0;
WaveX::Comm::SampleSessionSnapshot s_selection_session;
}  // namespace

uint16_t getCurrentSampleId() {
    const auto session = inter_mcu_sample_session();
    if (!session.boot || session.boot != s_selection_session.boot ||
        session.epoch != s_selection_session.epoch)
        s_current_sample_id = 0;
    return s_current_sample_id;
}

void setCurrentSampleId(uint16_t sample_id) {
    s_current_sample_id = sample_id;
    s_selection_session = inter_mcu_sample_session();
}

}  // namespace wavex_ui
