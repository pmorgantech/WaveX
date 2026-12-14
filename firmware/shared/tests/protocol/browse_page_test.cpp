#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;

TEST(BrowsePageProtocol, RequestAndReplyRoundTripRetainCorrelation) {
    BrowsePageRequest request;
    request.request_id = 0x12345678;
    request.start_index = 499;
    request.filter = BrowseFilter::Drum;
    std::strcpy(request.path, "/kits");
    std::array<uint8_t, 256> frame{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  frame.data(), frame.size(), MSG_BROWSE_PAGE_REQ, &request, sizeof(request)),
              0u);
    BrowsePageRequest parsed;
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(frame.data(), MSG_BROWSE_PAGE_REQ, &parsed, sizeof(parsed)));
    EXPECT_TRUE(IsValidBrowsePageRequest(parsed));
    EXPECT_EQ(std::memcmp(&request, &parsed, sizeof(parsed)), 0);
    BrowsePageHeader page;
    page.request_id = request.request_id;
    page.start_index = request.start_index;
    page.filter = request.filter;
    BrowseRespHeader listing(500, 1);
    FileEntryWire entry(0, 12345, "kick.wav");
    std::array<uint8_t, sizeof(page) + sizeof(listing) + sizeof(entry)> payload{}, result{};
    std::memcpy(payload.data(), &page, sizeof(page));
    std::memcpy(payload.data() + sizeof(page), &listing, sizeof(listing));
    std::memcpy(payload.data() + sizeof(page) + sizeof(listing), &entry, sizeof(entry));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  frame.data(), frame.size(), MSG_BROWSE_PAGE_RESP, payload.data(), payload.size()),
              0u);
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        frame.data(), MSG_BROWSE_PAGE_RESP, result.data(), result.size()));
    EXPECT_EQ(payload, result);
    EXPECT_TRUE(IsValidBrowsePageResponse(result.data(), result.size()));
    EXPECT_FALSE(IsValidBrowsePageResponse(result.data(), result.size() - 1));
    result[4] = 1;
    EXPECT_FALSE(IsValidBrowsePageResponse(result.data(), result.size()));
}
TEST(BrowsePageProtocol, RejectsInvalidIdentityVersionFilterAndPath) {
    BrowsePageRequest request;
    std::strcpy(request.path, "/");
    EXPECT_FALSE(IsValidBrowsePageRequest(request));
    request.request_id = 1;
    EXPECT_TRUE(IsValidBrowsePageRequest(request));
    request.version = 1;
    EXPECT_FALSE(IsValidBrowsePageRequest(request));
    request.version = 2;
    request.filter = static_cast<BrowseFilter>(255);
    EXPECT_FALSE(IsValidBrowsePageRequest(request));
    request.filter = BrowseFilter::All;
    std::memset(request.path, 'x', sizeof(request.path));
    EXPECT_FALSE(IsValidBrowsePageRequest(request));
}

TEST(BrowsePageProtocol, AcceptsWideCursorsAndRejectsPastDirectoryBound) {
    BrowsePageRequest request;
    request.request_id = 1;
    std::strcpy(request.path, "/");
    for (uint16_t index: {255, 256, 257, 499}) {
        request.start_index = index;
        EXPECT_TRUE(IsValidBrowsePageRequest(request));
    }
    request.start_index = 500;
    EXPECT_FALSE(IsValidBrowsePageRequest(request));
    EXPECT_TRUE(BrowseFileMatches("Saved.WXB", BrowseFilter::Banks));
    EXPECT_FALSE(BrowseFileMatches("Saved.WXV", BrowseFilter::Banks));
    EXPECT_FALSE(BrowseFileMatches("Saved.WXB", BrowseFilter::Voices));
}

TEST(BrowsePageProtocol, ProjectAndPatternFiltersMatchOnlyTheirExtension) {
    EXPECT_TRUE(BrowseFilterValid(BrowseFilter::Projects));
    EXPECT_TRUE(BrowseFilterValid(BrowseFilter::Patterns));
    EXPECT_FALSE(BrowseFilterValid(
        static_cast<BrowseFilter>(static_cast<uint8_t>(BrowseFilter::Patterns) + 1)));
    EXPECT_TRUE(BrowseFileMatches("Song.WXP", BrowseFilter::Projects));
    EXPECT_FALSE(BrowseFileMatches("Song.wxpat", BrowseFilter::Projects));
    EXPECT_FALSE(BrowseFileMatches("Song.wxp.old", BrowseFilter::Projects));
    EXPECT_FALSE(BrowseFileMatches("Song.wxb", BrowseFilter::Projects));
    EXPECT_TRUE(BrowseFileMatches("Beat.WxPat", BrowseFilter::Patterns));
    EXPECT_FALSE(BrowseFileMatches("Beat.wxp", BrowseFilter::Patterns));
    EXPECT_FALSE(BrowseFileMatches("Beat.wav", BrowseFilter::Patterns));
    EXPECT_TRUE(BrowseFilterListsFilesOnly(BrowseFilter::Projects));
    EXPECT_TRUE(BrowseFilterListsFilesOnly(BrowseFilter::Patterns));
    EXPECT_FALSE(BrowseFilterListsFilesOnly(BrowseFilter::Voices));
    char stem[24];
    ASSERT_TRUE(BrowseStemOf("Night Set.WXP", ".wxp", stem, sizeof(stem)));
    EXPECT_STREQ(stem, "Night Set");
    ASSERT_TRUE(BrowseStemOf("a.wxpat", ".wxpat", stem, sizeof(stem)));
    EXPECT_STREQ(stem, "a");
    EXPECT_FALSE(BrowseStemOf(".wxp", ".wxp", stem, sizeof(stem)));
    EXPECT_FALSE(BrowseStemOf("a.wxpat", ".wxp", stem, sizeof(stem)));
    EXPECT_FALSE(BrowseStemOf("abcd.wxp", ".wxp", stem, 4));  // no room for the NUL
    EXPECT_TRUE(BrowseStemOf("abc.wxp", ".wxp", stem, 4));
    uint8_t payload[BROWSE_DIRECTORY_PATH_MAX + 3];
    for (BrowseFilter f: {BrowseFilter::Projects, BrowseFilter::Patterns}) {
        const auto n = EncodeBrowseRequest(payload, sizeof(payload), "/wavex/x", 0, f);
        uint8_t start = 1;
        char path[BROWSE_DIRECTORY_PATH_MAX];
        BrowseFilter decoded = BrowseFilter::All;
        ASSERT_TRUE(DecodeBrowseRequest(payload, n, start, path, decoded));
        EXPECT_EQ(decoded, f);
    }
}
