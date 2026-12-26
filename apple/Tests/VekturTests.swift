import AVFoundation
import XCTest
@testable import VekturRack

final class VekturTests: XCTestCase {
    /// The app's starter rack makes sound through the same C interface the app uses.
    func testStarterRackPlays() throws {
        let vk = try XCTUnwrap(vk_create())
        defer { vk_destroy(vk) }
        vk_prepare(vk, 48_000)
        let model = RackModel(vk: vk)
        XCTAssertGreaterThan(model.types.count, 50)
        vk_start(vk)
        model.playing = true
        var left = [Float](repeating: 0, count: 512), right = left, peak: Float = 0
        for _ in 0..<200 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    var out: [UnsafeMutablePointer<Float>?] = [l.baseAddress, r.baseAddress]
                    vk_render(vk, nil, &out, 512)
                }
            }
            _ = vk_pump(vk)
            peak = max(peak, left.map(abs).max() ?? 0)
        }
        XCTAssertGreaterThan(peak, 0.01)
        XCTAssertLessThan(peak, 2)
    }

    /// iOS finds the plug-in, loads it as a host would, and it answers a note with sound.
    func testPlugInLoadsAndPlays() async throws {
        let wanted = AudioComponentDescription(componentType: fourCC("aumu"), componentSubType: fourCC("vvtx"),
                                               componentManufacturer: fourCC("Vktr"), componentFlags: 0, componentFlagsMask: 0)
        let manager = AVAudioUnitComponentManager.shared()
        for _ in 0..<60 where manager.components(matching: wanted).isEmpty { try await Task.sleep(nanoseconds: 500_000_000) }
        XCTAssertEqual(manager.components(matching: wanted).count, 1, "iOS did not register the plug-in")

        let unit = try await AVAudioUnit.instantiate(with: wanted, options: .loadOutOfProcess)
        let synth = try XCTUnwrap(unit as? AVAudioUnitMIDIInstrument)
        XCTAssertGreaterThan(synth.auAudioUnit.parameterTree?.allParameters.count ?? 0, 50)
        let engine = AVAudioEngine()
        let format = try XCTUnwrap(AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 2))
        try engine.enableManualRenderingMode(.offline, format: format, maximumFrameCount: 512)
        engine.attach(synth)
        engine.connect(synth, to: engine.mainMixerNode, format: format)
        try engine.start()
        synth.startNote(60, withVelocity: 100, onChannel: 0)
        let buffer = try XCTUnwrap(AVAudioPCMBuffer(pcmFormat: format, frameCapacity: 512))
        var peak: Float = 0
        for _ in 0..<100 {
            XCTAssertEqual(try engine.renderOffline(512, to: buffer), .success)
            let samples = UnsafeBufferPointer(start: buffer.floatChannelData![0], count: Int(buffer.frameLength))
            peak = max(peak, samples.map(abs).max() ?? 0)
        }
        XCTAssertGreaterThan(peak, 0.01, "The plug-in stayed silent")
        engine.stop()
    }

    private func fourCC(_ s: String) -> OSType { s.utf8.reduce(0) { $0 << 8 | OSType($1) } }
}
