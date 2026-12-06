// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ASFireWire Project
//
// FF800 settings as device controls: snapshot, writes, refusals and CoreAudio
// placement. Expected register bits are the hand-derived ones of
// FirefaceSettingsTests, not produced by the code under test.

#include "Audio/Protocols/RME/FirefaceControlModel.hpp"
#include "Audio/Controls/CoreAudioProjection.hpp"
#include "Audio/Model/Topology/Validate.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

using namespace ASFW::Audio::RME;
namespace AM = ASFW::AudioModel;
namespace C = FirefaceControl;

FirefaceSettings Base() {
    FirefaceSettings s{};
    s.clockMaster = true;
    s.syncReference = SyncReference::kWordClock;
    s.inputLevel = InputLevel::kLowGain;
    s.outputLevel = OutputLevel::kHighGain;
    s.ff800Input1 = JackSelect::kFront;
    s.ff800Input7 = JackSelect::kFront;
    s.ff800Input8 = JackSelect::kRear;
    return s;
}

const AM::ParameterValue& Value(const ASFW::Audio::Controls::ControlSnapshot& snapshot, uint32_t id) {
    return snapshot.state.parameters.at(AM::ParameterId{id}).value;
}

FirefaceSettings Apply(const FirefaceSettings& s, uint32_t id, AM::ParameterValue value) {
    const auto next = ApplyFirefaceParameter(s, AM::ParameterId{id}, value);
    EXPECT_TRUE(next.has_value()) << std::hex << id;
    return next.value_or(s);
}

TEST(FirefaceControlModelTests, SnapshotIsValidAndShowsTheSettings) {
    auto s = Base();
    s.phantom = {true, false, false, true};
    s.spdifOutputOptical = true;
    const auto snapshot = BuildFirefaceControls(s, 7, 3);
    EXPECT_EQ(snapshot.family, "rme");
    EXPECT_EQ(snapshot.topology.revision, 7U);
    EXPECT_EQ(snapshot.sequence, 3U);
    ASSERT_TRUE(AM::validate(snapshot.topology));
    ASSERT_TRUE(AM::validateState(snapshot.topology, snapshot.state));
    EXPECT_EQ(snapshot.topology.parameters.size(), 18U);
    EXPECT_EQ(Value(snapshot, C::Phantom + 0), AM::ParameterValue{true});
    EXPECT_EQ(Value(snapshot, C::Phantom + 1), AM::ParameterValue{false});
    EXPECT_EQ(Value(snapshot, C::Phantom + 3), AM::ParameterValue{true});
    EXPECT_EQ(Value(snapshot, C::Input8Jack), AM::ParameterValue{int64_t{0}});
    EXPECT_EQ(Value(snapshot, C::SpdifOutput), AM::ParameterValue{int64_t{1}});
    EXPECT_EQ(Value(snapshot, C::Limiter), AM::ParameterValue{true});
}

TEST(FirefaceControlModelTests, LimiterAppliesOnlyToTheFrontInstrumentJackAlone) {
    auto s = Base();
    EXPECT_TRUE(BuildFirefaceControls(s, 1, 0).state.parameters.at(AM::ParameterId{C::Limiter}).applicable);
    s.ff800Input1 = JackSelect::kFrontAndRear;
    EXPECT_FALSE(BuildFirefaceControls(s, 1, 0).state.parameters.at(AM::ParameterId{C::Limiter}).applicable);
}

TEST(FirefaceControlModelTests, OnlyPhantomPowerReachesCoreAudioOnCaptureChannels7To10) {
    const auto snapshot = BuildFirefaceControls(Base(), 1, 0);
    const auto controls = ASFW::Audio::Controls::ProjectCoreAudioControls(snapshot.topology, snapshot.state);
    ASSERT_EQ(controls.size(), 4U);
    for (uint32_t i = 0; i < 4; ++i) {
        const auto found = std::ranges::find(controls, AM::ParameterId{C::Phantom + i},
                                             &ASFW::Audio::Controls::CoreAudioControl::parameter);
        ASSERT_NE(found, controls.end()) << i;
        EXPECT_EQ(found->scope, static_cast<uint32_t>('inpt'));
        EXPECT_EQ(found->element, 7U + i);
    }
}

TEST(FirefaceControlModelTests, PhantomWritesSetTheirInputBits) {
    const uint32_t base = EncodeMasterConfig(FirefaceModel::kFF800, Base())[0];
    const uint32_t bits[] = {0x001U, 0x080U, 0x002U, 0x100U};  // inputs 7, 8, 9, 10
    for (uint32_t i = 0; i < 4; ++i) {
        const auto next = Apply(Base(), C::Phantom + i, true);
        EXPECT_EQ(EncodeMasterConfig(FirefaceModel::kFF800, next)[0], base | bits[i]) << i;
    }
}

TEST(FirefaceControlModelTests, LevelWritesChangeBothFpgaAndCpldBits) {
    const auto plus4 = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::InputLevel, int64_t{1}));
    EXPECT_EQ(plus4[0] & 0x38U, 0x10U);
    EXPECT_EQ(plus4[1] & 0x3U, 0x2U);
    const auto minus10 = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::OutputLevel, int64_t{2}));
    EXPECT_EQ(minus10[0] & 0x1c00U, 0x1000U);
    EXPECT_EQ(minus10[1] & 0x18U, 0x08U);
}

TEST(FirefaceControlModelTests, JackAndInstrumentWrites) {
    const auto rear7 = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::Input7Jack, int64_t{0}));
    EXPECT_EQ(rear7[1] & 0x60U, 0x40U);
    const auto both8 = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::Input8Jack, int64_t{2}));
    EXPECT_EQ(both8[1] & 0x180U, 0x180U);
    const auto drive = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::Drive, true));
    EXPECT_EQ(drive[0] & 0x200U, 0x200U);
    EXPECT_EQ(drive[1] & 0x200U, 0U);
    const auto emulation = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::SpeakerEmulation, true));
    EXPECT_EQ(emulation[0] & 0x4U, 0x4U);
    EXPECT_EQ(emulation[1] & 0xc00U, 0x400U);
    const auto limiterOff = EncodeMasterConfig(FirefaceModel::kFF800, Apply(Base(), C::Limiter, false));
    EXPECT_EQ(limiterOff[2] & 0x10000U, 0x10000U);
}

TEST(FirefaceControlModelTests, SpdifAndWordClockWrites) {
    auto s = Apply(Base(), C::SpdifInput, int64_t{1});
    s = Apply(s, C::SpdifOutput, int64_t{1});
    s = Apply(s, C::SpdifProfessional, true);
    s = Apply(s, C::SpdifEmphasis, true);
    s = Apply(s, C::SpdifNonAudio, true);
    s = Apply(s, C::WordClockSingleSpeed, true);
    EXPECT_EQ(EncodeMasterConfig(FirefaceModel::kFF800, s)[2] & 0x23e0U, 0x23e0U);
}

TEST(FirefaceControlModelTests, ConfigurationIsAlwaysClockMaster) {
    auto s = Base();
    s.clockMaster = false;
    EXPECT_EQ(EncodeMasterConfig(FirefaceModel::kFF800, s)[2] & 0x1U, 0x1U);
    s.clockMaster = true;
    EXPECT_EQ(EncodeMasterConfig(FirefaceModel::kFF800, s), EncodeConfig(FirefaceModel::kFF800, s));
}

TEST(FirefaceControlModelTests, RefusesWrongKindsRangesAndUnknownIds) {
    const auto refused = [](uint32_t id, AM::ParameterValue value) {
        const auto next = ApplyFirefaceParameter(Base(), AM::ParameterId{id}, value);
        return next ? kIOReturnSuccess : next.error();
    };
    EXPECT_EQ(refused(C::Phantom, int64_t{1}), kIOReturnBadArgument);
    EXPECT_EQ(refused(C::InputLevel, true), kIOReturnBadArgument);
    EXPECT_EQ(refused(C::InputLevel, int64_t{3}), kIOReturnBadArgument);
    EXPECT_EQ(refused(C::Input1Jack, int64_t{-1}), kIOReturnBadArgument);
    EXPECT_EQ(refused(C::SpdifOutput, int64_t{2}), kIOReturnBadArgument);
    EXPECT_EQ(refused(C::Phantom + 4, true), kIOReturnUnsupported);
    EXPECT_EQ(refused(0x12345678, true), kIOReturnUnsupported);
}

} // namespace
