import SwiftUI

/// A matrix mixer laid out like RME TotalMix: hardware inputs on top,
/// playback in the middle, outputs at the bottom. Selecting an output pair
/// makes the two upper rows show what every source sends to that submix, as
/// one fader and one pan per source (`StereoSend`). Values are the driver's;
/// a moved control holds its sent value until the device confirms or refuses.
struct MatrixMixerView: View {
    let snapshot: ControlSnapshot
    let layout: MatrixMixerLayout
    @ObservedObject var model: DeviceControlsViewModel
    /// False only to render offscreen (ImageRenderer draws no scroll view content).
    var scrolls = true

    /// The selected submix's mixer node id; the first submix when unset or gone.
    @State private var selected: UInt32?

    var body: some View {
        let parameters = Dictionary(snapshot.parameters.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        let submix = layout.submixes.first { $0.id == selected } ?? layout.submixes[0]
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 8) {
                Label("Submix", systemImage: "slider.vertical.3").font(.headline)
                Text(submix.title).font(.headline.monospaced()).foregroundStyle(.purple)
                Spacer()
                Text("Choose an output pair below. The faders above set what each source sends to it.")
                    .font(.caption).foregroundStyle(.secondary)
            }
            VStack(alignment: .leading, spacing: 12) {
                if !submix.inputs.isEmpty {
                    row("HARDWARE INPUTS", tint: .cyan) {
                        ForEach(submix.inputs) { source in
                            sendStrip(source, tint: .cyan, submix: submix, parameters: parameters)
                        }
                    }
                }
                if !submix.playback.isEmpty {
                    row("PLAYBACK", tint: .green) {
                        ForEach(submix.playback) { source in
                            sendStrip(source, tint: .green, submix: submix, parameters: parameters)
                        }
                    }
                }
                row("OUTPUTS", tint: .orange) {
                    ForEach(layout.submixes) { output in
                        MatrixOutputStrip(submix: output,
                                          volumes: output.volumes.compactMap { parameters[$0] },
                                          isSelected: output.id == submix.id,
                                          model: model) { selected = output.id }
                    }
                }
            }
            .padding(14)
            .background(Color(white: 0.07), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(.white.opacity(0.08)))
            .environment(\.colorScheme, .dark)
        }
    }

    @ViewBuilder private func sendStrip(_ source: MatrixMixerLayout.Source, tint: Color,
                                        submix: MatrixMixerLayout.Submix,
                                        parameters: [UInt32: ControlParameter]) -> some View {
        if let left = parameters[source.left], let right = parameters[source.right] {
            MatrixSendStrip(title: source.title, destination: submix.title, left: left, right: right,
                            tint: tint, model: model)
                // A new submix is a new pair of sends: drop any held value.
                .id("\(submix.id):\(source.id)")
        }
    }

    @ViewBuilder private func row<Content: View>(_ title: String, tint: Color,
                                                 @ViewBuilder content: @escaping () -> Content) -> some View {
        let bank = AudioConsoleRackBank(title: title, tint: tint, content: content)
        if scrolls {
            ScrollView(.horizontal, showsIndicators: true) { bank.padding(.bottom, 6) }
        } else {
            bank
        }
    }
}

/// Formatting shared by the matrix strips.
enum MatrixMixerFormat {
    static func level(_ value: Double, _ domain: ControlScalarDomain) -> String {
        if let range = domain.range, value <= range.lowerBound, domain.unit == "dB" { return "−∞" }
        return ControlConsoleFader.format(value, domain)
    }

    static func pan(_ pan: Double) -> String {
        let percent = Int((abs(pan) * 100).rounded())
        if percent == 0 { return "C" }
        return pan < 0 ? "L\(percent)" : "R\(percent)"
    }
}

/// One source into the selected submix: a pan knob and a level fader that
/// together write the source's left and right sends.
struct MatrixSendStrip: View {
    let title: String
    let destination: String
    let left: ControlParameter
    let right: ControlParameter
    let tint: Color
    @ObservedObject var model: DeviceControlsViewModel

    /// The sent value, shown until both writes have ended.
    @State private var pending: StereoSend?

    private static let thumb = CGSize(width: 30, height: 20)

    var body: some View {
        let leftState = model.writeState(left.id), rightState = model.writeState(right.id)
        AudioConsoleStripShell(title: title.uppercased(), tint: tint, width: 64) {
            if case .scalar(let domain) = left.effectiveDomain, let range = domain.range {
                let scale = SendScale(domain)
                let taper = MixerFaderTaper(range: range, unit: domain.unit)
                let confirmed = StereoSend(left: left.value?.doubleValue ?? range.lowerBound,
                                           right: right.value?.doubleValue ?? range.lowerBound, scale: scale)
                let shown = pending ?? confirmed
                let enabled = left.isWritable && right.isWritable && left.value != nil && right.value != nil
                AudioTopologyKnob(value: (shown.pan + 1) / 2, tint: tint, caption: MatrixMixerFormat.pan(shown.pan),
                                  isBipolar: true,
                                  onCommitted: { position in
                                      commit(StereoSend(level: shown.level, pan: position * 2 - 1), scale: scale)
                                  },
                                  onChanged: { _ in })
                    .disabled(!enabled)
                    .help("Pan of \(title) in \(destination)")
                AudioConsoleVerticalFader(
                    title: "\(title) to \(destination)",
                    value: taper.position(of: shown.level),
                    range: 0...1,
                    step: 0.001,
                    tint: .white,
                    trackWidth: 6,
                    thumbSize: Self.thumb,
                    fillsTrack: false,
                    isEnabled: enabled,
                    valueDescription: { MatrixMixerFormat.level(taper.value(at: $0), domain) },
                    onValueCommitted: { position in
                        commit(StereoSend(level: taper.value(at: position), pan: shown.pan), scale: scale)
                    })
                    .frame(width: 44, height: 150)
                    .help("\(title) → \(destination)")
                Text(MatrixMixerFormat.level(shown.level, domain))
                    .font(.caption2.monospacedDigit().weight(.semibold))
                    .foregroundStyle(pending == nil ? Color.primary : Color.secondary)
                    .lineLimit(1).minimumScaleFactor(0.6)
                    .padding(.top, 6)
            } else {
                Text("No range").font(.caption2).foregroundStyle(.secondary)
            }
            if let failure = [leftState, rightState].lazy.compactMap({ state -> String? in
                if case .failed(let text) = state { text } else { nil }
            }).first {
                Text(failure).font(.system(size: 9)).foregroundStyle(.red).lineLimit(4)
            }
        }
        .onChange(of: [leftState, rightState]) { _, states in
            if !states.contains(where: \.isWriting) { pending = nil }
        }
    }

    private func commit(_ send: StereoSend, scale: SendScale) {
        pending = send
        let sends = send.sends(scale)
        Task { await model.write(left.id, .double(sends.left)) }
        Task { await model.write(right.id, .double(sends.right)) }
    }
}

/// One output pair: selects the submix shown above, and carries its volume
/// (both channels move together; the fader shows the louder one).
struct MatrixOutputStrip: View {
    let submix: MatrixMixerLayout.Submix
    let volumes: [ControlParameter]
    let isSelected: Bool
    @ObservedObject var model: DeviceControlsViewModel
    let select: () -> Void

    @State private var pending: Double?

    private static let thumb = CGSize(width: 30, height: 20)

    var body: some View {
        let states = volumes.map { model.writeState($0.id) }
        AudioConsoleStripShell(title: Self.shortTitle(submix.title), tint: .orange, width: 72,
                               borderTint: isSelected ? .purple : nil) {
            Button(action: select) {
                Text(isSelected ? "Shown" : "Show")
                    .font(.caption2.weight(.bold))
                    .frame(maxWidth: .infinity)
            }
            .buttonStyle(.borderedProminent)
            .tint(isSelected ? .purple : Color(white: 0.3))
            .controlSize(.small)
            .help("Show what every source sends to \(submix.title)")
            if let first = volumes.first, case .scalar(let domain) = first.effectiveDomain, let range = domain.range {
                let taper = MixerFaderTaper(range: range, unit: domain.unit)
                let confirmed = volumes.compactMap { $0.value?.doubleValue }.max() ?? range.lowerBound
                let shown = pending ?? confirmed
                let enabled = volumes.allSatisfy { $0.isWritable && $0.value != nil }
                AudioConsoleVerticalFader(
                    title: "\(submix.title) volume",
                    value: taper.position(of: shown),
                    range: 0...1,
                    step: 0.001,
                    tint: .orange,
                    trackWidth: 6,
                    thumbSize: Self.thumb,
                    fillsTrack: false,
                    isEnabled: enabled,
                    valueDescription: { MatrixMixerFormat.level(taper.value(at: $0), domain) },
                    onValueCommitted: { position in commit(domain.snap(taper.value(at: position))) })
                    .frame(width: 44, height: 150)
                    .help("Output volume of \(submix.title)")
                Text(MatrixMixerFormat.level(shown, domain))
                    .font(.caption2.monospacedDigit().weight(.semibold))
                    .foregroundStyle(pending == nil ? Color.primary : Color.secondary)
                    .lineLimit(1).minimumScaleFactor(0.6)
                    .padding(.top, 6)
            } else {
                Text("No volume").font(.caption2).foregroundStyle(.secondary)
            }
            if let failure = states.lazy.compactMap({ state -> String? in
                if case .failed(let text) = state { text } else { nil }
            }).first {
                Text(failure).font(.system(size: 9)).foregroundStyle(.red).lineLimit(4)
            }
        }
        .onChange(of: states) { _, states in
            if !states.contains(where: \.isWriting) { pending = nil }
        }
    }

    private func commit(_ value: Double) {
        pending = value
        for volume in volumes {
            Task { await model.write(volume.id, .double(value)) }
        }
    }

    /// "Mix Analog 1 / Analog 2" reads as "ANALOG 1/2" on a narrow strip.
    static func shortTitle(_ title: String) -> String {
        var text = title.hasPrefix("Mix ") ? String(title.dropFirst(4)) : title
        let halves = text.components(separatedBy: " / ")
        if halves.count == 2 {
            let a = halves[0].split(separator: " "), b = halves[1].split(separator: " ")
            if a.count == 2, b.count == 2, a[0] == b[0] { text = "\(a[0]) \(a[1])/\(b[1])" }
        }
        return text.uppercased()
    }
}
