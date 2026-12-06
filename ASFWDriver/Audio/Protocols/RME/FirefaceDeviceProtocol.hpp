// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ASFireWire Project
#pragma once

#include "FirefaceFamilyDriver.hpp"
#include "FirefaceControlModel.hpp"
#include "../IDeviceProtocol.hpp"
#include "../../Controls/ControlNotifications.hpp"
#include "../../Model/Topology/Validate.hpp"

#include <bit>
#include <deque>
#include <memory>

namespace ASFW::Audio::RME {

/// Owns register IO before the family adapter that borrows it. Initialization
/// only publishes fixed geometry; firmware/status reads are deferred to the
/// 48 kHz session Configure gate.
///
/// On the FF800 it is also the control provider (controller queue): Prepare
/// reads the flash settings once, and each control write sends the whole
/// configuration register, one write at a time. The family driver keeps the
/// result, so the next stream start sends it again.
class FirefaceDeviceProtocol final : public IDeviceProtocol, public Controls::IControlProvider {
public:
    FirefaceDeviceProtocol(Protocols::Ports::FireWireBusOps& busOps,
                           Protocols::Ports::FireWireBusInfo& busInfo,
                           Discovery::DeviceRegistry& registry,
                           const Discovery::DeviceRouteToken& route,
                           FirefaceModel model, bool s800, Scheduling::ITimerScheduler* scheduler = nullptr) noexcept
        : registry_(registry), model_(model), io_(busOps, busInfo, registry, route), family_(io_, model, s800, scheduler) {}

    IOReturn Initialize() override { return family_.LoadGeometry(); }
    IOReturn Shutdown() override {
        family_.CancelPendingStart(true);
        ++controlsEpoch_;
        ResetControlQueue();
        return kIOReturnSuccess;
    }
    void CancelPendingPreparation() override { family_.CancelPendingStart(true); }
    const char* GetName() const override {
        return model_ == FirefaceModel::kFF800 ? "RME Fireface 800" : "RME Fireface 400";
    }
    bool GetRuntimeAudioStreamCaps(AudioStreamRuntimeCaps& out) const override {
        const auto caps = family_.RuntimeCaps();
        if (!caps) return false;
        out = *caps;
        return true;
    }
    void EnsureRuntimeStreamGeometry(VoidCallback callback) override {
        callback(family_.LoadGeometry());
    }
    FamilyDriver* AsFamilyDriver() noexcept override { return &family_; }
    void UpdateRuntimeContext(const Discovery::DeviceRouteToken& route,
                              std::shared_ptr<ASFW::AVC::IAvcUnit>) override {
        if (io_.Route() != route) { ++controlsEpoch_; ResetControlQueue(); }
        io_.UpdateRoute(route);
        if (const auto record = registry_.SnapshotByGuid(route.guid)) {
            family_.SetLinkSpeed(record->link.isochToNode == FW::FwSpeed::S800);
        }
    }
    void UpdateLinkSpeed(bool s800) noexcept { family_.SetLinkSpeed(s800); }

    // The FF400 controls are encoded too, but no FF400 has been tested.
    Controls::IControlProvider* Controls() noexcept override {
        return model_ == FirefaceModel::kFF800 ? this : nullptr;
    }

    void Prepare(std::function<void(IOReturn)> done) override {
        if (family_.CurrentSettings()) { done(CommitControls() ? kIOReturnSuccess : kIOReturnError); return; }
        const auto weak = weak_from_this();
        if (controlBusy_ || weak.expired()) { done(kIOReturnNotReady); return; }
        controlBusy_ = true;
        const auto epoch = controlsEpoch_;
        // One block read; the FF800 flash settings are directly readable (FFADO
        // fireface_def.h:108-126, FirefaceFamilyDriver::ReadFlashSettings).
        const auto handle = io_.ReadBlock(Address(Register::kFF800FlashSettings), kFlashSettingsQuadlets * 4U,
            [weak, epoch, done = std::move(done)](Async::AsyncStatus status, std::span<const uint8_t> bytes) {
                const auto owner = weak.lock();
                if (!owner) { done(kIOReturnAborted); return; }
                auto& self = static_cast<FirefaceDeviceProtocol&>(*owner);
                if (epoch != self.controlsEpoch_) { done(kIOReturnAborted); return; }
                const IOReturn result = self.FinishPrepare(Protocols::Ports::MapAsyncStatusToIOReturn(status), bytes);
                self.ReleaseControl();
                done(result);
            });
        (void)handle;
    }

    std::optional<Controls::ControlSnapshot> CopySnapshot() const override { return controlSnapshot_; }

    void SetParameter(AudioModel::ParameterId id, const AudioModel::ParameterValue& value, Completion done) override {
        if (controlBusy_) {
            QueueControl([id, value, done](FirefaceDeviceProtocol& self) { self.SetParameter(id, value, done); }, done);
            return;
        }
        const auto current = family_.CurrentSettings();
        const auto weak = weak_from_this();
        if (!current || !controlSnapshot_ || weak.expired()) { done(kIOReturnNotReady, false); return; }
        const auto next = ApplyFirefaceParameter(*current, id, value);
        if (!next) { done(next.error(), false); return; }
        const ConfigWords words = EncodeMasterConfig(model_, *next);
        controlBusy_ = true;
        const auto epoch = controlsEpoch_;
        ASFW_LOG(Audio, "[RME][Controls] guid=%016llx parameter=0x%08x write 0x%llx <- %08x %08x %08x",
                 io_.Route().guid, id.value, family_.ConfigAddress(), words[0], words[1], words[2]);
        const auto handle = io_.WriteBlockLEQuadlets(Address(family_.ConfigAddress()), words,
            [weak, epoch, id, settings = *next, done](Async::AsyncStatus status) {
                const auto owner = weak.lock();
                if (!owner) { done(kIOReturnAborted, false); return; }
                auto& self = static_cast<FirefaceDeviceProtocol&>(*owner);
                if (epoch != self.controlsEpoch_) { done(kIOReturnAborted, false); return; }
                const IOReturn result = Protocols::Ports::MapAsyncStatusToIOReturn(status);
                ASFW_LOG(Audio, "[RME][Controls] guid=%016llx parameter=0x%08x write complete kr=0x%08x",
                         self.io_.Route().guid, id.value, result);
                if (result != kIOReturnSuccess) { self.ReleaseControl(); done(result, false); return; }
                // The register is write-only: the write's completion is the confirmation.
                self.family_.SetCurrentSettings(settings);
                std::optional<AudioModel::ParameterValue> confirmed;
                if (self.CommitControls()) {
                    const auto& parameters = self.controlSnapshot_->state.parameters;
                    if (const auto found = parameters.find(id); found != parameters.end()) confirmed = found->second.value;
                }
                self.ReleaseControl();
                if (!confirmed) { done(kIOReturnError, false); return; }
                done(kIOReturnSuccess, *confirmed);
            });
        (void)handle;
    }

private:
    [[nodiscard]] static Async::FWAddress Address(uint64_t address) noexcept {
        return Async::FWAddress{Async::FWAddress::AddressParts{
            .addressHi = static_cast<uint16_t>(address >> 32), .addressLo = static_cast<uint32_t>(address)}};
    }

    // Little-endian quadlets, like every Fireface register (FFADO
    // ByteSwapFromDevice32, rme_avdevice.cpp:1160-1174).
    [[nodiscard]] IOReturn FinishPrepare(IOReturn status, std::span<const uint8_t> bytes) {
        if (status != kIOReturnSuccess) return status;
        if (bytes.size() < kFlashSettingsQuadlets * 4U) return kIOReturnUnderrun;
        FlashSettings flash{};
        for (uint32_t i = 0; i < kFlashSettingsQuadlets; ++i) {
            flash[i] = static_cast<uint32_t>(bytes[i * 4U]) | (static_cast<uint32_t>(bytes[i * 4U + 1U]) << 8U) |
                (static_cast<uint32_t>(bytes[i * 4U + 2U]) << 16U) | (static_cast<uint32_t>(bytes[i * 4U + 3U]) << 24U);
        }
        const auto settings = DecodeFlashSettings(model_, flash);
        if (!settings) {
            ASFW_LOG(Audio, "[RME][Controls] guid=%016llx flash q%02u = 0x%08x is unset or unknown; no controls",
                     io_.Route().guid, settings.error().quadlet, settings.error().value);
            return kIOReturnUnsupported;
        }
        family_.SeedSettings(*settings);
        return CommitControls() ? kIOReturnSuccess : kIOReturnError;
    }

    // Same change publication as OrpheusProtocol::CommitControls: a new
    // revision rebinds, a changed value publishes one ParameterChanged.
    bool CommitControls() {
        namespace AM = ASFW::AudioModel;
        namespace C = ASFW::Audio::Controls;
        const auto current = family_.CurrentSettings();
        if (!current) return false;
        const auto route = io_.Route();
        auto next = BuildFirefaceControls(*current, route.routeEpoch, controlSnapshot_ ? controlSnapshot_->sequence : 0);
        if (!AM::validate(next.topology) || !AM::validateState(next.topology, next.state)) return false;
        if (!controlSnapshot_ || controlSnapshot_->topology.revision != next.topology.revision) {
            const bool rebound = controlSnapshot_.has_value();
            if (rebound) next.sequence = C::ControlNotifications::Shared().NextSequence();
            controlSnapshot_ = std::move(next);
            if (rebound) C::ControlNotifications::Shared().Publish({route.guid,
                controlSnapshot_->topology.revision, controlSnapshot_->sequence, 0, 4, 0});
            return true;
        }
        bool metadata = false;
        std::vector<C::ParameterChanged> events;
        for (const auto& [id, state] : next.state.parameters) {
            const auto old = controlSnapshot_->state.parameters.find(id);
            if (old == controlSnapshot_->state.parameters.end()) { metadata = true; continue; }
            if (old->second.applicable != state.applicable) metadata = true;
            if (old->second.value == state.value) continue;
            C::ParameterChanged event{route.guid, next.topology.revision, 0, id.value, 0, 0};
            std::visit([&](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, bool>) { event.kind = 0; event.bits = value; }
                else if constexpr (std::is_same_v<T, int64_t>) { event.kind = 2; event.bits = static_cast<uint64_t>(value); }
            }, state.value);
            events.push_back(event);
        }
        if (metadata) events = {{route.guid, next.topology.revision, 0, 0, 4, 0}};
        for (auto& event : events) event.sequence = next.sequence = C::ControlNotifications::Shared().NextSequence();
        controlSnapshot_ = std::move(next);
        for (const auto& event : events) C::ControlNotifications::Shared().Publish(event);
        return true;
    }

    struct Waiter {
        std::function<void(FirefaceDeviceProtocol&)> run;
        Completion refuse;
    };
    void QueueControl(std::function<void(FirefaceDeviceProtocol&)> op, Completion refuse) {
        if (controlWaiters_.size() >= kMaxControlWaiters) { refuse(kIOReturnBusy, false); return; }
        controlWaiters_.push_back({std::move(op), std::move(refuse)});
    }
    void ReleaseControl() {
        controlBusy_ = false;
        while (!controlBusy_ && !controlWaiters_.empty()) {
            auto next = std::move(controlWaiters_.front());
            controlWaiters_.pop_front();
            next.run(*this);
        }
    }
    // A reset or shutdown refuses queued writes: none reaches the device later.
    void ResetControlQueue() {
        controlBusy_ = false;
        auto waiters = std::move(controlWaiters_);
        controlWaiters_.clear();
        for (auto& waiter : waiters) waiter.refuse(kIOReturnAborted, false);
    }

    static constexpr size_t kMaxControlWaiters = 16;

    Discovery::DeviceRegistry& registry_;
    FirefaceModel model_;
    Protocols::Ports::ProtocolRegisterIO io_;
    FirefaceFamilyDriver family_;
    std::deque<Waiter> controlWaiters_;
    bool controlBusy_{false};
    uint64_t controlsEpoch_{0};
    std::optional<Controls::ControlSnapshot> controlSnapshot_;
};

} // namespace ASFW::Audio::RME
