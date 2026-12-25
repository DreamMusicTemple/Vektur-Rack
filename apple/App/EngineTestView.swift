import SwiftUI

/// Phase 1 engineering screen: every engine feature, with plain controls.
/// The hardware-style rack replaces this in Phase 2.
struct EngineTestView: View {
    @ObservedObject var host: AudioHost
    @StateObject var model: RackModel
    @State private var rear = false

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Toggle("Audio", isOn: Binding(get: { host.running }, set: { $0 ? host.start() : host.stop() }))
                    Toggle("Play", isOn: $model.playing)
                    HStack {
                        Text("\(Int(model.tempo)) BPM").monospacedDigit()
                        Slider(value: $model.tempo, in: 40...240)
                    }
                    if let problem = host.problem { Text(problem).foregroundStyle(.red) }
                }
                ForEach(model.devices) { device in
                    Section(device.name) {
                        if rear { RearPanel(model: model, device: device) } else { FrontPanel(model: model, device: device) }
                        Button("Remove device", role: .destructive) { model.remove(device.id) }
                    }
                }
            }
            .navigationTitle("Engine test")
            .toolbar {
                Button(rear ? "Front" : "Rear") { withAnimation { rear.toggle() } }
                Menu("Add") { ForEach(model.types, id: \.self) { type in Button(type) { model.add(type) } } }
            }
            .alert("Vektur", isPresented: Binding(get: { model.message != nil }, set: { if !$0 { model.message = nil } })) {
                Button("OK", role: .cancel) {}
            } message: { Text(model.message ?? "") }
        }
    }
}

private struct FrontPanel: View {
    @ObservedObject var model: RackModel
    let device: DeviceInfo

    var body: some View {
        ForEach(device.params) { p in
            let value = model.value(device.id, p.id)
            VStack(alignment: .leading) {
                Text("\(p.name): \(value, format: .number.precision(.significantDigits(3))) \(p.unit)").monospacedDigit()
                Slider(value: Binding(get: { position(value, p) }, set: { model.set(device.id, p.id, real($0, p)) }), in: 0...1)
                    .accessibilityLabel(p.name)
            }
        }
    }
    private func position(_ v: Float, _ p: ParamInfo) -> Float {
        let (lo, hi) = (p.range.lowerBound, p.range.upperBound)
        return p.log ? log(v / lo) / log(hi / lo) : (v - lo) / (hi - lo)
    }
    private func real(_ x: Float, _ p: ParamInfo) -> Float {
        let (lo, hi) = (p.range.lowerBound, p.range.upperBound)
        return p.log ? lo * pow(hi / lo, x) : lo + x * (hi - lo)
    }
}

private struct RearPanel: View {
    @ObservedObject var model: RackModel
    let device: DeviceInfo

    var body: some View {
        ForEach(device.inputs) { port in
            let cable = model.cables.first { $0.to == device.id && $0.in_port == port.index }
            LabeledContent("In: \(port.name)", value: cable.map { "from \(model.deviceName($0.from))\($0.feedback ? " (loop)" : "")" } ?? "empty")
        }
        ForEach(device.outputs) { port in
            if let cable = model.cables.first(where: { $0.from == device.id && $0.out_port == port.index }) {
                Button("Out: \(port.name), unplug from \(model.deviceName(cable.to))") { model.disconnect(cable.id) }
            } else {
                Menu("Out: \(port.name), connect to…") {
                    ForEach(model.destinations(for: port)) { to in
                        Button("\(model.deviceName(to.device)): \(to.name)") { model.connect(port, to) }
                    }
                }
            }
        }
    }
}
