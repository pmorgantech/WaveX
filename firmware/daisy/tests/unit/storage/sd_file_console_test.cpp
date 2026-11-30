#include "storage/sd_file_console.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <string>

namespace {
std::string Hex(const std::string& s) {
    std::string out;
    for (unsigned char c: s) {
        out += "0123456789abcdef"[c >> 4];
        out += "0123456789abcdef"[c & 15];
    }
    return out;
}
class SdFileConsoleTest : public ::testing::Test {
   protected:
    WaveX::Storage::SdFileConsole console;
    void SetUp() override { MockFatFS::Instance().Reset(); }
    std::string Cmd(const std::string& args, uint32_t epoch = 1) {
        char reply[256]{};
        console.Command(args.c_str(), 7, epoch, reply, sizeof(reply));
        return reply;
    }
};
TEST_F(SdFileConsoleTest, ListsFullNamesInBoundedChunksAndRejectsStaleCursor) {
    const std::string name = "HIL " + std::string(180, 'x') + ".wxv";
    MockFatFS::Instance().AddDirectory("0:/wavex/voices", {{name, false, 42, true}});
    EXPECT_NE(Cmd("OPEN " + Hex("0:/wavex/voices")).find("result=0"), std::string::npos);
    EXPECT_NE(Cmd("NEXT").find("len=188"), std::string::npos);
    EXPECT_NE(Cmd("NAME 0").find(Hex(name.substr(0, 80))), std::string::npos);
    EXPECT_NE(Cmd("NAME 80").find(Hex(name.substr(80, 80))), std::string::npos);
    EXPECT_NE(Cmd("NAME 160").find(Hex(name.substr(160))), std::string::npos);
    EXPECT_NE(Cmd("NAME 188").find("ERR"), std::string::npos);
    EXPECT_NE(Cmd("NEXT", 2).find("directory_closed"), std::string::npos);
}
TEST_F(SdFileConsoleTest, UnlinksOnlyExactPathAndRejectsTraversalOrTruncation) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("0:/HIL a.wxv", {1, 2, 3});
    fs.AddFile("0:/user.wxv", {4});
    for (const auto& path: {std::string("0:/"),
                            std::string("0:/../user.wxv"),
                            std::string("0:/wavex/./user.wxv"),
                            std::string("0://user.wxv"),
                            std::string("1:/user.wxv"),
                            std::string("0:/") + std::string(253, 'x'),
                            std::string("0:/HIL a.wxv\0extra", 18)}) {
        EXPECT_NE(Cmd("UNLINK " + Hex(path)).find("ERR"), std::string::npos) << path;
    }
    ASSERT_NE(fs.GetFile("0:/HIL a.wxv"), nullptr);
    EXPECT_NE(Cmd("UNLINK " + Hex("0:/HIL a.wxv")).find("result=0"), std::string::npos);
    EXPECT_EQ(fs.GetFile("0:/HIL a.wxv"), nullptr);
    EXPECT_NE(fs.GetFile("0:/user.wxv"), nullptr);
}
TEST_F(SdFileConsoleTest, CreatesOnlyANewBoundedZeroFile) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("0:/user.wav", {9});
    EXPECT_NE(Cmd("CREATE " + Hex("0:/HIL a-0123abcd.tmp") + " 600").find("result=0"),
              std::string::npos);
    const auto* made = fs.GetFile("0:/HIL a-0123abcd.tmp");
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(made->size(), 600u);
    EXPECT_EQ(Cmd("CREATE " + Hex("0:/user.wav") + " 4").find("result=0"), std::string::npos);
    EXPECT_EQ(fs.GetFile("0:/user.wav")->size(), 1u);  // never overwritten
    for (const auto& args: {"CREATE " + Hex("0:/b.tmp") + " 4097",
                            "CREATE " + Hex("0:/") + " 1",
                            "CREATE " + Hex("0:/../b.tmp") + " 1",
                            "CREATE " + Hex("0:/b.tmp"),
                            "CREATE " + Hex("0:/b.tmp") + " 1 x"})
        EXPECT_NE(Cmd(args).find("ERR"), std::string::npos) << args;
    EXPECT_EQ(fs.GetFile("0:/b.tmp"), nullptr);
}
}  // namespace
