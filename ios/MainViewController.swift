import AVFoundation
import UIKit

private struct ManifestBoard: Decodable {
    let file: String
    let title: String
    let mode: Int
    let story: Bool
}

private struct ManifestRoot: Decodable {
    let edition: String
    let boards: [ManifestBoard]
}

final class MainViewController: UIViewController {
    private let sampleRate: Double = 22050
    private let modeNames = ["Puzzle", "Challenge", "Battle", "Boss"]
    private var sim: OpaquePointer?
    private var input: OpaquePointer?
    private var boardData = Data()
    private var boardEntries: [ManifestBoard] = []
    private var boardMap: [String: Data] = [:]
    private var currentIndex = 0
    private var playing = false
    private var tickAcc: Double = 0
    private var lastFrameTime: CFTimeInterval = 0
    private var lastTouchTime: CFTimeInterval = 0
    private var displayLink: CADisplayLink?
    private var solvedStars: [String: Int] = [:]
    private var renderW = 800
    private var renderH = 450
    private var pixelBuf: [UInt32] = []

    private let imageView = UIImageView()
    private let hudLabel = UILabel()
    private let playButton = UIButton(type: .system)
    private let audioEngine = AVAudioEngine()
    private let playerNode = AVAudioPlayerNode()
    private lazy var audioFormat = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: sampleRate, channels: 1, interleaved: true)!

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor(red: 18/255, green: 24/255, blue: 52/255, alpha: 1)
        view.isMultipleTouchEnabled = true

        imageView.frame = view.bounds
        imageView.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        imageView.contentMode = .scaleAspectFit
        view.addSubview(imageView)

        setupToolbar()
        setupAudio()
        loadProgress()
        loadBoardsFromBundle()

        let scale = UIScreen.main.nativeScale
        let dpi = Float(160.0 * max(1.0, scale))
        recomputeRenderSize()
        input = ccr_input_create(Float(renderW), Float(renderH), dpi * Float(renderW) / max(1.0, Float(view.bounds.width)))

        if !boardEntries.isEmpty {
            selectBoard(0)
        }
        let link = CADisplayLink(target: self, selector: #selector(onFrame(_:)))
        link.add(to: .main, forMode: .common)
        displayLink = link
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        recomputeRenderSize()
        if let inp = input {
            let dpi = Float(160.0 * max(1.0, UIScreen.main.nativeScale))
            ccr_input_resize(inp, Float(renderW), Float(renderH), dpi * Float(renderW) / max(1.0, Float(view.bounds.width)))
        }
    }

    private func recomputeRenderSize() {
        let vw = max(1, Int(view.bounds.width))
        let vh = max(1, Int(view.bounds.height))
        let longEdge = max(vw, vh)
        if longEdge > 960 {
            let s = 960.0 / Float(longEdge)
            renderW = max(1, Int(Float(vw) * s))
            renderH = max(1, Int(Float(vh) * s))
        } else {
            renderW = vw
            renderH = vh
        }
        if pixelBuf.count != renderW * renderH {
            pixelBuf = Array(repeating: 0, count: renderW * renderH)
        }
    }

    private func setupToolbar() {
        let bar = UIStackView()
        bar.axis = .horizontal
        bar.alignment = .center
        bar.spacing = 8
        bar.backgroundColor = UIColor(red: 16/255, green: 22/255, blue: 48/255, alpha: 0.72)
        bar.isLayoutMarginsRelativeArrangement = true
        bar.layoutMargins = UIEdgeInsets(top: 6, left: 10, bottom: 6, right: 10)
        bar.translatesAutoresizingMaskIntoConstraints = false

        let levels = UIButton(type: .system)
        levels.setTitle("Levels", for: .normal)
        levels.addTarget(self, action: #selector(showPicker), for: .touchUpInside)

        let prev = UIButton(type: .system)
        prev.setTitle("<", for: .normal)
        prev.addTarget(self, action: #selector(prevBoard), for: .touchUpInside)

        let next = UIButton(type: .system)
        next.setTitle(">", for: .normal)
        next.addTarget(self, action: #selector(nextBoard), for: .touchUpInside)

        playButton.setTitle("Play", for: .normal)
        playButton.addTarget(self, action: #selector(togglePlay), for: .touchUpInside)

        let reset = UIButton(type: .system)
        reset.setTitle("Reset", for: .normal)
        reset.addTarget(self, action: #selector(resetKeepArrows), for: .touchUpInside)

        let clear = UIButton(type: .system)
        clear.setTitle("Clear", for: .normal)
        clear.addTarget(self, action: #selector(resetClearArrows), for: .touchUpInside)

        hudLabel.textColor = .white
        hudLabel.font = .monospacedSystemFont(ofSize: 12, weight: .medium)
        hudLabel.lineBreakMode = .byTruncatingTail

        for v in [levels, prev, next, playButton, reset, clear, hudLabel] {
            bar.addArrangedSubview(v)
        }
        view.addSubview(bar)
        NSLayoutConstraint.activate([
            bar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            bar.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            bar.topAnchor.constraint(equalTo: view.safeAreaLayoutGuide.topAnchor),
        ])
    }

    private func setupAudio() {
        audioEngine.attach(playerNode)
        audioEngine.connect(playerNode, to: audioEngine.mainMixerNode, format: audioFormat)
        try? audioEngine.start()
        playerNode.play()
    }

    private func playEvents() {
        guard let sim = sim else { return }
        let mask = ccr_sim_consume_events(sim)
        if mask == 0 { return }
        let maxFrames = UInt32(sampleRate * 0.3)
        var pcm = [Int16](repeating: 0, count: Int(maxFrames))
        let count = pcm.withUnsafeMutableBufferPointer { ptr -> UInt32 in
            ccr_audio_synth(mask, ptr.baseAddress, maxFrames, UInt32(sampleRate))
        }
        guard count > 0, let buffer = AVAudioPCMBuffer(pcmFormat: audioFormat, frameCapacity: AVAudioFrameCount(count)) else { return }
        buffer.frameLength = AVAudioFrameCount(count)
        if let dst = buffer.int16ChannelData?[0] {
            pcm.withUnsafeBufferPointer { src in
                dst.update(from: src.baseAddress!, count: Int(count))
            }
        }
        playerNode.scheduleBuffer(buffer, completionHandler: nil)
    }

    private func progressURL() -> URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("progress.json")
    }

    private func loadProgress() {
        guard let data = try? Data(contentsOf: progressURL()),
              let decoded = try? JSONDecoder().decode([String: Int].self, from: data) else { return }
        solvedStars = decoded
    }

    private func saveStar(_ file: String, _ stars: Int) {
        if stars <= (solvedStars[file] ?? 0) { return }
        solvedStars[file] = stars
        if let data = try? JSONEncoder().encode(solvedStars) {
            try? data.write(to: progressURL())
        }
    }

    private func loadBoardsFromBundle() {
        // Expect unpacked CCR2 .board files + manifest.json in Bundle.main/boards/
        guard let dir = Bundle.main.resourceURL?.appendingPathComponent("boards") else { return }
        let mfURL = dir.appendingPathComponent("manifest.json")
        guard let mfData = try? Data(contentsOf: mfURL),
              let mf = try? JSONDecoder().decode(ManifestRoot.self, from: mfData) else { return }
        boardEntries = mf.boards
        for entry in mf.boards {
            let f = dir.appendingPathComponent(entry.file)
            if let d = try? Data(contentsOf: f) {
                boardMap[entry.file] = d
            }
        }
    }

    private func selectBoard(_ idx: Int) {
        guard !boardEntries.isEmpty else { return }
        currentIndex = ((idx % boardEntries.count) + boardEntries.count) % boardEntries.count
        let entry = boardEntries[currentIndex]
        guard let data = boardMap[entry.file] else { return }
        boardData = data
        if let old = sim { ccr_sim_destroy(old) }
        sim = data.withUnsafeBytes { ccr_sim_create($0.baseAddress, data.count) }
        if let inp = input { ccr_input_reset(inp) }
        playing = false
        tickAcc = 0
        playButton.setTitle("Play", for: .normal)
        updateHUD()
    }

    @objc private func prevBoard() { selectBoard(currentIndex - 1) }
    @objc private func nextBoard() { selectBoard(currentIndex + 1) }
    @objc private func togglePlay() {
        playing.toggle()
        playButton.setTitle(playing ? "Pause" : "Play", for: .normal)
    }
    @objc private func resetKeepArrows() { reset(clear: false) }
    @objc private func resetClearArrows() { reset(clear: true) }

    private func reset(clear: Bool) {
        playing = false
        tickAcc = 0
        playButton.setTitle("Play", for: .normal)
        guard let sim = sim else { return }
        boardData.withUnsafeBytes { _ = ccr_sim_reset(sim, $0.baseAddress, boardData.count, clear) }
        updateHUD()
    }

    @objc private func showPicker() {
        let alert = UIAlertController(title: "Levels (\(boardEntries.count))", message: nil, preferredStyle: .actionSheet)
        for (i, entry) in boardEntries.prefix(60).enumerated() {
            let st = String(repeating: "★", count: solvedStars[entry.file] ?? 0)
            let mode = (0..<modeNames.count).contains(entry.mode) ? modeNames[entry.mode] : "Level"
            alert.addAction(UIAlertAction(title: "\(st) \(entry.title) [\(mode)]", style: .default) { _ in
                self.selectBoard(i)
            })
        }
        alert.addAction(UIAlertAction(title: "Close", style: .cancel))
        if let pop = alert.popoverPresentationController {
            pop.sourceView = view
            pop.sourceRect = CGRect(x: 40, y: 40, width: 1, height: 1)
        }
        present(alert, animated: true)
    }

    private func forwardTouches(_ allTouches: Set<UITouch>, phaseFor: (UITouch) -> Int32) {
        guard let inp = input else { return }
        let now = CACurrentMediaTime()
        let dt = Float(lastTouchTime == 0 ? 0.016 : min(0.1, now - lastTouchTime))
        lastTouchTime = now
        let sx = Float(renderW) / max(1.0, Float(view.bounds.width))
        let sy = Float(renderH) / max(1.0, Float(view.bounds.height))
        var pts: [CcrTouchPoint] = []
        for t in allTouches {
            let p = t.location(in: view)
            let pr = t.maximumPossibleForce > 0 ? Float(t.force / t.maximumPossibleForce) : 1.0
            pts.append(CcrTouchPoint(id: Int32(truncatingIfNeeded: ObjectIdentifier(t).hashValue),
                                     x: Float(p.x) * sx, y: Float(p.y) * sy, phase: phaseFor(t), pressure: pr))
        }
        var act = CcrInputAction()
        boardData.withUnsafeBytes { bptr in
            pts.withUnsafeBufferPointer { pptr in
                _ = ccr_input_touch(inp, bptr.baseAddress, boardData.count, pptr.baseAddress, UInt32(pptr.count), dt, &act)
            }
        }
        if let sim = sim {
            if act.kind == 1 { _ = ccr_sim_place_arrow(sim, act.node_id, act.exit_dir) }
            else if act.kind == 2 { _ = ccr_sim_remove_arrow(sim, act.node_id) }
            playEvents()
        }
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        let all = event?.allTouches ?? touches
        forwardTouches(all) { touches.contains($0) ? 0 : 2 }
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        forwardTouches(event?.allTouches ?? touches) { _ in 1 }
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        let all = event?.allTouches ?? touches
        forwardTouches(all) { touches.contains($0) ? 3 : 2 }
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        forwardTouches(event?.allTouches ?? touches) { _ in 4 }
    }

    private func updateHUD() {
        guard let sim = sim, !boardEntries.isEmpty else { return }
        var st = SimStatus()
        var ex = SimExtraStatus()
        _ = ccr_sim_status(sim, &st)
        _ = ccr_sim_extra_status(sim, &ex)
        let entry = boardEntries[currentIndex]
        if st.outcome == 1 {
            saveStar(entry.file, Int(ex.stars))
            playing = false
            playButton.setTitle("Play", for: .normal)
        }
        let stars = String(repeating: "★", count: solvedStars[entry.file] ?? 0)
        let state = st.outcome == 1 ? "WIN!" : (st.outcome == -1 ? "FAIL" : (playing ? "RUN" : "EDIT"))
        hudLabel.text = "\(stars) \(entry.title) | \(state) | T:\(st.tick) R:\(st.rescued_chuchus) D:\(st.dead_chuchus) B:\(ex.bonuses_collected)/\(ex.bonuses_total)"
    }

    @objc private func onFrame(_ link: CADisplayLink) {
        let now = link.timestamp
        let dt = lastFrameTime == 0 ? 0.016 : min(0.1, now - lastFrameTime)
        lastFrameTime = now
        if let inp = input {
            boardData.withUnsafeBytes { bptr in
                _ = ccr_input_touch(inp, bptr.baseAddress, boardData.count, nil, 0, Float(dt), nil)
            }
        }
        if playing, let sim = sim {
            tickAcc += dt
            if tickAcc >= 0.25 {
                tickAcc -= 0.25
                _ = ccr_sim_step(sim, 1)
                playEvents()
                updateHUD()
            }
        }
        guard let sim = sim, let inp = input else { return }
        var ist = CcrInputState()
        _ = ccr_input_state(inp, &ist)
        let interp: Float = playing ? Float(min(1.0, tickAcc / 0.25)) : 1.0
        let ok = boardData.withUnsafeBytes { bptr in
            pixelBuf.withUnsafeMutableBufferPointer { pptr in
                ccr_sim_render_ex(sim, bptr.baseAddress, boardData.count, pptr.baseAddress,
                                  UInt32(renderW), UInt32(renderH), ist.yaw, ist.pitch, ist.zoom,
                                  ist.selected_tile, ist.preview_dir, interp)
            }
        }
        if ok, let provider = CGDataProvider(data: Data(bytes: pixelBuf, count: pixelBuf.count * 4) as CFData),
           let cg = CGImage(width: renderW, height: renderH, bitsPerComponent: 8, bitsPerPixel: 32,
                            bytesPerRow: renderW * 4, space: CGColorSpaceCreateDeviceRGB(),
                            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                            provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent) {
            imageView.image = UIImage(cgImage: cg)
        }
    }

    deinit {
        displayLink?.invalidate()
        if let s = sim { ccr_sim_destroy(s) }
        if let i = input { ccr_input_destroy(i) }
    }
}
