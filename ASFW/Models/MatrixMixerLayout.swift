import Foundation

/// A control snapshot's stereo mixers arranged the way a TotalMix-style matrix
/// mixer shows them: pick one submix (an output pair), then every source has
/// one fader and one pan into it, and every submix has its output volume.
///
/// Derived from the topology, not from a device table. A mixer node with two
/// outputs and a crosspoint map is a submix. A source is a mixer input; it is
/// "playback" when the port feeding it belongs to a host endpoint, and an
/// "input" otherwise. A submix's volume is the level parameter on the port its
/// output reaches through a channel-preserving processor (or on the output
/// itself).
nonisolated struct MatrixMixerLayout: Equatable, Sendable {
    struct Source: Identifiable, Equatable, Sendable {
        /// The mixer input port; the same source has the same title in every submix.
        let id: UInt32
        let title: String
        /// Crosspoint parameters into the submix's left and right output.
        let left: UInt32
        let right: UInt32
    }

    struct Submix: Identifiable, Equatable, Sendable {
        /// The mixer node.
        let id: UInt32
        let title: String
        let inputs: [Source]
        let playback: [Source]
        /// Output volume parameters, left then right; empty when none is published.
        let volumes: [UInt32]
    }

    let submixes: [Submix]

    /// Nil when the snapshot has no stereo mixer with a crosspoint map.
    init?(_ snapshot: ControlSnapshot) {
        var parameterByCrosspoint: [UInt32: UInt32] = [:]
        var levelByPort: [UInt32: UInt32] = [:]
        for parameter in snapshot.parameters {
            switch parameter.target {
            case .crosspoint(let id): parameterByCrosspoint[id] = parameter.id
            case .port(let id) where parameter.semantic == .level: levelByPort[id] = levelByPort[id] ?? parameter.id
            default: break
            }
        }
        let ports = Dictionary(snapshot.ports.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        let nodes = Dictionary(snapshot.nodes.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        // Endpoints list no ports in the document; count each node's output ports.
        var outputCount: [UInt32: Int] = [:]
        for port in snapshot.ports where port.direction == .output { outputCount[port.owner, default: 0] += 1 }
        var feeder: [UInt32: UInt32] = [:]   // destination port -> source port
        var fedBy: [UInt32: UInt32] = [:]    // source port -> first destination port
        for link in snapshot.fixedLinks ?? [] {
            feeder[link.output] = link.input
            if fedBy[link.input] == nil { fedBy[link.input] = link.output }
        }

        func volume(of output: UInt32) -> UInt32? {
            if let direct = levelByPort[output] { return direct }
            guard let next = fedBy[output] else { return nil }
            if let level = levelByPort[next] { return level }
            guard let owner = ports[next].flatMap({ nodes[$0.owner] }), owner.kind == .processor,
                  let index = owner.inputs.firstIndex(of: next), index < owner.outputs.count else { return nil }
            return levelByPort[owner.outputs[index]]
        }

        var submixes: [Submix] = []
        for node in snapshot.nodes where node.kind == .mixer && node.outputs.count == 2 && !node.crosspoints.isEmpty {
            // Keyed by input port << 32 | output port.
            var crosspoint: [UInt64: UInt32] = [:]
            for point in node.crosspoints {
                if let parameter = parameterByCrosspoint[point.id] {
                    crosspoint[UInt64(point.input) << 32 | UInt64(point.output)] = parameter
                }
            }
            var inputs: [Source] = [], playback: [Source] = []
            for input in node.inputs {
                guard let left = crosspoint[UInt64(input) << 32 | UInt64(node.outputs[0])],
                      let right = crosspoint[UInt64(input) << 32 | UInt64(node.outputs[1])] else { continue }
                let upstream = feeder[input].flatMap { ports[$0] }
                let upstreamOwner = upstream.flatMap { nodes[$0.owner] }
                // A node with several outputs (a digital input block, the host
                // playback) names each by its port; a one-port node's port is
                // generic ("In", "Out"), so the mixer input's own name is better.
                let title = (upstream.map { outputCount[$0.owner, default: 0] > 1 } == true ? upstream?.name : nil)
                    ?? ports[input]?.name ?? "Input \(input)"
                let source = Source(id: input, title: title, left: left, right: right)
                if upstreamOwner?.kind == .endpoint && upstreamOwner?.host == true { playback.append(source) }
                else { inputs.append(source) }
            }
            guard !inputs.isEmpty || !playback.isEmpty else { continue }
            inputs = Self.numberingRepeats(inputs)
            playback = Self.numberingRepeats(playback)
            let volumes = node.outputs.compactMap(volume(of:))
            submixes.append(Submix(id: node.id, title: node.name, inputs: inputs, playback: playback,
                                   volumes: volumes.count == 2 ? volumes : []))
        }
        guard !submixes.isEmpty else { return nil }
        self.submixes = submixes
    }

    /// "Analog", "Analog" becomes "Analog 1", "Analog 2"; unique titles stay.
    static func numberingRepeats(_ sources: [Source]) -> [Source] {
        var total: [String: Int] = [:]
        for source in sources { total[source.title, default: 0] += 1 }
        var seen: [String: Int] = [:]
        return sources.map { source in
            guard total[source.title, default: 0] > 1 else { return source }
            seen[source.title, default: 0] += 1
            return Source(id: source.id, title: "\(source.title) \(seen[source.title]!)", left: source.left, right: source.right)
        }
    }
}

/// How a send's value maps to linear gain: dB (the range's lower bound is
/// silence), or a linear level whose lower bound is silence.
nonisolated struct SendScale: Equatable, Sendable {
    let range: ClosedRange<Double>
    let isDecibels: Bool

    init(_ domain: ControlScalarDomain) {
        range = domain.range ?? 0...1
        isDecibels = domain.unit == "dB"
    }

    func gain(_ value: Double) -> Double {
        let v = min(range.upperBound, value)
        guard v > range.lowerBound else { return 0 }
        return isDecibels ? pow(10, v / 20) : v - range.lowerBound
    }

    func value(_ gain: Double) -> Double {
        guard gain > 0 else { return range.lowerBound }
        let v = isDecibels ? 20 * log10(gain) : range.lowerBound + gain
        return min(range.upperBound, max(range.lowerBound, v))
    }
}

/// One source's left and right sends shown as a level and a pan.
///
/// The pan is a balance law: centred, both sends carry the level; panned, the
/// far side's gain is turned down linearly and the near side keeps the level.
/// It is exact both ways, so any pair of sends the device holds shows and is
/// written back unchanged. (Not necessarily RME TotalMix's own pan law, which
/// no local reference documents.)
nonisolated struct StereoSend: Equatable, Sendable {
    /// In the send's unit; the range's lower bound means silent.
    var level: Double
    /// -1 full left, 0 centre, +1 full right.
    var pan: Double

    init(level: Double, pan: Double) {
        self.level = level
        self.pan = pan
    }

    /// The level and pan that the two sends make.
    init(left: Double, right: Double, scale: SendScale) {
        let l = scale.gain(left), r = scale.gain(right)
        let loudest = max(l, r)
        guard loudest > 0 else { self.init(level: scale.range.lowerBound, pan: 0); return }
        self.init(level: scale.value(loudest), pan: l >= r ? r / l - 1 : 1 - l / r)
    }

    /// The two sends that make this level and pan.
    func sends(_ scale: SendScale) -> (left: Double, right: Double) {
        let g = scale.gain(level)
        guard g > 0 else { return (scale.range.lowerBound, scale.range.lowerBound) }
        let pan = min(1, max(-1, self.pan))
        return (scale.value(g * (pan > 0 ? 1 - pan : 1)), scale.value(g * (pan < 0 ? 1 + pan : 1)))
    }
}

/// Fader position (0 bottom, 1 top) to dB and back. A dB range wider than
/// 70 dB gets an audio taper: the top three quarters of the travel cover the
/// last 36 dB (from 30 dB below 0 dB, or the top minus 36), the bottom quarter
/// the rest down to silence. Narrower or non-dB ranges stay linear.
nonisolated struct MixerFaderTaper: Equatable, Sendable {
    let range: ClosedRange<Double>
    let knee: Double?
    static let kneePosition = 0.25

    init(range: ClosedRange<Double>, unit: String) {
        self.range = range
        if unit == "dB", range.upperBound - range.lowerBound > 70 {
            knee = min(-30, range.upperBound - 36)
        } else {
            knee = nil
        }
    }

    func value(at position: Double) -> Double {
        let p = min(1, max(0, position))
        if p == 1 { return range.upperBound }
        guard let knee else { return range.lowerBound + p * (range.upperBound - range.lowerBound) }
        if p >= Self.kneePosition {
            return knee + (p - Self.kneePosition) / (1 - Self.kneePosition) * (range.upperBound - knee)
        }
        return range.lowerBound + p / Self.kneePosition * (knee - range.lowerBound)
    }

    func position(of value: Double) -> Double {
        let v = min(range.upperBound, max(range.lowerBound, value))
        guard let knee else { return (v - range.lowerBound) / (range.upperBound - range.lowerBound) }
        if v >= knee {
            return Self.kneePosition + (v - knee) / (range.upperBound - knee) * (1 - Self.kneePosition)
        }
        return (v - range.lowerBound) / (knee - range.lowerBound) * Self.kneePosition
    }
}
