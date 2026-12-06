// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ASFireWire Project
//
// FirefaceControlModel.hpp - the FF800 settings as device controls. Pure: the
// settings become a control snapshot, and a control write becomes new settings
// and the configuration register built from them. No bus I/O.
//
// Every control is a field of FirefaceSettings, so it reaches the device only
// through EncodeConfig, whose bits are cross-checked in FirefaceSettings.cpp.
// FFADO changes the same fields at runtime and rewrites the whole register
// each time (rme_avdevice_settings.cpp setPhantom/setInputLevel/... all call
// set_hardware_params). The register is write-only: a completed write is the
// only confirmation there is.
//
// Clock mode and sync reference are not controls: the driver forces master
// (FirefaceFamilyDriver::WriteConfig), so EncodeMasterConfig does too.
#pragma once

#include "FirefaceSettings.hpp"
#include "../../Controls/IControlProvider.hpp"

#include <DriverKit/IOReturn.h>

#include <expected>
#include <string>

namespace ASFW::Audio::RME {

namespace FirefaceControl {
inline constexpr uint32_t Phantom = 0x52460010;           // + 0..3: inputs 7-10
inline constexpr uint32_t InputLevel = 0x52460020;
inline constexpr uint32_t OutputLevel = 0x52460021;
inline constexpr uint32_t Input1Jack = 0x52460030;
inline constexpr uint32_t Input7Jack = 0x52460031;
inline constexpr uint32_t Input8Jack = 0x52460032;
inline constexpr uint32_t Drive = 0x52460040;
inline constexpr uint32_t SpeakerEmulation = 0x52460041;
inline constexpr uint32_t Limiter = 0x52460042;
inline constexpr uint32_t SpdifInput = 0x52460050;
inline constexpr uint32_t SpdifOutput = 0x52460051;
inline constexpr uint32_t SpdifProfessional = 0x52460052;
inline constexpr uint32_t SpdifEmphasis = 0x52460053;
inline constexpr uint32_t SpdifNonAudio = 0x52460054;
inline constexpr uint32_t WordClockSingleSpeed = 0x52460060;
} // namespace FirefaceControl

/// The configuration the driver writes: the settings with the clock forced to
/// master. WriteConfig and a control write must send the same words.
[[nodiscard]] inline ConfigWords EncodeMasterConfig(FirefaceModel model, FirefaceSettings settings) noexcept {
    settings.clockMaster = true;
    return EncodeConfig(model, settings);
}

/// FF800 only. Phantom power is placed on host capture channels 7-10, so it
/// also reaches CoreAudio; every other control is app-only.
inline Controls::ControlSnapshot BuildFirefaceControls(const FirefaceSettings& s, uint64_t revision, uint64_t sequence) {
    namespace AM = ASFW::AudioModel;
    namespace C = FirefaceControl;
    Controls::ControlSnapshot result;
    result.family = "rme";
    result.topology.revision = result.state.topologyRevision = revision;
    result.sequence = sequence;
    auto& t = result.topology;
    auto& state = result.state;
    uint32_t nextPort = 1;
    auto node = [&](uint32_t id, std::string name, AM::NodeBody body) {
        t.nodes.push_back({AM::NodeId{id}, std::move(name), std::move(body)});
    };
    auto port = [&](uint32_t owner, AM::PortDirection direction, std::string name, AM::SignalIdentity signal = {}) {
        const AM::PortId id{nextPort++};
        t.ports.push_back({id, AM::NodeId{owner}, direction, 1, std::move(name), signal});
        return id;
    };
    auto param = [&](uint32_t id, AM::ParameterTarget target, AM::ParameterSemantic semantic,
                     AM::ParameterDomain domain, std::string name, AM::ParameterValue value) {
        t.parameters.push_back({AM::ParameterId{id}, target, semantic, std::move(domain), std::move(name)});
        state.parameters.emplace(AM::ParameterId{id}, AM::ParameterState{std::move(value)});
    };

    // Inputs 1-10 in wire order (FirefaceChannelNames.hpp kFF800InputNames).
    // FF800 input 1 is the instrument input, 7-10 take phantom power.
    node(1, "Host Capture", AM::EndpointNode{AM::EndpointKind::Host});
    std::array<AM::PortId, 10> analog{};
    for (uint32_t ch = 1; ch <= 10; ++ch) {
        const auto kind = ch == 1 ? AM::SignalKind::AnalogInstrument
            : ch >= 7 ? AM::SignalKind::AnalogMicXlr : AM::SignalKind::AnalogLine;
        node(10 + ch, "Analog Input " + std::to_string(ch), AM::EndpointNode{AM::EndpointKind::Physical});
        analog[ch - 1] = port(10 + ch, AM::PortDirection::Output, "In", {kind, ch});
        const auto capture = port(1, AM::PortDirection::Input, "Capture", {AM::SignalKind::HostStream, ch});
        t.fixedLinks.push_back({analog[ch - 1], capture});
    }
    // Device-wide settings sit on nodes without ports, so CoreAudio places none of them.
    node(2, "Analog Inputs", AM::EndpointNode{AM::EndpointKind::Physical});
    node(3, "Analog Outputs", AM::EndpointNode{AM::EndpointKind::Physical});
    node(4, "Instrument Input 1", AM::EndpointNode{AM::EndpointKind::Physical});
    node(5, "S/PDIF", AM::EndpointNode{AM::EndpointKind::Physical});
    node(6, "Word Clock", AM::EndpointNode{AM::EndpointKind::Physical});

    for (uint32_t i = 0; i < 4; ++i) {
        param(C::Phantom + i, analog[6 + i], AM::ParameterSemantic::PhantomPower, AM::BooleanDomain{},
              "Phantom " + std::to_string(7 + i), s.phantom[i]);
    }
    param(C::InputLevel, AM::NodeId{2}, AM::ParameterSemantic::Unknown,
          AM::EnumDomain{{{0, "Lo Gain"}, {1, "+4 dBu"}, {2, "-10 dBV"}}}, "Input Level", int64_t(s.inputLevel));
    param(C::OutputLevel, AM::NodeId{3}, AM::ParameterSemantic::Unknown,
          AM::EnumDomain{{{0, "Hi Gain"}, {1, "+4 dBu"}, {2, "-10 dBV"}}}, "Output Level", int64_t(s.outputLevel));
    const AM::EnumDomain jacks{{{0, "Rear"}, {1, "Front"}, {2, "Front + Rear"}}};
    param(C::Input1Jack, AM::NodeId{4}, AM::ParameterSemantic::Unknown, jacks, "Input 1 Jack", int64_t(s.ff800Input1));
    param(C::Input7Jack, AM::NodeId{2}, AM::ParameterSemantic::Unknown, jacks, "Input 7 Jack", int64_t(s.ff800Input7));
    param(C::Input8Jack, AM::NodeId{2}, AM::ParameterSemantic::Unknown, jacks, "Input 8 Jack", int64_t(s.ff800Input8));
    param(C::Drive, AM::NodeId{4}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{}, "Drive", s.ff800Drive);
    param(C::SpeakerEmulation, AM::NodeId{4}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{},
          "Speaker Emulation", s.ff800SpeakerEmulation);
    param(C::Limiter, AM::NodeId{4}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{}, "Limiter", s.ff800Limiter);
    // The limiter-off bit is sent only for the front jack alone (FirefaceSettings.cpp Q2::kFF800LimiterOff).
    state.parameters.at(AM::ParameterId{C::Limiter}).applicable = s.ff800Input1 == JackSelect::kFront;
    const AM::EnumDomain connectors{{{0, "Coaxial"}, {1, "Optical"}}};
    param(C::SpdifInput, AM::NodeId{5}, AM::ParameterSemantic::Unknown, connectors, "S/PDIF Input",
          int64_t(s.spdifInputOptical ? 1 : 0));
    param(C::SpdifOutput, AM::NodeId{5}, AM::ParameterSemantic::Unknown, connectors, "S/PDIF Output",
          int64_t(s.spdifOutputOptical ? 1 : 0));
    param(C::SpdifProfessional, AM::NodeId{5}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{},
          "S/PDIF Professional", s.spdifOutputProfessional);
    param(C::SpdifEmphasis, AM::NodeId{5}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{},
          "S/PDIF Emphasis", s.spdifOutputEmphasis);
    param(C::SpdifNonAudio, AM::NodeId{5}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{},
          "S/PDIF Non-Audio", s.spdifOutputNonAudio);
    param(C::WordClockSingleSpeed, AM::NodeId{6}, AM::ParameterSemantic::Unknown, AM::BooleanDomain{},
          "Word Clock Single Speed", s.wordClockSingleSpeed);
    return result;
}

/// The settings with one control changed. Refuses an unknown id, a value of
/// the wrong kind, or an enum value outside its domain.
[[nodiscard]] inline std::expected<FirefaceSettings, IOReturn> ApplyFirefaceParameter(
    FirefaceSettings s, AudioModel::ParameterId id, const AudioModel::ParameterValue& value) noexcept {
    namespace C = FirefaceControl;
    const auto* flag = std::get_if<bool>(&value);
    const auto* choice = std::get_if<int64_t>(&value);
    const auto boolean = [&](bool& field) -> std::expected<FirefaceSettings, IOReturn> {
        if (!flag) return std::unexpected(kIOReturnBadArgument);
        field = *flag;
        return s;
    };
    const auto pick = [&](auto& field, int64_t highest) -> std::expected<FirefaceSettings, IOReturn> {
        if (!choice || *choice < 0 || *choice > highest) return std::unexpected(kIOReturnBadArgument);
        field = static_cast<std::remove_reference_t<decltype(field)>>(*choice);
        return s;
    };
    const auto connector = [&](bool& optical) -> std::expected<FirefaceSettings, IOReturn> {
        if (!choice || (*choice != 0 && *choice != 1)) return std::unexpected(kIOReturnBadArgument);
        optical = *choice == 1;
        return s;
    };
    const uint32_t raw = id.value;
    if (raw >= C::Phantom && raw < C::Phantom + 4) return boolean(s.phantom[raw - C::Phantom]);
    switch (raw) {
        case C::InputLevel: return pick(s.inputLevel, 2);
        case C::OutputLevel: return pick(s.outputLevel, 2);
        case C::Input1Jack: return pick(s.ff800Input1, 2);
        case C::Input7Jack: return pick(s.ff800Input7, 2);
        case C::Input8Jack: return pick(s.ff800Input8, 2);
        case C::Drive: return boolean(s.ff800Drive);
        case C::SpeakerEmulation: return boolean(s.ff800SpeakerEmulation);
        case C::Limiter: return boolean(s.ff800Limiter);
        case C::SpdifInput: return connector(s.spdifInputOptical);
        case C::SpdifOutput: return connector(s.spdifOutputOptical);
        case C::SpdifProfessional: return boolean(s.spdifOutputProfessional);
        case C::SpdifEmphasis: return boolean(s.spdifOutputEmphasis);
        case C::SpdifNonAudio: return boolean(s.spdifOutputNonAudio);
        case C::WordClockSingleSpeed: return boolean(s.wordClockSingleSpeed);
        default: return std::unexpected(kIOReturnUnsupported);
    }
}

} // namespace ASFW::Audio::RME
