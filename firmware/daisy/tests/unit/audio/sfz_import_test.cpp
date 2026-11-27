#include "audio/sfz_import.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdio>

using namespace WaveX::AudioEngine;
using namespace WaveX::AudioEngine::Sfz;

namespace {

bool Feed(Parser& parser, std::initializer_list<const char*> lines) {
    uint32_t line_number = 1;
    for (const char* line: lines) {
        if (!parser.FeedLine(line, line_number++)) {
            return false;
        }
    }
    return parser.Finish();
}

MappedVoice ParseAndMap(std::initializer_list<const char*> lines,
                        const char* path = "0:/wavex/sfz/test/test.sfz") {
    Parser parser;
    parser.Reset();
    EXPECT_TRUE(Feed(parser, lines));
    MappedVoice mapped;
    Status status;
    EXPECT_TRUE(MapDocument(parser.GetDocument(), path, mapped, status));
    return mapped;
}

}  // namespace

// ParseFloat is a hand-rolled decimal parser rather than strtof (which links
// ~8 KB and malloc on the target). Every shape an opcode value takes must
// parse, and everything strtof would have tolerated that an opcode never
// carries (hex floats, inf/nan, trailing junk) must be rejected.
TEST(SfzParserTest, ParseFloatHandlesOpcodeShapesAndRejectsTheRest) {
    float v = 0.0f;
    struct Case {
        const char* text;
        float expected;
    };
    const Case ok[] = {
        {"0", 0.0f},
        {"12", 12.0f},
        {"-25", -25.0f},
        {"+7", 7.0f},
        {"0.25", 0.25f},
        {"-6.0206", -6.0206f},
        {".5", 0.5f},
        {"5.", 5.0f},
        {"1e3", 1000.0f},
        {"2.5E-2", 0.025f},
        {"-1.5e+1", -15.0f},
        {"100000", 100000.0f},
        {" 3.5 ", 3.5f},
        {"0.000123456", 0.000123456f},
        {"123456789012", 123456789012.0f},  // more than 9 significant digits
        {"0.1234567890123", 0.1234567890123f},
    };
    for (const Case& c: ok) {
        ASSERT_TRUE(Sfz::detail::ParseFloat(c.text, v)) << c.text;
        EXPECT_NEAR(v, c.expected, std::fabs(c.expected) * 2e-7f + 1e-9f) << c.text;
    }
    for (const char* bad: {"",
                           " ",
                           "-",
                           ".",
                           "e5",
                           "1e",
                           "1e+",
                           "1.2.3",
                           "abc",
                           "12x",
                           "0x10",
                           "inf",
                           "nan",
                           "1e99"}) {
        EXPECT_FALSE(Sfz::detail::ParseFloat(bad, v)) << "'" << bad << "'";
    }
}

TEST(SfzParserTest, ParsesBasicRegionAndSkipsUnknownOpcodes) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<region> lokey=48 hikey=72 lovel=10 hivel=100 mystery=ignored // c",
                      "sample=Middle C.wav"}));

    const Document& document = parser.GetDocument();
    ASSERT_EQ(document.total_regions, 1);
    ASSERT_EQ(document.stored_regions, 1);
    EXPECT_EQ(document.unknown_opcodes, 1);
    EXPECT_EQ(document.regions[0].lokey.value, 48);
    EXPECT_EQ(document.regions[0].hikey.value, 72);
    EXPECT_STREQ(document.regions[0].sample, "Middle C.wav");
}

// A sample= path may contain spaces and still be followed by opcodes on the
// same line - the shape the bench card's wavetable and vocal packs use
// ("sample=saw mini.wav oscillator=on", "sample=Ahh 2 - 006c.wav key=f4").
// The value ends before the next "<space>identifier=" token, or at a
// header. Until 2026-09-05 it ran to the end of the line and every such
// pack probed as "missing".
TEST(SfzParserTest, SampleValueEndsAtTheNextOpcodeNotTheLine) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<region> sample=saw mini.wav oscillator=on oscillator_phase=-1",
                      "<region> sample=Ahh 2 - 006c.wav key=f4 offset=2684",
                      "<region> lokey=36 sample=one two three.wav",
                      "<region> sample=x.wav<region> sample=y=z.wav"}));

    const Document& document = parser.GetDocument();
    ASSERT_EQ(document.stored_regions, 5);
    EXPECT_STREQ(document.regions[0].sample, "saw mini.wav");
    EXPECT_STREQ(document.regions[1].sample, "Ahh 2 - 006c.wav");
    EXPECT_EQ(document.regions[1].key.value, 65) << "key=f4 applied after the path";
    EXPECT_EQ(document.regions[1].offset.value, 2684u);
    EXPECT_STREQ(document.regions[2].sample, "one two three.wav");
    EXPECT_EQ(document.regions[2].lokey.value, 36);
    EXPECT_STREQ(document.regions[3].sample, "x.wav") << "a header ends the path";
    EXPECT_STREQ(document.regions[4].sample, "y=z.wav")
        << "an '=' with no space before it is part of the path";
    EXPECT_EQ(document.unknown_opcodes, 2) << "oscillator=on, oscillator_phase=-1";
}

TEST(SfzParserTest, CascadesGlobalAndGroupDefaultsIntoRegions) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<control> default_path=Samples/",
                      "<global> ampeg_release=0.25 cutoff=12000",
                      "<group> lovel=1 hivel=63",
                      "<region> key=c4 sample=soft.wav",
                      "<region> key=d4 sample=soft-d.wav",
                      "<group> lovel=64 hivel=127",
                      "<region> key=c4 sample=hard.wav"}));

    const Document& document = parser.GetDocument();
    ASSERT_EQ(document.stored_regions, 3);
    EXPECT_FLOAT_EQ(document.regions[0].release.value, 0.25f);
    EXPECT_FLOAT_EQ(document.regions[2].cutoff.value, 12000.0f);
    EXPECT_EQ(document.regions[0].lovel.value, 1);
    EXPECT_EQ(document.regions[1].hivel.value, 63);
    EXPECT_EQ(document.regions[2].lovel.value, 64);
    EXPECT_STREQ(document.regions[2].default_path, "Samples/");
}

TEST(SfzParserTest, ExpandsCommonDefineMacros) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"#define $LOW 36",
                      "#define $HIGH 72",
                      "<region> lokey=$LOW hikey=$HIGH",
                      "sample=piano.wav"}));
    ASSERT_EQ(parser.GetDocument().stored_regions, 1);
    EXPECT_EQ(parser.GetDocument().regions[0].lokey.value, 36);
    EXPECT_EQ(parser.GetDocument().regions[0].hikey.value, 72);
}

TEST(SfzParserTest, ExpandsMacrosEmbeddedInSamplePaths) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"#define $DIR Samples/Piano",
                      "#define $NAME Middle C",
                      "<region> sample=$DIR/$NAME.wav"}));
    ASSERT_EQ(parser.GetDocument().stored_regions, 1);
    EXPECT_STREQ(parser.GetDocument().regions[0].sample, "Samples/Piano/Middle C.wav");
}

TEST(SfzParserTest, IgnoredHeadersDoNotLeakThePreviousGroupDefaults) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<group> lovel=64",
                      "<region> sample=group.wav",
                      "<master>",
                      "<region> sample=global.wav"}));
    ASSERT_EQ(parser.GetDocument().stored_regions, 2);
    EXPECT_TRUE(parser.GetDocument().regions[0].lovel.present);
    EXPECT_FALSE(parser.GetDocument().regions[1].lovel.present);
}

TEST(SfzParserTest, MasterSitsBetweenGlobalAndGroup) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<global> volume=-3",
                      "<master> lovel=10",
                      "<group> hivel=90",
                      "<region> sample=a.wav",
                      "<region> sample=b.wav",
                      "<master> pan=20",
                      "<region> sample=c.wav"}));
    const auto& doc = parser.GetDocument();
    ASSERT_EQ(doc.stored_regions, 3);
    EXPECT_TRUE(doc.regions[0].volume_db.present);
    EXPECT_EQ(doc.regions[0].lovel.value, 10);
    EXPECT_EQ(doc.regions[1].hivel.value, 90);
    EXPECT_TRUE(doc.regions[2].pan.present);        // the new master
    EXPECT_TRUE(doc.regions[2].volume_db.present);  // and the global above it
    EXPECT_FALSE(doc.regions[2].lovel.present);     // not the old master
    EXPECT_FALSE(doc.regions[2].hivel.present);     // nor its group
}

TEST(SfzParserTest, OtherHeadersDoNotEndTheGroup) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<group> lovel=64",
                      "<curve> curve_index=7 v000=0",
                      "<region> sample=a.wav",
                      "<effect> type=reverb",
                      "<region> sample=b.wav"}));
    const auto& doc = parser.GetDocument();
    ASSERT_EQ(doc.stored_regions, 2);
    EXPECT_EQ(doc.regions[0].lovel.value, 64);
    EXPECT_EQ(doc.regions[1].lovel.value, 64);
}

TEST(SfzParserTest, BlockCommentsSpanLines) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<region> sample=a.wav /* lovel=99",
                      "<region> sample=ghost.wav",
                      "still comment */ hivel=80",
                      "<region>/**/sample=b.wav // lovel=5"}));
    const auto& doc = parser.GetDocument();
    ASSERT_EQ(doc.stored_regions, 2);
    EXPECT_STREQ(doc.regions[0].sample, "a.wav");
    EXPECT_FALSE(doc.regions[0].lovel.present);
    EXPECT_EQ(doc.regions[0].hivel.value, 80);
    EXPECT_STREQ(doc.regions[1].sample, "b.wav");
    EXPECT_FALSE(doc.regions[1].lovel.present);
}

// #include hands the path (macros expanded) to the caller, once, and the
// parse carries on; a malformed directive still fails the import.
TEST(SfzParserTest, IncludeHandsItsPathToTheCaller) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(parser.FeedLine("#define $DIR inc", 1));
    ASSERT_TRUE(parser.FeedLine("#include \"$DIR/regions.sfz\" // the regions", 2));
    const char* include = parser.TakeInclude();
    ASSERT_NE(include, nullptr);
    EXPECT_STREQ(include, "inc/regions.sfz");
    EXPECT_EQ(parser.TakeInclude(), nullptr);
    ASSERT_TRUE(parser.FeedLine("<region> sample=a.wav", 3));
    EXPECT_EQ(parser.TakeInclude(), nullptr);

    for (const char* bad:
         {"#include regions.sfz", "#include \"\"", "#include \"a.sfz", "#include \"a.sfz\" x"}) {
        Parser p;
        p.Reset();
        EXPECT_FALSE(p.FeedLine(bad, 4)) << bad;
        EXPECT_EQ(p.GetStatus().error, Error::InvalidValue) << bad;
    }
}

TEST(SfzParserTest, KeyMinusOneRegionsAreSkipped) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<region> key=-1 sample=cc.wav",
                      "<region> lokey=40 hikey=-1 sample=cc2.wav",
                      "<region> key=60 sample=a.wav"}));
    EXPECT_EQ(parser.GetDocument().stored_regions, 1);
    EXPECT_EQ(parser.GetStatus().skipped_regions, 2);
}

// The mapper keeps its derived root as the fallback and flags the zone; the
// loader replaces the root with the WAV's smpl note when the file has one.
TEST(SfzParserTest, SampleKeycenterFallsBackToTheMappedRoot) {
    MappedVoice mapped = ParseAndMap({"<group> pitch_keycenter=sample",
                                      "<region> key=62 sample=a.wav",
                                      "<region> lokey=40 hikey=50 sample=b.wav",
                                      "<region> key=70 pitch_keycenter=72 sample=c.wav"});
    EXPECT_EQ(mapped.voice.osc.zones[0].root_note, 62);
    EXPECT_EQ(mapped.voice.osc.zones[1].root_note, 40);
    EXPECT_EQ(mapped.voice.osc.zones[2].root_note, 72);
    EXPECT_TRUE(mapped.root_from_sample[0]);
    EXPECT_TRUE(mapped.root_from_sample[1]);
    EXPECT_FALSE(mapped.root_from_sample[2]) << "a numeric keycenter overrides the group's";
}

TEST(SfzParserTest, SamplePathSkipsLeadingSpace) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser, {"<region> sample=   a b.wav key=60"}));
    EXPECT_STREQ(parser.GetDocument().regions[0].sample, "a b.wav");
}

TEST(SfzParserTest, RegionCountSaturatesInsteadOfWrapping) {
    Parser parser;
    parser.Reset();
    for (uint32_t i = 0; i < 65536u + 5u; ++i)
        ASSERT_TRUE(parser.FeedLine("<region> sample=x.wav", i + 1));
    EXPECT_FALSE(parser.Finish());
    EXPECT_EQ(parser.GetStatus().error, Error::TooManyRegions);
    EXPECT_EQ(parser.GetStatus().region_count, 65535);
}

TEST(SfzParserTest, RejectsInvalidRecognizedValues) {
    Parser parser;
    parser.Reset();
    EXPECT_FALSE(parser.FeedLine("<region> lovel=not-a-number sample=x.wav", 7));
    EXPECT_EQ(parser.GetStatus().error, Error::InvalidValue);
    EXPECT_EQ(parser.GetStatus().line, 7u);
}

TEST(SfzParserTest, RejectsMoreThanThirtyTwoRegionsWithExactCount) {
    Parser parser;
    parser.Reset();
    char line[64];
    for (int i = 0; i < 33; ++i) {
        std::snprintf(line, sizeof(line), "<region> key=%d sample=x.wav", i);
        ASSERT_TRUE(parser.FeedLine(line, static_cast<uint32_t>(i + 1)));
    }
    EXPECT_FALSE(parser.Finish());
    EXPECT_EQ(parser.GetStatus().error, Error::TooManyRegions);
    EXPECT_EQ(parser.GetStatus().region_count, 33);
}

TEST(SfzMapperTest, NoteNamesUseSfzC4EqualsMidi60Convention) {
    int32_t note = 0;
    EXPECT_TRUE(WaveX::AudioEngine::Sfz::detail::ParseKey("c4", note));
    EXPECT_EQ(note, 60);
    EXPECT_TRUE(WaveX::AudioEngine::Sfz::detail::ParseKey("c#4", note));
    EXPECT_EQ(note, 61);
    EXPECT_TRUE(WaveX::AudioEngine::Sfz::detail::ParseKey("db4", note));
    EXPECT_EQ(note, 61);
    EXPECT_TRUE(WaveX::AudioEngine::Sfz::detail::ParseKey("b3", note));
    EXPECT_EQ(note, 59);
    EXPECT_TRUE(WaveX::AudioEngine::Sfz::detail::ParseKey("127", note));
    EXPECT_EQ(note, 127);
    EXPECT_FALSE(WaveX::AudioEngine::Sfz::detail::ParseKey("c2147483647", note));
}

TEST(SfzMapperTest, MapsSupportedOpcodesAndUnitConversions) {
    const MappedVoice mapped =
        ParseAndMap({"<region> key=c4 lovel=20 hivel=110 pitch_keycenter=f3 transpose=12 tune=-25",
                     "volume=-6.0206 pan=-100 offset=12 end=1000 loop_start=100 loop_end=900",
                     "loop_mode=loop_sustain group=3 off_by=3 cutoff=8000 ampeg_attack=0.01",
                     "ampeg_decay=0.2 ampeg_sustain=75 ampeg_release=0.4 sample=tone.wav"});

    ASSERT_EQ(mapped.zone_count, 1);
    // The mapper numbers samples within the document (1..N); the loader
    // rewrites them to Pool ids at Commit. origin tells the UI it is an import.
    EXPECT_EQ(mapped.voice.origin, VoiceOrigin::SfzImport);
    const Zone& zone = mapped.voice.osc.zones[0];
    EXPECT_EQ(zone.key_lo, 60);
    EXPECT_EQ(zone.key_hi, 60);
    EXPECT_EQ(zone.vel_lo, 20);
    EXPECT_EQ(zone.vel_hi, 110);
    EXPECT_EQ(zone.root_note, 53);  // f3
    EXPECT_EQ(zone.coarse_tune, 12);
    EXPECT_EQ(zone.fine_tune, -25);
    EXPECT_NEAR(zone.gain, 0.5f, 1e-4f);
    EXPECT_FLOAT_EQ(zone.pan, 0.0f);
    EXPECT_EQ(zone.start_frame, 12u);
    EXPECT_EQ(zone.end_frame, 1000u);
    EXPECT_EQ(zone.loop_start, 100u);
    EXPECT_EQ(zone.loop_end, 900u);
    EXPECT_EQ(zone.loop_mode, ZONE_LOOP_FORWARD);
    // group=3/off_by=3: the only off_by number, renumbered to choke group 1.
    EXPECT_EQ(zone.choke_group, 1);
    EXPECT_EQ(zone.choked_by, 1);
    EXPECT_FLOAT_EQ(zone.cutoff_hz, 8000.0f);
    EXPECT_FLOAT_EQ(zone.attack_s, 0.01f);
    EXPECT_FLOAT_EQ(zone.decay_s, 0.2f);
    EXPECT_FLOAT_EQ(zone.sustain, 0.75f);
    EXPECT_FLOAT_EQ(zone.release_s, 0.4f);
    EXPECT_TRUE(zone.in_use);
}

TEST(SfzMapperTest, PreservesZoneDefaultsWhenOpcodesAreMissing) {
    const MappedVoice mapped = ParseAndMap({"<region> sample=plain.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    const Zone& zone = mapped.voice.osc.zones[0];
    EXPECT_EQ(zone.key_lo, 0);
    EXPECT_EQ(zone.key_hi, 127);
    EXPECT_EQ(zone.vel_lo, 1);
    EXPECT_EQ(zone.vel_hi, 127);
    EXPECT_EQ(zone.root_note, 60);
    EXPECT_FLOAT_EQ(zone.gain, 1.0f);
    EXPECT_FLOAT_EQ(zone.cutoff_hz, 20000.0f);
}

TEST(SfzMapperTest, KeySetsRangeAndRootWhenPitchCenterIsAbsent) {
    const MappedVoice mapped = ParseAndMap({"<region> key=g4 sample=g.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    EXPECT_EQ(mapped.voice.osc.zones[0].key_lo, 67);
    EXPECT_EQ(mapped.voice.osc.zones[0].key_hi, 67);
    EXPECT_EQ(mapped.voice.osc.zones[0].root_note, 67);
}

TEST(SfzMapperTest, EndMinusOneDisablesRegion) {
    const MappedVoice mapped =
        ParseAndMap({"<region> end=-1 sample=disabled.wav", "<region> sample=enabled.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    EXPECT_STREQ(mapped.sample_paths[0], "0:/wavex/sfz/test/enabled.wav");
}

TEST(SfzMapperTest, ResolvesDefaultPathAndNormalizesBackslashes) {
    const MappedVoice mapped =
        ParseAndMap({"<control> default_path=Samples\\Piano", "<region> sample=Middle C.wav"},
                    "0:/wavex/sfz/grand/grand.sfz");
    ASSERT_EQ(mapped.zone_count, 1);
    EXPECT_STREQ(mapped.sample_paths[0], "0:/wavex/sfz/grand/Samples/Piano/Middle C.wav");
}

TEST(SfzMapperTest, RejectsInvertedRangesAfterClamping) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser, {"<region> lokey=90 hikey=20 sample=bad.wav"}));
    MappedVoice mapped;
    Status status;
    EXPECT_FALSE(MapDocument(parser.GetDocument(), "0:/bad.sfz", mapped, status));
    EXPECT_EQ(status.error, Error::InvalidRange);
}

TEST(SfzMapperTest, ClampsExtremeGainAndEnvelopeValuesToFiniteBounds) {
    const MappedVoice mapped = ParseAndMap(
        {"<region> volume=100000 ampeg_attack=100000 ampeg_decay=-2 ampeg_release=100000 "
         "sample=safe.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    const Zone& zone = mapped.voice.osc.zones[0];
    EXPECT_TRUE(std::isfinite(zone.gain));
    EXPECT_NEAR(zone.gain, std::pow(10.0f, 24.0f / 20.0f), 1e-4f);
    EXPECT_FLOAT_EQ(zone.attack_s, 60.0f);
    EXPECT_FLOAT_EQ(zone.decay_s, 0.0f);
    EXPECT_FLOAT_EQ(zone.release_s, 60.0f);
}

TEST(SfzMapperTest, OneShotSetsZoneFlagWithoutLooping) {
    const MappedVoice mapped = ParseAndMap({"<region> loop_mode=one_shot sample=hit.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    EXPECT_EQ(mapped.voice.osc.zones[0].loop_mode, ZONE_LOOP_INHERIT);
    EXPECT_NE(mapped.voice.osc.zones[0].flags & ZONE_FLAG_ONE_SHOT, 0);
}

TEST(SfzMapperTest, NoLoopIsAnExplicitOffNotInherit) {
    // An explicit no_loop must stay off even if the resolved sample carried
    // its own loop points; only an unset loop_mode inherits them.
    const MappedVoice mapped = ParseAndMap({"<region> loop_mode=no_loop sample=hit.wav"});
    ASSERT_EQ(mapped.zone_count, 1);
    EXPECT_EQ(mapped.voice.osc.zones[0].loop_mode, ZONE_LOOP_OFF);
}

// SFZ off_by is one-way: the open hat (off_by=2) stops when the closed hat
// (group=2) starts, but the open hat starting leaves the closed hat ringing.
// A group no off_by names chokes nothing.
TEST(SfzMapperTest, OffByIsAsymmetricAndGroupAloneChokesNothing) {
    const MappedVoice mapped = ParseAndMap({"<region> key=46 group=1 off_by=200 sample=open.wav",
                                            "<region> key=42 group=200 sample=closed.wav",
                                            "<region> key=36 group=7 sample=kick.wav"});
    ASSERT_EQ(mapped.zone_count, 3);
    const Zone* z = mapped.voice.osc.zones;
    EXPECT_EQ(z[0].choke_group, 0);
    EXPECT_EQ(z[0].choked_by, 1);
    EXPECT_EQ(z[1].choke_group, 1);
    EXPECT_EQ(z[1].choked_by, 0);
    EXPECT_EQ(z[2].choke_group, 0);
    EXPECT_EQ(z[2].choked_by, 0);
}

TEST(SfzMapperTest, MapsRoundRobinAndRandomWindows) {
    const MappedVoice mapped = ParseAndMap({"<group> key=38 seq_length=3",
                                            "<region> seq_position=2 sample=a.wav",
                                            "<region> seq_position=500 sample=b.wav",
                                            "<region> lorand=0.5 hirand=1 sample=c.wav",
                                            "<region> lorand=0 hirand=0.25 sample=d.wav"});
    ASSERT_EQ(mapped.zone_count, 4);
    const Zone* z = mapped.voice.osc.zones;
    EXPECT_EQ(z[0].seq_length, 3);
    EXPECT_EQ(z[0].seq_position, 2);
    EXPECT_EQ(z[1].seq_position, 100);  // clamped
    EXPECT_EQ(z[2].rand_lo, 128);
    EXPECT_EQ(z[2].rand_hi, 255);  // hirand=1 is inclusive
    EXPECT_EQ(z[3].rand_lo, 0);
    EXPECT_EQ(z[3].rand_hi, 64);
    EXPECT_FALSE(z[0].FirstTurn());
    EXPECT_TRUE(z[3].FirstTurn());
}

// Nothing here can play a release trigger or a held keyswitch, so those
// regions are left out (and counted) rather than played on note-on.
TEST(SfzParserTest, SkipsRegionsThatNeedReleaseTriggersOrHeldKeyswitches) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<region> key=60 sample=attack.wav",
                      "<region> key=60 trigger=release sample=release.wav",
                      "<region> key=60 trigger=legato sample=legato.wav",
                      "<region> key=60 sw_down=24 sample=held.wav",
                      "<region> key=60 trigger=attack sample=explicit.wav"}));
    const auto& document = parser.GetDocument();
    EXPECT_EQ(document.total_regions, 2);
    EXPECT_EQ(document.skipped_regions, 3);
    EXPECT_STREQ(document.regions[1].sample, "explicit.wav");
}

TEST(SfzParserTest, PlaysTheDefaultKeyswitchOrElseTheFirst) {
    Parser parser;
    parser.Reset();
    ASSERT_TRUE(Feed(parser,
                     {"<global> sw_default=25",
                      "<region> sw_last=24 sample=sustain.wav",
                      "<region> sw_last=25 sample=staccato.wav",
                      "<region> sample=noise.wav"}));
    EXPECT_EQ(parser.GetDocument().total_regions, 2);
    EXPECT_EQ(parser.GetDocument().skipped_regions, 1);
    EXPECT_STREQ(parser.GetDocument().regions[0].sample, "staccato.wav");

    parser.Reset();
    ASSERT_TRUE(Feed(
        parser,
        {"<region> sw_last=24 sample=sustain.wav", "<region> sw_last=25 sample=staccato.wav"}));
    EXPECT_EQ(parser.GetDocument().total_regions, 1);
    EXPECT_STREQ(parser.GetDocument().regions[0].sample, "sustain.wav");
}

TEST(SfzSamplePlanTest, DeduplicatesPathsAndAssignsStableIds) {
    MappedVoice mapped = ParseAndMap({"<region> key=60 sample=shared.wav",
                                      "<region> key=61 transpose=1 sample=shared.wav",
                                      "<region> key=62 sample=other.wav"});
    SamplePlan plan;
    Status status;
    ASSERT_TRUE(BuildSamplePlan(mapped, plan, status));
    ASSERT_EQ(plan.count, 2);
    EXPECT_EQ(mapped.voice.osc.zones[0].sample_id, 1);
    EXPECT_EQ(mapped.voice.osc.zones[1].sample_id, 1);
    EXPECT_EQ(mapped.voice.osc.zones[2].sample_id, 2);
}

// FAT ignores case: two spellings of one file are one sample.
TEST(SfzSamplePlanTest, DeduplicatesPathsIgnoringCase) {
    MappedVoice mapped =
        ParseAndMap({"<region> key=60 sample=Kick.wav", "<region> key=61 sample=KICK.WAV"});
    SamplePlan plan;
    Status status;
    ASSERT_TRUE(BuildSamplePlan(mapped, plan, status));
    EXPECT_EQ(plan.count, 1);
}

TEST(SfzSamplePlanTest, BudgetGuardReservesRamAndCapsEachSample) {
    const SampleProbe probes[] = {{1024}, {2048}};
    uint32_t total = 0;
    Status status;
    EXPECT_TRUE(ValidateSampleBudget(probes, 2, 16 * 1024, 8 * 1024, 4096, total, status));
    EXPECT_EQ(total, 3072u);

    status = Status{};
    EXPECT_FALSE(ValidateSampleBudget(probes, 2, 10 * 1024, 8 * 1024, 4096, total, status));
    EXPECT_EQ(status.error, Error::BudgetExceeded);

    const SampleProbe oversized[] = {{4097}};
    status = Status{};
    EXPECT_FALSE(ValidateSampleBudget(oversized, 1, 64 * 1024, 0, 4096, total, status));
    EXPECT_EQ(status.error, Error::SampleTooLarge);
}
