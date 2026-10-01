#pragma once
namespace wavex_ui {
// Hardware display ownership is outside input dispatch tests.
class DisplayManager {
   public:
    static DisplayManager& instance() {
        static DisplayManager instance;
        return instance;
    }
    void noteUserActivity() { ++activity_count; }
    unsigned activity_count = 0;
};
}  // namespace wavex_ui
