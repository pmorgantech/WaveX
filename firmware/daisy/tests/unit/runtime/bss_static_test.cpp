#include "bss_static.hpp"

#include <gtest/gtest.h>
namespace {
struct State {
    static int constructors;
    int value = 75;
    State() { ++constructors; }
};
int State::constructors = 0;
}  // namespace
TEST(BssStatic, DeferredConstructionDoesNotTouchUnavailableRam) {
    State::constructors = 0;
    WaveX::BssStatic<State, false> late;
    EXPECT_EQ(State::constructors, 0);
    late.Construct();
    EXPECT_EQ(State::constructors, 1);
    EXPECT_EQ(late.Get().value, 75);
    late.Get().value = 0;
    late.Reconstruct();
    EXPECT_EQ(State::constructors, 2);
    EXPECT_EQ(late.Get().value, 75);
}
