import SwiftUI
import AppKit
import UniformTypeIdentifiers

@main
struct OutbreakCompilerApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var appDelegate

    var body: some Scene {
        WindowGroup("RE: Outbreak — Mac App Compiler") {
            ContentView()
                .frame(minWidth: 560, idealWidth: 580, maxWidth: 680, minHeight: 620, idealHeight: 720)
        }
        .windowResizability(.contentSize)
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        true
    }
}

enum ResolutionOption: Int, CaseIterable, Identifiable {
    case x1 = 1
    case x2 = 2
    case x4 = 4
    var id: Int { rawValue }
    var label: String {
        switch self {
        case .x1: return "1× Native (480p)"
        case .x2: return "2× HD (960p)"
        case .x4: return "4× Ultra (4K)"
        }
    }
}

enum PostAAOption: String, CaseIterable, Identifiable {
    case smaa = "smaa"
    case fxaa = "fxaa"
    case none = "none"
    var id: String { rawValue }
    var label: String {
        switch self {
        case .smaa: return "SMAA (Crisp)"
        case .fxaa: return "FXAA (Soft)"
        case .none: return "Off"
        }
    }
}

@MainActor
final class CompilerViewModel: ObservableObject {
    @Published var file1ISO: URL?
    @Published var file2ISO: URL?
    @Published var outputDir: URL

    @Published var resolution: ResolutionOption = .x4
    @Published var postAA: PostAAOption = .smaa
    @Published var linearFilter: Bool = true
    @Published var fullscreen: Bool = true
    @Published var modernControls: Bool = false
    @Published var embedISO: Bool = true
    @Published var autoInstallDeps: Bool = true

    @Published var isBuilding: Bool = false
    @Published var statusMessage: String = ""
    @Published var errorMessage: String?
    @Published var builtApps: [URL] = []
    @Published var logText: String = ""
    @Published var showLog: Bool = false

    private var currentProcess: Process?
    private var cancelled: Bool = false

    let repoRoot: URL

    init() {
        let envRoot = ProcessInfo.processInfo.environment["REO_REPO_ROOT"]
        let plistRoot = Bundle.main.infoDictionary?["REORepoRoot"] as? String
        let resolved = envRoot ?? plistRoot ?? FileManager.default.currentDirectoryPath
        self.repoRoot = URL(fileURLWithPath: resolved)
        let systemApps = URL(fileURLWithPath: "/Applications")
        if FileManager.default.isWritableFile(atPath: systemApps.path) {
            self.outputDir = systemApps
        } else {
            let userApps = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Applications")
            try? FileManager.default.createDirectory(at: userApps, withIntermediateDirectories: true)
            self.outputDir = userApps
        }
    }

    var selectedCount: Int {
        (file1ISO != nil ? 1 : 0) + (file2ISO != nil ? 1 : 0)
    }

    var buildButtonTitle: String {
        selectedCount > 1 ? "Build Both Mac Apps" : "Build Mac App"
    }

    func pickISO(forFile2: Bool) {
        let panel = NSOpenPanel()
        panel.title = forFile2 ? "Select Resident Evil Outbreak File #2 ISO" : "Select Resident Evil Outbreak File #1 ISO"
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        if let isoType = UTType(filenameExtension: "iso") {
            panel.allowedContentTypes = [isoType]
        }
        if panel.runModal() == .OK, let url = panel.url {
            if forFile2 {
                file2ISO = url
            } else {
                file1ISO = url
            }
        }
    }

    func pickOutputDir() {
        let panel = NSOpenPanel()
        panel.title = "Choose Destination Folder for .app Bundle(s)"
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.canCreateDirectories = true
        panel.allowsMultipleSelection = false
        panel.directoryURL = outputDir
        if panel.runModal() == .OK, let url = panel.url {
            outputDir = url
        }
    }

    func startBuild() {
        var queue: [(label: String, iso: URL, appName: String)] = []
        if let iso1 = file1ISO {
            queue.append(("File #1", iso1, "Resident Evil Outbreak.app"))
        }
        if let iso2 = file2ISO {
            queue.append(("File #2", iso2, "Resident Evil Outbreak - File #2.app"))
        }
        guard !queue.isEmpty else { return }

        isBuilding = true
        cancelled = false
        errorMessage = nil
        builtApps = []
        logText = ""
        showLog = true

        let scriptURL = repoRoot.appendingPathComponent("make_mac_app.py")
        let resValue = String(resolution.rawValue)
        let aaValue = postAA.rawValue
        let useLinear = linearFilter
        let useFullscreen = fullscreen
        let useModern = modernControls
        let useEmbed = embedISO
        let useInstallDeps = autoInstallDeps
        let outDir = outputDir
        let rootDir = repoRoot

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            var produced: [URL] = []

            for (index, item) in queue.enumerated() {
                let stepPrefix = queue.count > 1 ? "[\(index + 1)/\(queue.count)] " : ""
                DispatchQueue.main.async {
                    self.statusMessage = "\(stepPrefix)Compiling \(item.label)…"
                    self.logText += "=== Starting \(item.label): \(item.iso.lastPathComponent) ===\n"
                }

                var args = [
                    scriptURL.path,
                    item.iso.path,
                    "--resolution", resValue,
                    "--post-aa", aaValue,
                    "--output-dir", outDir.path,
                ]
                if !useLinear { args.append("--no-linear-filter") }
                if !useFullscreen { args.append("--windowed") }
                if useModern { args.append("--modern-controls") }
                if !useEmbed { args.append("--link-iso") }
                if useInstallDeps { args.append("--install-deps") }

                let process = Process()
                process.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
                process.arguments = args
                process.currentDirectoryURL = rootDir

                var env = ProcessInfo.processInfo.environment
                let extraPaths = "/opt/homebrew/bin:/usr/local/bin"
                env["PATH"] = extraPaths + ":" + (env["PATH"] ?? "/usr/bin:/bin")
                env["PYTHONUNBUFFERED"] = "1"
                process.environment = env

                let pipe = Pipe()
                process.standardOutput = pipe
                process.standardError = pipe

                pipe.fileHandleForReading.readabilityHandler = { handle in
                    let data = handle.availableData
                    guard !data.isEmpty, let chunk = String(data: data, encoding: .utf8) else { return }
                    DispatchQueue.main.async {
                        self.logText += chunk
                    }
                }

                DispatchQueue.main.async {
                    self.currentProcess = process
                }

                do {
                    try process.run()
                    process.waitUntilExit()
                } catch {
                    pipe.fileHandleForReading.readabilityHandler = nil
                    DispatchQueue.main.async {
                        self.isBuilding = false
                        self.currentProcess = nil
                        self.errorMessage = "Failed to launch compiler: \(error.localizedDescription)"
                    }
                    return
                }

                pipe.fileHandleForReading.readabilityHandler = nil
                let exitCode = process.terminationStatus

                let wasCancelled = DispatchQueue.main.sync { self.cancelled }
                if wasCancelled {
                    DispatchQueue.main.async {
                        self.isBuilding = false
                        self.currentProcess = nil
                        self.statusMessage = "Build cancelled."
                    }
                    return
                }

                if exitCode != 0 {
                    DispatchQueue.main.async {
                        self.isBuilding = false
                        self.currentProcess = nil
                        self.errorMessage = "\(item.label) build failed (exit code \(exitCode)). Check Build Log for details."
                    }
                    return
                }

                let appURL = outDir.appendingPathComponent(item.appName)
                if FileManager.default.fileExists(atPath: appURL.path) {
                    produced.append(appURL)
                }
            }

            DispatchQueue.main.async {
                self.isBuilding = false
                self.currentProcess = nil
                self.builtApps = produced
                self.statusMessage = produced.count > 1 ? "Both Mac apps built successfully!" : "Mac app built successfully!"
            }
        }
    }

    func cancelBuild() {
        cancelled = true
        currentProcess?.terminate()
    }
}

struct ContentView: View {
    @StateObject private var model = CompilerViewModel()

    var body: some View {
        VStack(spacing: 0) {
            Form {
                Section {
                    ISORow(
                        title: "Outbreak File #1",
                        subtitle: "NTSC-U v2.00 (SLUS-20765)",
                        url: $model.file1ISO,
                        disabled: model.isBuilding,
                        onChoose: { model.pickISO(forFile2: false) }
                    )
                    ISORow(
                        title: "Outbreak File #2",
                        subtitle: "NTSC-U v1.05 (SLUS-20984)",
                        url: $model.file2ISO,
                        disabled: model.isBuilding,
                        onChoose: { model.pickISO(forFile2: true) }
                    )
                } header: {
                    Text("Game Disc Images (Select One or Both)")
                }

                Section {
                    Picker("Internal Resolution", selection: $model.resolution) {
                        ForEach(ResolutionOption.allCases) { option in
                            Text(option.label).tag(option)
                        }
                    }
                    Picker("Anti-Aliasing", selection: $model.postAA) {
                        ForEach(PostAAOption.allCases) { option in
                            Text(option.label).tag(option)
                        }
                    }
                    Toggle(isOn: $model.linearFilter) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Bilinear Smoothing")
                            Text("Smooth texture filtering (toggle in-game with F2)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    Toggle(isOn: $model.fullscreen) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Fullscreen & Apple Game Mode")
                            Text("Launch in native fullscreen space (toggle in-game with F11)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                } header: {
                    Text("Graphics & Display")
                }
                .disabled(model.isBuilding)

                Section {
                    Toggle(isOn: $model.modernControls) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Modern Controller Layout")
                            Text("Off = original PS2 controls · On = L2 Aim, L2+R2 Shoot, L3/Square Run (toggle with F3)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                } header: {
                    Text("Controls")
                }
                .disabled(model.isBuilding)

                Section {
                    LabeledContent("Save App To") {
                        HStack(spacing: 8) {
                            Text(model.outputDir.path)
                                .lineLimit(1)
                                .truncationMode(.middle)
                                .foregroundStyle(.secondary)
                            Button("Choose…") {
                                model.pickOutputDir()
                            }
                            .disabled(model.isBuilding)
                        }
                    }
                    Toggle(isOn: $model.embedISO) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Embed Disc Image in App")
                            Text("Self-contained .app bundle (turn off to symlink and save ~2–4 GB)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .disabled(model.isBuilding)

                    Toggle(isOn: $model.autoInstallDeps) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Auto-Install Build Tools")
                            Text("Install missing Homebrew packages (cmake, ninja, molten-vk) if needed")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .disabled(model.isBuilding)
                } header: {
                    Text("Output & Packaging")
                }

                if !model.logText.isEmpty || model.isBuilding {
                    Section {
                        DisclosureGroup("Build Log", isExpanded: $model.showLog) {
                            ScrollViewReader { proxy in
                                ScrollView {
                                    Text(model.logText)
                                        .font(.system(.caption, design: .monospaced))
                                        .frame(maxWidth: .infinity, alignment: .leading)
                                        .textSelection(.enabled)
                                        .id("logBottom")
                                }
                                .frame(height: 150)
                                .onChange(of: model.logText) { _, _ in
                                    proxy.scrollTo("logBottom", anchor: .bottom)
                                }
                            }
                        }
                    }
                }
            }
            .formStyle(.grouped)

            Divider()

            VStack(spacing: 10) {
                if let err = model.errorMessage {
                    HStack(spacing: 6) {
                        Image(systemName: "exclamationmark.triangle.fill")
                            .foregroundStyle(.red)
                        Text(err)
                            .font(.callout)
                            .foregroundStyle(.red)
                            .lineLimit(2)
                        Spacer()
                    }
                } else if !model.builtApps.isEmpty {
                    HStack(spacing: 8) {
                        Image(systemName: "checkmark.circle.fill")
                            .foregroundStyle(.green)
                        Text(model.statusMessage)
                            .font(.callout.weight(.medium))
                        Spacer()
                        Button("Reveal in Finder") {
                            NSWorkspace.shared.activateFileViewerSelecting(model.builtApps)
                        }
                    }
                }

                HStack {
                    if model.isBuilding {
                        ProgressView()
                            .controlSize(.small)
                        Text(model.statusMessage)
                            .font(.callout)
                            .foregroundStyle(.secondary)
                        Spacer()
                        Button("Cancel", role: .cancel) {
                            model.cancelBuild()
                        }
                    } else {
                        Text("In-game toggles: F2 Filter · F3 Controls · F4 Anti-Aliasing · F11 Fullscreen")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                        Spacer()
                        Button(model.buildButtonTitle) {
                            model.startBuild()
                        }
                        .buttonStyle(.borderedProminent)
                        .controlSize(.large)
                        .disabled(model.selectedCount == 0)
                    }
                }
            }
            .padding(.horizontal, 20)
            .padding(.vertical, 14)
            .background(.bar)
        }
    }
}

struct ISORow: View {
    let title: String
    let subtitle: String
    @Binding var url: URL?
    let disabled: Bool
    let onChoose: () -> Void
    @State private var isTargeted = false

    var body: some View {
        LabeledContent {
            HStack(spacing: 8) {
                if let url {
                    Text(url.lastPathComponent)
                        .lineLimit(1)
                        .truncationMode(.middle)
                        .foregroundStyle(.primary)
                    Button {
                        self.url = nil
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .foregroundStyle(.secondary)
                    }
                    .buttonStyle(.plain)
                    .disabled(disabled)
                } else {
                    Text("Drop .iso or choose…")
                        .foregroundStyle(.tertiary)
                }
                Button("Choose…", action: onChoose)
                    .disabled(disabled)
            }
        } label: {
            VStack(alignment: .leading, spacing: 2) {
                Text(title)
                Text(subtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }
        .padding(.vertical, 2)
        .background(
            RoundedRectangle(cornerRadius: 6)
                .strokeBorder(isTargeted ? Color.accentColor : Color.clear, lineWidth: 1.5)
        )
        .onDrop(of: [.fileURL], isTargeted: $isTargeted) { providers in
            guard !disabled, let provider = providers.first else { return false }
            provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                if let data = item as? Data,
                   let dropped = URL(dataRepresentation: data, relativeTo: nil),
                   dropped.pathExtension.lowercased() == "iso" {
                    DispatchQueue.main.async {
                        self.url = dropped
                    }
                }
            }
            return true
        }
    }
}
