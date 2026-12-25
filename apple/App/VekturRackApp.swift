import SwiftUI

@main
struct VekturRackApp: App {
    @StateObject private var host = AudioHost()
    var body: some Scene {
        WindowGroup { EngineTestView(host: host, model: RackModel(vk: host.vk)) }
    }
}
