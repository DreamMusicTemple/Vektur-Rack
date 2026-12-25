import AVFoundation

/// Owns the engine and the audio session. Main thread, except the render closure.
final class AudioHost: ObservableObject {
    let vk: OpaquePointer
    @Published private(set) var running = false
    @Published private(set) var problem: String?

    private let av = AVAudioEngine()
    private var source: AVAudioSourceNode?
    private let channels = UnsafeMutablePointer<UnsafeMutablePointer<Float>?>.allocate(capacity: 2)
    private var pump: Timer?
    private var wantsToRun = false

    init() {
        vk = vk_create()
        channels.initialize(repeating: nil, count: 2)
        let center = NotificationCenter.default
        center.addObserver(self, selector: #selector(interrupted(_:)), name: AVAudioSession.interruptionNotification, object: nil)
        center.addObserver(self, selector: #selector(configurationChanged), name: .AVAudioEngineConfigurationChange, object: av)
        center.addObserver(self, selector: #selector(servicesReset), name: AVAudioSession.mediaServicesWereResetNotification, object: nil)
        // Publishes graph edits and frees retired graphs.
        pump = Timer.scheduledTimer(withTimeInterval: 1.0 / 60.0, repeats: true) { [vk] _ in _ = vk_pump(vk) }
    }

    deinit {
        pump?.invalidate()
        av.stop()
        vk_destroy(vk)
        channels.deallocate()
    }

    func start() {
        wantsToRun = true
        halt()
        do {
            let session = AVAudioSession.sharedInstance()
            try session.setCategory(.playback, options: [.mixWithOthers])
            try session.setPreferredIOBufferDuration(0.005)
            try session.setActive(true)
            let rate = session.sampleRate
            guard let format = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else { return }
            vk_prepare(vk, rate)
            vk_start(vk)
            let engine = vk, out = channels
            let node = AVAudioSourceNode(format: format) { _, _, frames, list in
                let buffers = UnsafeMutableAudioBufferListPointer(list)
                guard buffers.count == 2 else { return noErr }
                out[0] = buffers[0].mData?.assumingMemoryBound(to: Float.self)
                out[1] = buffers[1].mData?.assumingMemoryBound(to: Float.self)
                vk_render(engine, nil, out, Int32(frames))
                return noErr
            }
            source = node
            av.attach(node)
            av.connect(node, to: av.mainMixerNode, format: format)
            try av.start()
            running = true
            problem = nil
        } catch {
            halt()
            problem = error.localizedDescription
        }
    }

    func stop() {
        wantsToRun = false
        halt()
    }

    private func halt() {
        av.stop()  // returns once the render callback has finished
        if let node = source { av.detach(node) }
        source = nil
        vk_stop(vk)
        running = false
    }

    @objc private func interrupted(_ note: Notification) {
        guard let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt,
              let type = AVAudioSession.InterruptionType(rawValue: raw) else { return }
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            if type == .began { self.halt() } else if self.wantsToRun { self.start() }
        }
    }

    @objc private func configurationChanged() { restart() }
    @objc private func servicesReset() { restart() }
    private func restart() {
        DispatchQueue.main.async { [weak self] in
            guard let self, self.wantsToRun else { return }
            self.start()
        }
    }
}
