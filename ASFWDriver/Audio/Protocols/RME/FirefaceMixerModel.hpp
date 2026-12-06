// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ASFireWire Project
//
// FirefaceMixerModel.hpp - the FF800 matrix mixer and output volumes as device
// controls. Pure: gains become controls and register writes. No bus I/O.
//
// Wire layout. FFADO set_hardware_mixergain (fireface_hw.cpp:999-1060) and ALSA
// snd-firewire-ctl-services former/ff800.rs:12-13,92-93 with former.rs:296-360
// agree:
//   mixer RAM 0x80080000. Destination d (0-27, playback wire order) owns
//   0x100 bytes: physical input s at +4*s, host playback s at +0x80 + 4*s.
//   Output volume of output d at 0x80081f80 + 4*d.
//   Quadlets are little-endian. Gain is linear: 0 mute, 0x8000 0 dB, 0x10000
//   +6.02 dB (FFADO: dB = 20*log10(val/32768); ALSA GAIN_ZERO/GAIN_MAX).
// The RAM cannot be read back, so the driver owns the state: it starts from
// ALSA's default (former_ctls.rs:20-24,115-138: every output at 0 dB, each
// playback channel to its own output at 0 dB, every input muted) and writes
// all of it when the controls are prepared.
//
// Each stereo pair of outputs is one mixer node, like a TotalMix submix: 56
// sources (28 inputs, 28 playback channels), each with a left and right send.
#pragma once

#include "FirefaceChannelNames.hpp"
#include "../../Controls/IControlProvider.hpp"

#include <DriverKit/IOReturn.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <string>
#include <vector>

namespace ASFW::Audio::RME {

namespace FirefaceMixer {
inline constexpr uint32_t kChannels = 28;
inline constexpr uint32_t kSources = 2 * kChannels;  // inputs 0-27, then playback 0-27
inline constexpr uint64_t kMixerRam = 0x80080000ULL;
inline constexpr uint64_t kDestinationBytes = 0x100;
inline constexpr uint64_t kPlaybackOffset = 0x80;
inline constexpr uint64_t kOutputVolumes = 0x80081f80ULL;
inline constexpr uint32_t kUnity = 0x8000;
inline constexpr uint32_t kMaxGain = 0x10000;
inline constexpr double kMinDb = -90.0;
inline constexpr double kMaxDb = 6.02;
// Parameter ids: a send is Send + destination * 64 + source; a volume is Output + channel.
inline constexpr uint32_t Send = 0x52461000;
inline constexpr uint32_t Output = 0x52463000;
} // namespace FirefaceMixer

struct FirefaceMixerState {
    std::array<std::array<uint32_t, FirefaceMixer::kSources>, FirefaceMixer::kChannels> sends{};
    std::array<uint32_t, FirefaceMixer::kChannels> outputs{};

    /// ALSA's default: playback d to output d at 0 dB, every output at 0 dB.
    [[nodiscard]] static FirefaceMixerState Default() noexcept {
        FirefaceMixerState state{};
        for (uint32_t d = 0; d < FirefaceMixer::kChannels; ++d) {
            state.sends[d][FirefaceMixer::kChannels + d] = FirefaceMixer::kUnity;
            state.outputs[d] = FirefaceMixer::kUnity;
        }
        return state;
    }
};

/// One register write: a single gain, or a whole row.
struct FirefaceMixerWrite {
    uint64_t address{};
    std::vector<uint32_t> words;
};

[[nodiscard]] inline uint64_t FirefaceSendAddress(uint32_t destination, uint32_t source) noexcept {
    using namespace FirefaceMixer;
    const bool playback = source >= kChannels;
    return kMixerRam + destination * kDestinationBytes + (playback ? kPlaybackOffset : 0) +
        4ULL * (playback ? source - kChannels : source);
}

[[nodiscard]] inline double FirefaceGainToDb(uint32_t gain) noexcept {
    using namespace FirefaceMixer;
    if (gain == 0) return kMinDb;
    return std::clamp(20.0 * std::log10(static_cast<double>(gain) / kUnity), kMinDb, kMaxDb);
}

/// The minimum of the range means mute; everything else rounds to the nearest step.
[[nodiscard]] inline uint32_t FirefaceDbToGain(double db) noexcept {
    using namespace FirefaceMixer;
    if (!(db > kMinDb)) return 0;
    const double gain = std::round(kUnity * std::pow(10.0, std::min(db, kMaxDb) / 20.0));
    return static_cast<uint32_t>(std::clamp(gain, 1.0, static_cast<double>(kMaxGain)));
}

/// Every row and the output volumes: what the device must hold to match the state.
[[nodiscard]] inline std::vector<FirefaceMixerWrite> FirefaceMixerSyncWrites(const FirefaceMixerState& state) {
    using namespace FirefaceMixer;
    std::vector<FirefaceMixerWrite> writes;
    for (uint32_t d = 0; d < kChannels; ++d) {
        const auto& row = state.sends[d];
        writes.push_back({FirefaceSendAddress(d, 0), {row.begin(), row.begin() + kChannels}});
        writes.push_back({FirefaceSendAddress(d, kChannels), {row.begin() + kChannels, row.end()}});
    }
    writes.push_back({kOutputVolumes, {state.outputs.begin(), state.outputs.end()}});
    return writes;
}

[[nodiscard]] inline bool IsFirefaceMixerParameter(AudioModel::ParameterId id) noexcept {
    using namespace FirefaceMixer;
    return (id.value >= Send && id.value < Send + kChannels * 64) ||
        (id.value >= Output && id.value < Output + kChannels);
}

/// The state with one gain changed, and the single quadlet that carries it.
[[nodiscard]] inline std::expected<std::pair<FirefaceMixerState, FirefaceMixerWrite>, IOReturn>
ApplyFirefaceMixerParameter(FirefaceMixerState state, AudioModel::ParameterId id,
                            const AudioModel::ParameterValue& value) {
    using namespace FirefaceMixer;
    const auto* db = std::get_if<double>(&value);
    if (!db || !std::isfinite(*db) || *db < kMinDb || *db > kMaxDb) return std::unexpected(kIOReturnBadArgument);
    const uint32_t gain = FirefaceDbToGain(*db);
    if (id.value >= Output && id.value < Output + kChannels) {
        const uint32_t channel = id.value - Output;
        state.outputs[channel] = gain;
        return std::pair{state, FirefaceMixerWrite{kOutputVolumes + 4ULL * channel, {gain}}};
    }
    if (id.value < Send || id.value >= Send + kChannels * 64) return std::unexpected(kIOReturnUnsupported);
    const uint32_t destination = (id.value - Send) / 64, source = (id.value - Send) % 64;
    if (source >= kSources) return std::unexpected(kIOReturnUnsupported);
    state.sends[destination][source] = gain;
    return std::pair{state, FirefaceMixerWrite{FirefaceSendAddress(destination, source), {gain}}};
}

/// Adds the mixer to a snapshot: one mixer node per output pair (nodes
/// 100-113), an output stage (node 40) carrying the volumes, the physical
/// outputs (node 41), and where each source comes from: the analog input
/// endpoints, the digital inputs (node 42) and the host playback (node 43).
/// Mixers end a lane, so no mixer parameter reaches CoreAudio.
inline void AppendFirefaceMixer(Controls::ControlSnapshot& snapshot, const FirefaceMixerState& state) {
    namespace AM = ASFW::AudioModel;
    using namespace FirefaceMixer;
    auto& t = snapshot.topology;
    auto& s = snapshot.state;
    uint32_t nextPort = 1;
    for (const auto& port : t.ports) nextPort = std::max(nextPort, port.id.value + 1);
    auto port = [&](uint32_t owner, AM::PortDirection direction, std::string name, AM::SignalIdentity signal = {}) {
        const AM::PortId id{nextPort++};
        t.ports.push_back({id, AM::NodeId{owner}, direction, 1, std::move(name), signal});
        return id;
    };
    const AM::ScalarDomain gainDomain{kMinDb, kMaxDb, std::nullopt, AM::ScalarUnit::Decibels};
    auto param = [&](uint32_t id, AM::ParameterTarget target, std::string name, uint32_t gain) {
        t.parameters.push_back({AM::ParameterId{id}, target, AM::ParameterSemantic::Level, gainDomain, std::move(name)});
        s.parameters.emplace(AM::ParameterId{id}, AM::ParameterState{FirefaceGainToDb(gain)});
    };
    const auto signal = [](uint32_t channel) {
        // Wire order: analog 1-8, phones 9-10, S/PDIF 11-12, ADAT 13-28.
        if (channel < 8) return AM::SignalIdentity{AM::SignalKind::AnalogLine, channel + 1};
        if (channel < 10) return AM::SignalIdentity{AM::SignalKind::Headphone, channel - 7};
        if (channel < 12) return AM::SignalIdentity{AM::SignalKind::SpdifCoaxial, channel - 9};
        return AM::SignalIdentity{AM::SignalKind::Adat, channel - 11};
    };

    // Where each source comes from, so a client can tell inputs from playback:
    // analog 1-10 are the existing "Analog Input N" endpoints (nodes 11-20);
    // the digital inputs (node 42) and the host playback (node 43) are new.
    std::array<AM::PortId, kSources> sourcePorts{};
    for (uint32_t channel = 0; channel < 10; ++channel) {
        const auto found = std::ranges::find_if(t.ports, [&](const AM::Port& p) {
            return p.owner.value == 11 + channel && p.direction == AM::PortDirection::Output;
        });
        if (found != t.ports.end()) sourcePorts[channel] = found->id;
    }
    for (uint32_t channel = 10; channel < kChannels; ++channel) {
        const auto identity = channel < 12 ? AM::SignalIdentity{AM::SignalKind::SpdifCoaxial, channel - 9}
                                           : AM::SignalIdentity{AM::SignalKind::Adat, channel - 11};
        sourcePorts[channel] = port(42, AM::PortDirection::Output, kFF800InputNames[channel], identity);
    }
    for (uint32_t channel = 0; channel < kChannels; ++channel) {
        sourcePorts[kChannels + channel] = port(43, AM::PortDirection::Output, kFF800OutputNames[channel],
                                                AM::SignalIdentity{AM::SignalKind::HostStream, channel + 1});
    }

    AM::ProcessorNode stage;
    stage.channelPreserving = true;
    std::array<AM::PortId, kChannels> physical{};
    for (uint32_t pair = 0; pair < kChannels / 2; ++pair) {
        const uint32_t nodeId = 100 + pair;
        AM::MixerNode mixer;
        for (uint32_t source = 0; source < kSources; ++source) {
            const bool playback = source >= kChannels;
            const uint32_t channel = playback ? source - kChannels : source;
            mixer.inputs.push_back(port(nodeId, AM::PortDirection::Input,
                playback ? std::string("Play ") + kFF800OutputNames[channel] : std::string(kFF800InputNames[channel])));
            if (sourcePorts[source].value != 0) t.fixedLinks.push_back({sourcePorts[source], mixer.inputs.back()});
        }
        for (uint32_t side = 0; side < 2; ++side) {
            const uint32_t destination = pair * 2 + side;
            const auto mixed = port(nodeId, AM::PortDirection::Output, side == 0 ? "L" : "R");
            mixer.outputs.push_back(mixed);
            const auto in = port(40, AM::PortDirection::Input, "In");
            const auto out = port(40, AM::PortDirection::Output, "Out");
            stage.inputs.push_back(in);
            stage.outputs.push_back(out);
            physical[destination] = port(41, AM::PortDirection::Input, kFF800OutputNames[destination], signal(destination));
            t.fixedLinks.insert(t.fixedLinks.end(), {{mixed, in}, {out, physical[destination]}});
            param(Output + destination, out, std::string("Output ") + kFF800OutputNames[destination], state.outputs[destination]);
            for (uint32_t source = 0; source < kSources; ++source) {
                const AM::CrosspointId crosspoint{destination * 64 + source + 1};
                mixer.crosspoints.push_back({crosspoint, mixer.inputs[source], mixed});
                const bool playback = source >= kChannels;
                const uint32_t channel = playback ? source - kChannels : source;
                param(Send + destination * 64 + source, crosspoint,
                      (playback ? std::string("Play ") + kFF800OutputNames[channel] : std::string(kFF800InputNames[channel])) +
                          " → " + kFF800OutputNames[destination],
                      state.sends[destination][source]);
            }
        }
        t.nodes.push_back({AM::NodeId{nodeId},
            std::string("Mix ") + kFF800OutputNames[pair * 2] + " / " + kFF800OutputNames[pair * 2 + 1], std::move(mixer)});
    }
    t.nodes.push_back({AM::NodeId{40}, "Output Volume", std::move(stage)});
    t.nodes.push_back({AM::NodeId{41}, "Outputs", AM::EndpointNode{AM::EndpointKind::Physical}});
    t.nodes.push_back({AM::NodeId{42}, "Digital Inputs", AM::EndpointNode{AM::EndpointKind::Physical}});
    t.nodes.push_back({AM::NodeId{43}, "Host Playback", AM::EndpointNode{AM::EndpointKind::Host}});
}

} // namespace ASFW::Audio::RME
