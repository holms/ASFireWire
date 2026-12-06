import Foundation
import Testing
@testable import ASFW

/// The matrix mixer is derived from the published topology. Fixtures: a
/// two-submix document in the shape the FF800 publishes (FirefaceMixerModel.hpp),
/// and the Apogee Duet document from ControlConsoleLayoutTests.
struct MatrixMixerLayoutTests {
    /// Two stereo submixes of four sources each: analog 1 (a one-port input
    /// endpoint), S/PDIF L (a digital input block), two host playback channels.
    /// The submix outputs reach the outputs through a channel-preserving
    /// "Output Volume" processor that carries the volumes.
    static let ff800Shape = Data(#"""
    {"schema":"asfw.controls.v1","guid":"0x000a3500efafcd8a","family":"rme","revision":1,"sequence":0,
     "nodes":[
      {"id":11,"name":"Analog Input 1","kind":"endpoint","host":false},
      {"id":42,"name":"Digital Inputs","kind":"endpoint","host":false},
      {"id":43,"name":"Host Playback","kind":"endpoint","host":true},
      {"id":100,"name":"Mix Analog 1 / Analog 2","kind":"mixer","inputs":[10,11,12,13],"outputs":[14,15],
       "crosspoints":[{"id":1,"in":10,"out":14},{"id":2,"in":11,"out":14},{"id":3,"in":12,"out":14},{"id":4,"in":13,"out":14},
                      {"id":65,"in":10,"out":15},{"id":66,"in":11,"out":15},{"id":67,"in":12,"out":15},{"id":68,"in":13,"out":15}]},
      {"id":101,"name":"Mix Analog 3 / Analog 4","kind":"mixer","inputs":[20,21,22,23],"outputs":[24,25],
       "crosspoints":[{"id":129,"in":20,"out":24},{"id":130,"in":21,"out":24},{"id":131,"in":22,"out":24},{"id":132,"in":23,"out":24},
                      {"id":193,"in":20,"out":25},{"id":194,"in":21,"out":25},{"id":195,"in":22,"out":25},{"id":196,"in":23,"out":25}]},
      {"id":40,"name":"Output Volume","kind":"processor","inputs":[30,32,34,36],"outputs":[31,33,35,37]},
      {"id":41,"name":"Outputs","kind":"endpoint","host":false}],
     "ports":[
      {"id":1,"owner":11,"direction":"out","channels":1,"name":"In","signalKind":1,"signalIndex":1},
      {"id":2,"owner":42,"direction":"out","channels":1,"name":"SPDIF L","signalKind":5,"signalIndex":1},
      {"id":3,"owner":42,"direction":"out","channels":1,"name":"SPDIF R","signalKind":5,"signalIndex":2},
      {"id":4,"owner":43,"direction":"out","channels":1,"name":"Analog 1","signalKind":8,"signalIndex":1},
      {"id":5,"owner":43,"direction":"out","channels":1,"name":"Analog 2","signalKind":8,"signalIndex":2},
      {"id":10,"owner":100,"direction":"in","channels":1,"name":"Analog 1"},
      {"id":11,"owner":100,"direction":"in","channels":1,"name":"SPDIF L"},
      {"id":12,"owner":100,"direction":"in","channels":1,"name":"Play Analog 1"},
      {"id":13,"owner":100,"direction":"in","channels":1,"name":"Play Analog 2"},
      {"id":14,"owner":100,"direction":"out","channels":1,"name":"L"},
      {"id":15,"owner":100,"direction":"out","channels":1,"name":"R"},
      {"id":20,"owner":101,"direction":"in","channels":1,"name":"Analog 1"},
      {"id":21,"owner":101,"direction":"in","channels":1,"name":"SPDIF L"},
      {"id":22,"owner":101,"direction":"in","channels":1,"name":"Play Analog 1"},
      {"id":23,"owner":101,"direction":"in","channels":1,"name":"Play Analog 2"},
      {"id":24,"owner":101,"direction":"out","channels":1,"name":"L"},
      {"id":25,"owner":101,"direction":"out","channels":1,"name":"R"},
      {"id":30,"owner":40,"direction":"in","channels":1,"name":"In"},
      {"id":31,"owner":40,"direction":"out","channels":1,"name":"Out"},
      {"id":32,"owner":40,"direction":"in","channels":1,"name":"In"},
      {"id":33,"owner":40,"direction":"out","channels":1,"name":"Out"},
      {"id":34,"owner":40,"direction":"in","channels":1,"name":"In"},
      {"id":35,"owner":40,"direction":"out","channels":1,"name":"Out"},
      {"id":36,"owner":40,"direction":"in","channels":1,"name":"In"},
      {"id":37,"owner":40,"direction":"out","channels":1,"name":"Out"},
      {"id":50,"owner":41,"direction":"in","channels":1,"name":"Analog 1","signalKind":1,"signalIndex":1},
      {"id":51,"owner":41,"direction":"in","channels":1,"name":"Analog 2","signalKind":1,"signalIndex":2},
      {"id":52,"owner":41,"direction":"in","channels":1,"name":"Analog 3","signalKind":1,"signalIndex":3},
      {"id":53,"owner":41,"direction":"in","channels":1,"name":"Analog 4","signalKind":1,"signalIndex":4}],
     "fixedLinks":[[1,10],[2,11],[4,12],[5,13],[1,20],[2,21],[4,22],[5,23],
                   [14,30],[15,32],[24,34],[25,36],[31,50],[33,51],[35,52],[37,53]],
     "parameters":[
      {"id":1001,"name":"Analog 1 → Analog 1","semantic":"level","target":{"crosspoint":1},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1002,"name":"SPDIF L → Analog 1","semantic":"level","target":{"crosspoint":2},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1003,"name":"Play Analog 1 → Analog 1","semantic":"level","target":{"crosspoint":3},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":0},
      {"id":1004,"name":"Play Analog 2 → Analog 1","semantic":"level","target":{"crosspoint":4},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1065,"name":"Analog 1 → Analog 2","semantic":"level","target":{"crosspoint":65},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1066,"name":"SPDIF L → Analog 2","semantic":"level","target":{"crosspoint":66},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1067,"name":"Play Analog 1 → Analog 2","semantic":"level","target":{"crosspoint":67},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1068,"name":"Play Analog 2 → Analog 2","semantic":"level","target":{"crosspoint":68},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":0},
      {"id":1129,"name":"Analog 1 → Analog 3","semantic":"level","target":{"crosspoint":129},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1130,"name":"SPDIF L → Analog 3","semantic":"level","target":{"crosspoint":130},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1131,"name":"Play Analog 1 → Analog 3","semantic":"level","target":{"crosspoint":131},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1132,"name":"Play Analog 2 → Analog 3","semantic":"level","target":{"crosspoint":132},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1193,"name":"Analog 1 → Analog 4","semantic":"level","target":{"crosspoint":193},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1194,"name":"SPDIF L → Analog 4","semantic":"level","target":{"crosspoint":194},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1195,"name":"Play Analog 1 → Analog 4","semantic":"level","target":{"crosspoint":195},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":1196,"name":"Play Analog 2 → Analog 4","semantic":"level","target":{"crosspoint":196},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-90},
      {"id":2000,"name":"Output Analog 1","semantic":"level","target":{"port":31},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":0},
      {"id":2001,"name":"Output Analog 2","semantic":"level","target":{"port":33},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":-6},
      {"id":2002,"name":"Output Analog 3","semantic":"level","target":{"port":35},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":0},
      {"id":2003,"name":"Output Analog 4","semantic":"level","target":{"port":37},"domain":{"kind":"scalar","min":-90,"max":6.02,"unit":"dB"},"value":0}]}
    """#.utf8)

    @Test func eachStereoMixerIsASubmixWithInputsPlaybackAndVolumes() throws {
        let layout = try #require(MatrixMixerLayout(try ControlSnapshot.decode(Self.ff800Shape)))
        #expect(layout.submixes.map(\.title) == ["Mix Analog 1 / Analog 2", "Mix Analog 3 / Analog 4"])
        let first = layout.submixes[0]
        #expect(first.inputs.map(\.title) == ["Analog 1", "SPDIF L"])
        #expect(first.playback.map(\.title) == ["Analog 1", "Analog 2"])
        #expect(first.inputs.map(\.left) == [1001, 1002])
        #expect(first.inputs.map(\.right) == [1065, 1066])
        #expect(first.playback.map(\.left) == [1003, 1004])
        #expect(first.playback.map(\.right) == [1067, 1068])
        #expect(first.volumes == [2000, 2001])
        #expect(layout.submixes[1].volumes == [2002, 2003])
        // The same source keeps its mixer port id per submix and its title across submixes.
        #expect(layout.submixes[1].inputs.map(\.title) == first.inputs.map(\.title))
    }

    @Test func duetMonitorMixerNumbersRepeatedNamesAndHasNoVolume() throws {
        let layout = try #require(MatrixMixerLayout(try ControlSnapshot.decode(ControlConsoleLayoutTests.duet)))
        try #require(layout.submixes.count == 1)
        let mix = layout.submixes[0]
        #expect(mix.title == "Monitor Mixer")
        #expect(mix.inputs.map(\.title) == ["Analog 1", "Analog 2"])
        #expect(mix.playback.map(\.title) == ["Playback 1", "Playback 2"])
        #expect(mix.inputs.map(\.left) == [1146421760, 1146421761])
        #expect(mix.inputs.map(\.right) == [1146421764, 1146421765])
        #expect(mix.volumes.isEmpty)  // its output goes through a router, not a volume stage
    }

    @Test func aSnapshotWithoutAStereoMixerHasNoLayout() throws {
        #expect(MatrixMixerLayout(try ControlSnapshot.decode(ControlConsoleLayoutTests.avcFeature)) == nil)
    }

    static let decibels = SendScale(ControlScalarDomain(min: -90, max: 6.02, step: nil, unit: "dB"))
    static let linear = SendScale(ControlScalarDomain(min: 0, max: 16383, step: 1, unit: "generic"))

    @Test func levelAndPanComeFromTheLouderSendAndTheRatio() {
        let centre = StereoSend(left: -6, right: -6, scale: Self.decibels)
        #expect(abs(centre.level + 6) < 1e-9)
        #expect(abs(centre.pan) < 1e-9)
        let left = StereoSend(left: 0, right: -90, scale: Self.decibels)
        #expect(abs(left.level) < 1e-9 && left.pan == -1)
        let right = StereoSend(left: -90, right: 0, scale: Self.decibels)
        #expect(right.pan == 1)
        let silent = StereoSend(left: -90, right: -90, scale: Self.decibels)
        #expect(silent.level == -90 && silent.pan == 0)
        // Half the gain on the right (-6.02 dB) is half way to the left.
        let half = StereoSend(left: 0, right: 20 * log10(0.5), scale: Self.decibels)
        #expect(abs(half.pan + 0.5) < 1e-9)
    }

    @Test func sendsRoundTripThroughLevelAndPan() {
        for (left, right) in [(0.0, -90.0), (-12.0, -3.0), (6.02, 6.02), (-89.0, -40.0), (-90.0, -90.0)] {
            let sends = StereoSend(left: left, right: right, scale: Self.decibels).sends(Self.decibels)
            #expect(abs(sends.left - left) < 1e-6, "\(left) \(right)")
            #expect(abs(sends.right - right) < 1e-6, "\(left) \(right)")
        }
        for (left, right) in [(16383.0, 0.0), (8192.0, 4096.0), (0.0, 0.0), (100.0, 16000.0)] {
            let sends = StereoSend(left: left, right: right, scale: Self.linear).sends(Self.linear)
            #expect(abs(sends.left - left) < 1e-6 && abs(sends.right - right) < 1e-6, "\(left) \(right)")
        }
    }

    @Test func panningTurnsDownOnlyTheFarSide() {
        let sends = StereoSend(level: 0, pan: 0.5).sends(Self.decibels)
        #expect(abs(sends.left - 20 * log10(0.5)) < 1e-9)
        #expect(abs(sends.right) < 1e-9)
        let hardLeft = StereoSend(level: -10, pan: -1).sends(Self.decibels)
        #expect(abs(hardLeft.left + 10) < 1e-9 && hardLeft.right == -90)
        let silent = StereoSend(level: -90, pan: 0.3).sends(Self.decibels)
        #expect(silent.left == -90 && silent.right == -90)
    }

    @Test func wideDecibelFadersHaveAnAudioTaper() {
        let taper = MixerFaderTaper(range: -90...6.02, unit: "dB")
        #expect(taper.value(at: 0) == -90)
        #expect(taper.value(at: 1) == 6.02)
        #expect(taper.value(at: 0.25) == -30)
        // 0 dB sits most of the way up, where it can be set precisely.
        #expect(taper.position(of: 0) > 0.8)
        for position in stride(from: 0.0, through: 1.0, by: 0.05) {
            #expect(abs(taper.position(of: taper.value(at: position)) - position) < 1e-9)
        }
        let narrow = MixerFaderTaper(range: -64...0, unit: "dB")
        #expect(narrow.value(at: 0.5) == -32)
        let generic = MixerFaderTaper(range: 0...16383, unit: "generic")
        #expect(generic.position(of: 16383) == 1)
    }
}
