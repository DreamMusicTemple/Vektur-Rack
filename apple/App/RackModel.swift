import Foundation

struct ParamInfo: Identifiable {
    let id: Int32
    let name: String
    let unit: String
    let range: ClosedRange<Float>
    let log: Bool
    let stepped: Bool
}

struct Port: Identifiable, Hashable {
    let device: UInt32
    let index: Int32
    let output: Bool
    let name: String
    var id: String { "\(device)-\(output)-\(index)" }
}

struct DeviceInfo: Identifiable {
    let id: UInt32
    let name: String
    let params: [ParamInfo]
    let inputs: [Port]
    let outputs: [Port]
}

/// A Swift view of the engine's rack. The engine stays the single source of truth.
final class RackModel: ObservableObject {
    private let vk: OpaquePointer
    @Published private(set) var devices: [DeviceInfo] = []
    @Published private(set) var cables: [vk_cable_info] = []
    @Published var message: String?
    @Published var playing = false { didSet { vk_set_playing(vk, playing) } }
    @Published var tempo = 120.0 { didSet { vk_set_tempo(vk, tempo) } }

    let types: [String]

    init(vk: OpaquePointer) {
        self.vk = vk
        types = (0..<vk_type_count(vk)).compactMap { vk_type_id(vk, $0).map { String(cString: $0) } }
        if vk_device_count(vk) == 0 { buildStarter() }
        refresh()
    }

    private func buildStarter() {
        let seq = vk_add(vk, "seq.step16"), synth = vk_add(vk, "test.synth"), lfo = vk_add(vk, "mod.lfo")
        let delay = vk_add(vk, "fx.delay"), out = vk_add(vk, "io.audio-out")
        _ = vk_connect(vk, seq, 0, synth, 0, nil)
        _ = vk_connect(vk, lfo, 0, synth, 1, nil)
        _ = vk_connect(vk, synth, 0, delay, 0, nil)
        _ = vk_connect(vk, delay, 0, out, 0, nil)
        let notes: [Float] = [45, 57, 45, 60, 45, 64, 57, 45, 43, 55, 43, 59, 43, 62, 55, 43]
        for (i, note) in notes.enumerated() {
            _ = vk_set_param(vk, seq, Int32(100 + i), note)
            _ = vk_set_param(vk, seq, Int32(200 + i), i % 4 == 0 ? 1 : 0.6)
        }
        vk_commit(vk)
    }

    func refresh() {
        devices = (0..<vk_device_count(vk)).map { info(vk_device_at(vk, $0)) }
        cables = (0..<vk_cable_count(vk)).compactMap {
            var c = vk_cable_info()
            return vk_cable_at(vk, $0, &c) ? c : nil
        }
    }

    private func info(_ id: UInt32) -> DeviceInfo {
        let params: [ParamInfo] = (0..<vk_param_count(vk, id)).compactMap {
            var p = vk_param_info()
            guard vk_param_at(vk, id, $0, &p) else { return nil }
            return ParamInfo(id: p.id, name: String(cString: p.name), unit: String(cString: p.unit),
                             range: p.min...p.max, log: p.curve == VK_LOG, stepped: p.curve == VK_STEPPED)
        }
        func ports(_ output: Bool) -> [Port] {
            (0..<vk_port_count(vk, id, output)).compactMap {
                var p = vk_port_info()
                guard vk_port_at(vk, id, output, $0, &p) else { return nil }
                return Port(device: id, index: $0, output: output, name: String(cString: p.name))
            }
        }
        return DeviceInfo(id: id, name: vk_device_name(vk, id).map { String(cString: $0) } ?? "", params: params,
                          inputs: ports(false), outputs: ports(true))
    }

    private func edited() {
        vk_commit(vk)
        refresh()
    }

    func add(_ type: String) {
        if vk_add(vk, type) == 0 { message = "Only one of these can be in the rack." }
        edited()
    }
    func remove(_ id: UInt32) { _ = vk_remove(vk, id); edited() }
    func disconnect(_ cable: UInt32) { _ = vk_disconnect(vk, cable); edited() }
    func connect(_ from: Port, _ to: Port) {
        if let error = vk_connect(vk, from.device, from.index, to.device, to.index, nil) { message = String(cString: error) }
        edited()
    }
    /// Free sockets this output could be patched to.
    func destinations(for from: Port) -> [Port] {
        devices.flatMap(\.inputs).filter { vk_check(vk, from.device, from.index, $0.device, $0.index) == nil }
    }
    func value(_ device: UInt32, _ param: Int32) -> Float { vk_get_param(vk, device, param) }
    func set(_ device: UInt32, _ param: Int32, _ value: Float) {
        _ = vk_set_param(vk, device, param, value)
        objectWillChange.send()
    }
    func deviceName(_ id: UInt32) -> String { devices.first { $0.id == id }?.name ?? "?" }
}
