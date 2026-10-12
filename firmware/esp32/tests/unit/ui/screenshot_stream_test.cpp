#include <gtest/gtest.h>

#include "ui/ui_screenshot_stream.h"

#include <array>
#include <string>
#include <vector>

namespace {

TEST(ScreenshotStream, EncodesBinaryPayloadWithExactLineBoundariesAndMarkers) {
    std::array<uint8_t, 67> data{};
    data.back() = 0xFF;
    std::vector<std::string> lines;
    ASSERT_TRUE(wavex_ui::WriteScreenshotFrame(
        data.data(), data.size(), 1280, 800, 0x9438be4f, [&](const char* line) {
            lines.emplace_back(line);
            return true;
        }));
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0],
              "=== WAVEX SCREENSHOT BEGIN w=1280 h=800 fmt=rgb565 enc=rle+b64 len=67 ===");
    EXPECT_EQ(lines[1], std::string(88, 'A'));
    EXPECT_EQ(lines[2], "/w==");
    EXPECT_EQ(lines[3], "=== WAVEX SCREENSHOT END crc=9438be4f ===");
}

TEST(ScreenshotStream, PreservesBase64PaddingAndDoesNotAddEmptyPayloadLine) {
    const uint8_t data[] = {'f', 'o', 'o'};
    const char* expected[] = {"Zg==", "Zm8=", "Zm9v"};
    for (size_t size = 1; size <= sizeof(data); ++size) {
        std::vector<std::string> lines;
        ASSERT_TRUE(wavex_ui::WriteScreenshotFrame(data, size, 1, 1, 0, [&](const char* line) {
            lines.emplace_back(line);
            return true;
        }));
        ASSERT_EQ(lines.size(), 3u);
        EXPECT_EQ(lines[1], expected[size - 1]);
    }
}

TEST(ScreenshotStream, RefusedLineAbortsWithoutRetryOrSuccessfulEnd) {
    std::array<uint8_t, 133> data{};  // Three payload lines, including a short tail.
    for (size_t refused = 0; refused < 5; ++refused) {
        SCOPED_TRACE(refused);
        size_t attempts = 0;
        std::vector<std::string> accepted;
        EXPECT_FALSE(wavex_ui::WriteScreenshotFrame(
            data.data(), data.size(), 1280, 800, 0, [&](const char* line) {
                if (attempts++ == refused)
                    return false;
                accepted.emplace_back(line);
                return true;
            }));
        EXPECT_EQ(attempts, refused + 1);
        EXPECT_EQ(accepted.size(), refused);
        for (const auto& line: accepted)
            EXPECT_EQ(line.find("SCREENSHOT END"), std::string::npos);
    }
}

TEST(ScreenshotStream, NextRequestStartsFreshAfterTransportFailure) {
    const uint8_t data[] = {'f', 'o', 'o'};
    EXPECT_FALSE(wavex_ui::WriteScreenshotFrame(
        data, sizeof(data), 1, 1, 0, [](const char*) { return false; }));
    std::vector<std::string> lines;
    EXPECT_TRUE(wavex_ui::WriteScreenshotFrame(data, sizeof(data), 1, 1, 0, [&](const char* line) {
        lines.emplace_back(line);
        return true;
    }));
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_NE(lines.front().find("SCREENSHOT BEGIN"), std::string::npos);
    EXPECT_EQ(lines[1], "Zm9v");
    EXPECT_EQ(lines.back(), "=== WAVEX SCREENSHOT END crc=00000000 ===");
}

}  // namespace
