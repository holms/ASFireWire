// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ASFireWire Project
//
// FF800 matrix mixer as device controls: register addresses, gain conversion,
// the default state, single-gain writes and the size of the published document.
// Addresses are worked out by hand from FFADO set_hardware_mixergain and ALSA
// former/ff800.rs, not produced by the code under test.

#include "Audio/Protocols/RME/FirefaceControlModel.hpp"
#include "Audio/Protocols/RME/FirefaceMixerModel.hpp"
#include "Audio/Controls/CoreAudioProjection.hpp"
#include "Audio/Model/Topology/Validate.hpp"
#include "UserClient/WireFormats/ControlSnapshotDocument.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>

namespace {

using namespace ASFW::Audio::RME;
namespace AM = ASFW::AudioModel;
namespace M = FirefaceMixer;

ASFW::Audio::Controls::ControlSnapshot WithMixer(const FirefaceMixerState& mixer) {
    auto snapshot = BuildFirefaceControls(FirefaceSettings{}, 1, 0);
    AppendFirefaceMixer(snapshot, mixer);
    return snapshot;
}

TEST(FirefaceMixerModelTests, SendAndOutputAddressesFollowTheMixerRamLayout) {
    EXPECT_EQ(FirefaceSendAddress(0, 0), 0x80080000ULL);
    EXPECT_EQ(FirefaceSendAddress(0, 27), 0x8008006cULL);
    EXPECT_EQ(FirefaceSendAddress(0, 28), 0x80080080ULL);   // playback 1 to output 1
    EXPECT_EQ(FirefaceSendAddress(1, 0), 0x80080100ULL);
    EXPECT_EQ(FirefaceSendAddress(27, 55), 0x80081becULL);  // last playback to last output
    const auto writes = FirefaceMixerSyncWrites(FirefaceMixerState::Default());
    ASSERT_EQ(writes.size(), 57U);
    EXPECT_EQ(writes[1].address, 0x80080080ULL);
    EXPECT_EQ(writes.back().address, 0x80081f80ULL);
    for (const auto& write : writes) EXPECT_EQ(write.words.size(), 28U);
}

TEST(FirefaceMixerModelTests, DefaultRoutesEachPlaybackToItsOwnOutputAtUnity) {
    const auto state = FirefaceMixerState::Default();
    for (uint32_t d = 0; d < M::kChannels; ++d) {
        EXPECT_EQ(state.outputs[d], 0x8000U);
        for (uint32_t s = 0; s < M::kSources; ++s)
            EXPECT_EQ(state.sends[d][s], s == M::kChannels + d ? 0x8000U : 0U) << d << ' ' << s;
    }
}

TEST(FirefaceMixerModelTests, GainConversionMatchesTwentyLog10OfGainOver32768) {
    EXPECT_EQ(FirefaceDbToGain(0.0), 0x8000U);
    EXPECT_EQ(FirefaceDbToGain(-6.0), 16423U);    // 32768 * 10^(-6/20) = 16422.9
    EXPECT_EQ(FirefaceDbToGain(-90.0), 0U);       // the bottom of the range is mute
    EXPECT_LE(FirefaceDbToGain(6.02), 0x10000U);
    EXPECT_DOUBLE_EQ(FirefaceGainToDb(0x8000), 0.0);
    EXPECT_DOUBLE_EQ(FirefaceGainToDb(0), -90.0);
    EXPECT_DOUBLE_EQ(FirefaceGainToDb(1), -90.0);       // -90.3 dB, clamped into the range
    EXPECT_DOUBLE_EQ(FirefaceGainToDb(0x10000), 6.02);  // +6.0206 dB, clamped
    EXPECT_NEAR(FirefaceGainToDb(FirefaceDbToGain(-20.0)), -20.0, 0.01);
}

TEST(FirefaceMixerModelTests, WriteChangesOneGainAndSendsOneQuadlet) {
    const auto send = ApplyFirefaceMixerParameter(FirefaceMixerState::Default(),
        AM::ParameterId{M::Send + 2 * 64 + 30}, -6.0);  // playback 3 to output 3
    ASSERT_TRUE(send);
    EXPECT_EQ(send->first.sends[2][30], 16423U);
    EXPECT_EQ(send->second.address, 0x80080288ULL);
    EXPECT_EQ(send->second.words, std::vector<uint32_t>{16423U});
    const auto volume = ApplyFirefaceMixerParameter(FirefaceMixerState::Default(), AM::ParameterId{M::Output + 9}, -90.0);
    ASSERT_TRUE(volume);
    EXPECT_EQ(volume->first.outputs[9], 0U);
    EXPECT_EQ(volume->second.address, 0x80081fa4ULL);
}

TEST(FirefaceMixerModelTests, RefusesWrongKindsRangesAndUnknownIds) {
    const auto refused = [](uint32_t id, AM::ParameterValue value) {
        const auto next = ApplyFirefaceMixerParameter(FirefaceMixerState::Default(), AM::ParameterId{id}, value);
        return next ? kIOReturnSuccess : next.error();
    };
    EXPECT_EQ(refused(M::Send, true), kIOReturnBadArgument);
    EXPECT_EQ(refused(M::Send, 7.0), kIOReturnBadArgument);
    EXPECT_EQ(refused(M::Send, -91.0), kIOReturnBadArgument);
    EXPECT_EQ(refused(M::Send + 56, 0.0), kIOReturnUnsupported);  // sources stop at 55
    EXPECT_FALSE(IsFirefaceMixerParameter(AM::ParameterId{M::Send + 28 * 64}));
    EXPECT_FALSE(IsFirefaceMixerParameter(AM::ParameterId{M::Output + 28}));
}

TEST(FirefaceMixerModelTests, SnapshotIsValidAndOnlyPhantomReachesCoreAudio) {
    const auto snapshot = WithMixer(FirefaceMixerState::Default());
    ASSERT_TRUE(AM::validate(snapshot.topology));
    ASSERT_TRUE(AM::validateState(snapshot.topology, snapshot.state));
    EXPECT_EQ(snapshot.topology.parameters.size(), 18U + 28U * 56U + 28U);
    EXPECT_EQ(snapshot.state.parameters.at(AM::ParameterId{M::Send + 0 * 64 + 28}).value, AM::ParameterValue{0.0});
    EXPECT_EQ(snapshot.state.parameters.at(AM::ParameterId{M::Send + 0 * 64 + 0}).value, AM::ParameterValue{-90.0});
    const auto mixers = std::ranges::count_if(snapshot.topology.nodes, [](const auto& node) {
        return std::holds_alternative<AM::MixerNode>(node.body);
    });
    EXPECT_EQ(mixers, 14);
    EXPECT_EQ(ASFW::Audio::Controls::ProjectCoreAudioControls(snapshot.topology, snapshot.state).size(), 4U);
}

// Every mixer input is fed by its source endpoint: analog 1-10 by the
// "Analog Input N" nodes, digital inputs by node 42, playback by the host (43).
TEST(FirefaceMixerModelTests, EachSourceIsLinkedFromItsEndpoint) {
    const auto snapshot = WithMixer(FirefaceMixerState::Default());
    const auto& t = snapshot.topology;
    const auto owner = [&](AM::PortId id) {
        return std::ranges::find_if(t.ports, [&](const auto& p) { return p.id == id; })->owner.value;
    };
    const auto& mix = std::get<AM::MixerNode>(std::ranges::find_if(t.nodes, [](const auto& n) {
        return n.id.value == 105; })->body);
    for (uint32_t source = 0; source < M::kSources; ++source) {
        const auto link = std::ranges::find_if(t.fixedLinks, [&](const auto& l) { return l.destination == mix.inputs[source]; });
        ASSERT_NE(link, t.fixedLinks.end()) << source;
        const uint32_t expected = source < 10 ? 11 + source : (source < M::kChannels ? 42 : 43);
        EXPECT_EQ(owner(link->source), expected) << source;
    }
}

// The app assembles the document from 4 KiB pages and refuses one over 1 MiB
// (ASFW/Models/AvcDiscoveryDocument.swift maxBytes).
TEST(FirefaceMixerModelTests, PublishedDocumentFitsTheAppLimit) {
    const auto snapshot = WithMixer(FirefaceMixerState::Default());
    const auto document = ASFW::UserClient::Wire::BuildControlSnapshotDocument(
        0x000a3500efafcd8aULL, snapshot.family, snapshot.topology, snapshot.state, snapshot.sequence);
    std::printf("[FirefaceMixer] control document %zu bytes\n", document.size());
    if (const char* path = std::getenv("ASFW_DUMP_FF800_CONTROLS")) {
        if (FILE* out = std::fopen(path, "w")) { std::fputs(document.c_str(), out); std::fclose(out); }
    }
    EXPECT_LT(document.size(), 1024U * 1024U);
}

} // namespace
