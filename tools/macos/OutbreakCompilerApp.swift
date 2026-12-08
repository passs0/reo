import SwiftUI
import AppKit
import CryptoKit
import UniformTypeIdentifiers

@main
enum MainEntry {
    static func main() {
        let args = Array(CommandLine.arguments.dropFirst())
        if !args.isEmpty {
            let code = CLIRunner.run(args: args)
            exit(code)
        } else {
            OutbreakCompilerApp.main()
        }
    }
}

struct OutbreakCompilerApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var appDelegate

    var body: some Scene {
        WindowGroup("RE: Outbreak — Mac App Compiler") {
            ContentView()
                .frame(minWidth: 560, idealWidth: 580, maxWidth: 680, minHeight: 600, idealHeight: 690)
        }
        .windowResizability(.contentSize)
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        true
    }
}

// MARK: - Game Metadata & Options

struct GameProfile {
    let key: String
    let elfName: String
    let title: String
    let appName: String
    let bundleID: String
    let sha256: String
    let binaryName: String
    let localIconRel: String
}

let gameProfiles: [String: GameProfile] = [
    "file1": GameProfile(
        key: "file1",
        elfName: "SLUS_207.65",
        title: "Resident Evil Outbreak",
        appName: "Resident Evil Outbreak.app",
        bundleID: "net.ninjacornix.reo.file1",
        sha256: "06bd5fd7243144cd30cdd0c0023763a369738cb91b177b35e85f6a4782b4ca46",
        binaryName: "reo_recomp",
        localIconRel: "media/icons/file1-icon.jpg"
    ),
    "file2": GameProfile(
        key: "file2",
        elfName: "SLUS_209.84",
        title: "Resident Evil Outbreak File #2",
        appName: "Resident Evil Outbreak - File #2.app",
        bundleID: "net.ninjacornix.reo.file2",
        sha256: "5c0411a26247ef9974cd94b844ac5aecbcbf4705db543f51814aeed89da0fd8d",
        binaryName: "reo_recomp_file2",
        localIconRel: "media/icons/file2-icon.jpg"
    ),
]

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

struct BuildOptions {
    var resolution: ResolutionOption = .x4
    var postAA: PostAAOption = .smaa
    var linearFilter: Bool = true
    var fullscreen: Bool = true
    var modernControls: Bool = false
    var autoInstallDeps: Bool = true
    var cleanBuildAfter: Bool = true
    var customCover: URL? = nil
    var jobs: Int = max(1, ProcessInfo.processInfo.processorCount)
    var outputDir: URL
}

enum CompilerError: LocalizedError {
    case message(String)
    var errorDescription: String? {
        switch self {
        case .message(let text): return text
        }
    }
}

// MARK: - Native Swift Build & Packaging Engine

enum CompilerCore {
    static let requiredBrewPackages = [
        "cmake", "ninja", "glslang", "spirv-tools", "molten-vk", "vulkan-headers"
    ]

    static func resolveRepoRoot() -> URL {
        let envRoot = ProcessInfo.processInfo.environment["REO_REPO_ROOT"]
        let plistRoot = Bundle.main.infoDictionary?["REORepoRoot"] as? String
        if let root = envRoot ?? plistRoot {
            return URL(fileURLWithPath: root)
        }
        // Fallback: if running from build-macos/... or repo root
        let cwd = URL(fileURLWithPath: FileManager.default.currentDirectoryPath)
        if FileManager.default.fileExists(atPath: cwd.appendingPathComponent("tools/macos/build.py").path) {
            return cwd
        }
        let exeDir = URL(fileURLWithPath: CommandLine.arguments[0]).deletingLastPathComponent()
        var probe = exeDir
        for _ in 0..<5 {
            if FileManager.default.fileExists(atPath: probe.appendingPathComponent("tools/macos/build.py").path) {
                return probe
            }
            probe = probe.deletingLastPathComponent()
        }
        return cwd
    }

    static func defaultOutputDir() -> URL {
        let systemApps = URL(fileURLWithPath: "/Applications")
        if FileManager.default.isWritableFile(atPath: systemApps.path) {
            return systemApps
        }
        let userApps = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Applications")
        try? FileManager.default.createDirectory(at: userApps, withIntermediateDirectories: true)
        return userApps
    }

    static func sha256Hex(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    static func inspectSource(_ url: URL) throws -> (profile: GameProfile, isAppUpdate: Bool) {
        let fm = FileManager.default
        var isDir: ObjCBool = false
        guard fm.fileExists(atPath: url.path, isDirectory: &isDir) else {
            throw CompilerError.message("Source not found at: \(url.path)")
        }

        if isDir.boolValue && url.pathExtension.lowercased() == "app" {
            let dataDir = url.appendingPathComponent("Contents/Resources/data")
            guard fm.fileExists(atPath: dataDir.path) else {
                throw CompilerError.message("Game data folder not found inside \(url.lastPathComponent)")
            }
            for profile in gameProfiles.values {
                let elfURL = dataDir.appendingPathComponent(profile.elfName)
                if fm.fileExists(atPath: elfURL.path) {
                    let elfData = try Data(contentsOf: elfURL)
                    let hash = sha256Hex(elfData)
                    guard hash == profile.sha256 else {
                        throw CompilerError.message("Found \(profile.title) (\(profile.elfName)), but SHA-256 hash does not match.")
                    }
                    return (profile, true)
                }
            }
            throw CompilerError.message("Could not find Outbreak File #1 (SLUS_207.65) or File #2 (SLUS_209.84) inside \(url.lastPathComponent)")
        }

        // ISO9660 inspection in native Swift
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        let sectorSize = 2048

        var pvd: Data?
        for sector in 16..<80 {
            try handle.seek(toOffset: UInt64(sector * sectorSize))
            let buf = try handle.read(upToCount: sectorSize) ?? Data()
            if buf.count < sectorSize { continue }
            if buf[1..<7] != Data("CD001\u{01}".utf8) { continue }
            if buf[0] == 1 {
                pvd = buf
                break
            }
            if buf[0] == 255 { break }
        }
        guard let pvdData = pvd else {
            throw CompilerError.message("File is not a valid ISO9660 disc image: \(url.lastPathComponent)")
        }

        let rootExtent = pvdData.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: 158, as: UInt32.self) }.littleEndian
        let rootSize = pvdData.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: 166, as: UInt32.self) }.littleEndian

        try handle.seek(toOffset: UInt64(rootExtent) * UInt64(sectorSize))
        let rootDir = try handle.read(upToCount: Int(rootSize)) ?? Data()

        var pos = 0
        var matchedProfile: GameProfile?
        var elfLBA: UInt32 = 0
        var elfLen: UInt32 = 0

        while pos < rootDir.count {
            let length = Int(rootDir[pos])
            if length == 0 {
                pos = ((pos / sectorSize) + 1) * sectorSize
                continue
            }
            if pos + length > rootDir.count || length < 34 {
                pos += length
                continue
            }
            let record = rootDir[pos..<(pos + length)]
            pos += length
            let nameLen = Int(record[record.startIndex + 32])
            let nameEnd = record.startIndex + 33 + nameLen
            if nameEnd > record.endIndex { continue }
            let rawName = String(decoding: record[(record.startIndex + 33)..<nameEnd], as: UTF8.self)
            let cleanName = rawName.split(separator: ";", maxSplits: 1).first.map(String.init)?.trimmingCharacters(in: CharacterSet(charactersIn: ".")) ?? ""

            for profile in gameProfiles.values {
                if cleanName.uppercased() == profile.elfName.uppercased() {
                    matchedProfile = profile
                    elfLBA = record.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: 2, as: UInt32.self) }.littleEndian
                    elfLen = record.withUnsafeBytes { $0.loadUnaligned(fromByteOffset: 10, as: UInt32.self) }.littleEndian
                    break
                }
            }
            if matchedProfile != nil { break }
        }

        guard let profile = matchedProfile else {
            throw CompilerError.message("Could not find Outbreak File #1 (SLUS_207.65) or File #2 (SLUS_209.84) in ISO.")
        }

        try handle.seek(toOffset: UInt64(elfLBA) * UInt64(sectorSize))
        let elfBytes = try handle.read(upToCount: Int(elfLen)) ?? Data()
        let actualHash = sha256Hex(elfBytes)
        guard actualHash == profile.sha256 else {
            throw CompilerError.message(
                "Found \(profile.title), but SHA-256 mismatch (only NTSC-U File #1 v2.00 and File #2 v1.05 are supported)."
            )
        }
        return (profile, false)
    }

    static func augmentedEnvironment() -> [String: String] {
        var env = ProcessInfo.processInfo.environment
        let extra = "/opt/homebrew/bin:/usr/local/bin"
        env["PATH"] = extra + ":" + (env["PATH"] ?? "/usr/bin:/bin")
        env["PYTHONUNBUFFERED"] = "1"
        return env
    }

    static func findExecutable(_ name: String, env: [String: String]) -> String? {
        let paths = (env["PATH"] ?? "").split(separator: ":").map(String.init)
        for dir in paths {
            let candidate = (dir as NSString).appendingPathComponent(name)
            if FileManager.default.isExecutableFile(atPath: candidate) {
                return candidate
            }
        }
        return nil
    }

    static func findMoltenVK(env: [String: String]) -> URL? {
        var candidates: [String] = []
        if let override = env["GRANITE_VULKAN_LIBRARY"], !override.isEmpty {
            candidates.append(override)
        }
        if let sdk = env["VULKAN_SDK"], !sdk.isEmpty {
            candidates.append("\(sdk)/lib/libMoltenVK.dylib")
        }
        candidates.append("/opt/homebrew/lib/libMoltenVK.dylib")
        candidates.append("/usr/local/lib/libMoltenVK.dylib")
        for path in candidates {
            if FileManager.default.fileExists(atPath: path) {
                return URL(fileURLWithPath: path).resolvingSymlinksInPath()
            }
        }
        return nil
    }

    static func runSync(_ executable: String, args: [String], cwd: URL? = nil, env: [String: String]? = nil, log: ((String) -> Void)? = nil) throws {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: executable)
        process.arguments = args
        if let cwd { process.currentDirectoryURL = cwd }
        if let env { process.environment = env }

        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        pipe.fileHandleForReading.readabilityHandler = { handle in
            let data = handle.availableData
            guard !data.isEmpty, let chunk = String(data: data, encoding: .utf8) else { return }
            log?(chunk)
        }
        try process.run()
        process.waitUntilExit()
        pipe.fileHandleForReading.readabilityHandler = nil
        if process.terminationStatus != 0 {
            throw CompilerError.message("Command failed (\(executable)) with exit code \(process.terminationStatus)")
        }
    }

    static func ensureDependencies(autoInstall: Bool, log: @escaping (String) -> Void) throws -> URL {
        #if !arch(arm64)
        throw CompilerError.message("This port requires an Apple Silicon Mac (ARM64).")
        #endif

        let env = augmentedEnvironment()
        guard findExecutable("clang", env: env) != nil else {
            throw CompilerError.message("Xcode Command Line Tools not found. Run 'xcode-select --install' first.")
        }

        var missing: [String] = []
        for cmd in ["git", "cmake", "ninja", "glslangValidator", "spirv-val"] {
            if findExecutable(cmd, env: env) == nil {
                missing.append(cmd)
            }
        }
        var molten = findMoltenVK(env: env)
        if molten == nil { missing.append("libMoltenVK.dylib") }

        if !missing.isEmpty {
            log("Missing build prerequisites: \(missing.joined(separator: ", "))\n")
            guard let brew = findExecutable("brew", env: env) else {
                throw CompilerError.message("Homebrew is required to install missing dependencies (\(missing.joined(separator: ", "))).")
            }
            if !autoInstall {
                throw CompilerError.message("Install dependencies with: brew install \(requiredBrewPackages.joined(separator: " "))")
            }
            log("Installing via Homebrew: \(requiredBrewPackages.joined(separator: " "))...\n")
            try runSync(brew, args: ["install"] + requiredBrewPackages, env: env, log: log)
            molten = findMoltenVK(env: env)
        }

        guard let moltenURL = molten else {
            throw CompilerError.message("Could not locate libMoltenVK.dylib.")
        }
        return moltenURL
    }

    static func generateIcns(from imageURL: URL, to outputIcns: URL) throws {
        let fm = FileManager.default
        let tmpDir = fm.temporaryDirectory.appendingPathComponent("reo_icns_\(UUID().uuidString)")
        try fm.createDirectory(at: tmpDir, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: tmpDir) }

        let basePNG = tmpDir.appendingPathComponent("base.png")
        let squarePNG = tmpDir.appendingPathComponent("square.png")
        try runSync("/usr/bin/sips", args: ["-s", "format", "png", imageURL.path, "--out", basePNG.path])
        try runSync("/usr/bin/sips", args: ["-z", "1024", "1024", basePNG.path, "--out", squarePNG.path])

        let iconset = tmpDir.appendingPathComponent("AppIcon.iconset")
        try fm.createDirectory(at: iconset, withIntermediateDirectories: true)
        for size in [16, 32, 64, 128, 256, 512] {
            try runSync("/usr/bin/sips", args: ["-z", "\(size)", "\(size)", squarePNG.path, "--out", iconset.appendingPathComponent("icon_\(size)x\(size).png").path])
            try runSync("/usr/bin/sips", args: ["-z", "\(size * 2)", "\(size * 2)", squarePNG.path, "--out", iconset.appendingPathComponent("icon_\(size)x\(size)@2x.png").path])
        }
        try runSync("/usr/bin/iconutil", args: ["-c", "icns", iconset.path, "-o", outputIcns.path])
    }

    static func packageApp(
        profile: GameProfile,
        repoRoot: URL,
        executable: URL,
        dataDir: URL,
        moltenDylib: URL,
        options: BuildOptions,
        log: (String) -> Void
    ) throws -> URL {
        let fm = FileManager.default
        let outDir = options.outputDir
        try fm.createDirectory(at: outDir, withIntermediateDirectories: true)
        let appPath = outDir.appendingPathComponent(profile.appName)
        log("\nPackaging standalone macOS app: \(appPath.path)\n")

        // Preserve data/ when updating an existing .app in-place
        var preservedData: URL?
        let dataResolved = dataDir.resolvingSymlinksInPath().path
        let appResolved = appPath.resolvingSymlinksInPath().path
        if dataResolved == appResolved || dataResolved.hasPrefix(appResolved + "/") {
            let tempHolder = outDir.appendingPathComponent(".reo_updating_data_\(ProcessInfo.processInfo.processIdentifier)")
            if fm.fileExists(atPath: tempHolder.path) { try fm.removeItem(at: tempHolder) }
            try fm.moveItem(at: dataDir, to: tempHolder)
            preservedData = tempHolder
        }

        if fm.fileExists(atPath: appPath.path) {
            try fm.removeItem(at: appPath)
        }

        let contents = appPath.appendingPathComponent("Contents")
        let macos = contents.appendingPathComponent("MacOS")
        let frameworks = contents.appendingPathComponent("Frameworks")
        let resources = contents.appendingPathComponent("Resources")
        try fm.createDirectory(at: macos, withIntermediateDirectories: true)
        try fm.createDirectory(at: frameworks, withIntermediateDirectories: true)
        try fm.createDirectory(at: resources, withIntermediateDirectories: true)

        // 1. Executable & SPIR-V shaders
        let destExe = macos.appendingPathComponent(profile.binaryName)
        try fm.copyItem(at: executable, to: destExe)
        try fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: destExe.path)
        try? runSync("/usr/bin/strip", args: ["-rSTx", destExe.path])

        let shadersDir = executable.deletingLastPathComponent().appendingPathComponent("reo-gpu-present")
        if fm.fileExists(atPath: shadersDir.path) {
            try fm.copyItem(at: shadersDir, to: macos.appendingPathComponent("reo-gpu-present"))
        }

        // 2. MoltenVK
        try fm.copyItem(at: moltenDylib, to: frameworks.appendingPathComponent("libMoltenVK.dylib"))

        // 3. Game Assets (ISO-independent via REO_GAME_PAK=1)
        let resData = resources.appendingPathComponent("data")
        let importsPrefix = repoRoot.appendingPathComponent("build-macos/imports").resolvingSymlinksInPath().path + "/"
        if let preserved = preservedData {
            log("Reusing existing game assets in data...\n")
            try fm.moveItem(at: preserved, to: resData)
        } else if dataResolved.hasPrefix(importsPrefix) {
            log("Moving extracted game assets into data (zero duplicate copy)...\n")
            try fm.moveItem(at: dataDir, to: resData)
        } else {
            log("Bundling extracted game assets into data...\n")
            try fm.copyItem(at: dataDir, to: resData)
        }

        // 4. AppIcon.icns
        let icnsDest = resources.appendingPathComponent("AppIcon.icns")
        if let custom = options.customCover, fm.fileExists(atPath: custom.path) {
            try generateIcns(from: custom, to: icnsDest)
        } else {
            let localIcon = repoRoot.appendingPathComponent(profile.localIconRel)
            let fallbackIcon = repoRoot.appendingPathComponent("media/icons/app-icon.png")
            if fm.fileExists(atPath: localIcon.path) {
                try generateIcns(from: localIcon, to: icnsDest)
            } else if fm.fileExists(atPath: fallbackIcon.path) {
                try generateIcns(from: fallbackIcon, to: icnsDest)
            }
        }

        // 5. Launch Script
        let launchScript = """
        #!/bin/zsh
        set -eu

        app_contents="$(cd "$(dirname "$0")/.." && pwd)"
        user_data="$HOME/Library/Application Support/OutbreakRecomp"
        mkdir -p "$user_data/memory-cards/default/data"
        cd "$user_data"

        export GRANITE_VULKAN_LIBRARY="$app_contents/Frameworks/libMoltenVK.dylib"
        export REO_GAME_PAK="1"
        export REO_MC0_ROOT="${REO_MC0_ROOT:-$user_data/memory-cards/default/data}"
        export REO_MC1_ROOT="${REO_MC1_ROOT:-:none:}"

        # Graphics Quality & Anti-Aliasing
        : ${REO_INTERNAL_RESOLUTION:="\(options.resolution.rawValue)"}
        : ${REO_DISPLAY_FILTER:="\(options.linearFilter ? "linear" : "nearest")"}
        : ${REO_POST_AA:="\(options.postAA.rawValue)"}
        : ${REO_FULLSCREEN:="\(options.fullscreen ? "1" : "0")"}
        : ${REO_MODERN_CONTROLS:="\(options.modernControls ? "1" : "0")"}

        # Core engine settings
        : ${REO_NATURAL:="1"}
        : ${REO_TURBO:="1"}
        : ${REO_GS_BACKEND:="parallel"}
        : ${REO_GS_THREAD:="1"}
        : ${REO_GS_GPU_PRESENT:="1"}
        : ${REO_GS_DISPATCH_PACE:="2"}
        : ${REO_GS_SPRITE_DEPTH_PARALLEL:="1"}
        : ${REO_VIF1_GPU_RESIDENT:="0"}
        : ${REO_VIF1_ASYNC:="1"}
        : ${REO_DEBUG_PANEL:="0"}
        : ${REO_GPU_MOVIE:="0"}

        export REO_NATURAL REO_TURBO REO_GS_BACKEND REO_GS_THREAD REO_GS_GPU_PRESENT
        export REO_GS_DISPATCH_PACE REO_GS_SPRITE_DEPTH_PARALLEL REO_VIF1_GPU_RESIDENT
        export REO_VIF1_ASYNC REO_INTERNAL_RESOLUTION REO_DISPLAY_FILTER REO_POST_AA
        export REO_FULLSCREEN REO_MODERN_CONTROLS REO_DEBUG_PANEL REO_GPU_MOVIE

        data_dir="$app_contents/Resources/data"
        elf_file="$data_dir/\(profile.elfName)"

        exec "$app_contents/MacOS/\(profile.binaryName)" --game \(profile.key) --elf "$elf_file" --data "$data_dir"
        """
        let runner = macos.appendingPathComponent("Outbreak")
        try launchScript.write(to: runner, atomically: true, encoding: .utf8)
        try fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: runner.path)

        // 6. Info.plist & PkgInfo
        let plist: [String: Any] = [
            "CFBundleIdentifier": profile.bundleID,
            "CFBundleName": profile.title,
            "CFBundleDisplayName": profile.title,
            "CFBundleExecutable": "Outbreak",
            "CFBundleIconFile": "AppIcon",
            "CFBundlePackageType": "APPL",
            "CFBundleShortVersionString": "1.0.0",
            "CFBundleVersion": "1",
            "LSMinimumSystemVersion": "12.0",
            "NSHighResolutionCapable": true,
            "LSApplicationCategoryType": "public.app-category.games",
        ]
        let plistData = try PropertyListSerialization.data(fromPropertyList: plist, format: .xml, options: 0)
        try plistData.write(to: contents.appendingPathComponent("Info.plist"))
        try Data("APPL????".utf8).write(to: contents.appendingPathComponent("PkgInfo"))

        // 7. Ad-hoc codesign & Finder icon refresh
        try? runSync("/usr/bin/codesign", args: ["-s", "-", "--force", "--deep", appPath.path])
        try? runSync("/usr/bin/touch", args: [appPath.path])
        let lsregister = "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
        if fm.fileExists(atPath: lsregister) {
            try? runSync(lsregister, args: ["-f", appPath.path])
        }

        return appPath
    }

    static func cleanupAfterBuild(repoRoot: URL, fullClean: Bool, log: (String) -> Void) {
        let fm = FileManager.default
        let buildDir = repoRoot.appendingPathComponent("build-macos")
        guard fm.fileExists(atPath: buildDir.path) else { return }

        // Always remove ephemeral ISO imports and moltenvk-controls-* temp directories
        if let items = try? fm.contentsOfDirectory(at: buildDir, includingPropertiesForKeys: nil) {
            for item in items {
                let name = item.lastPathComponent
                if name == "Outbreak Compiler.app" { continue }
                if fullClean || name == "imports" || name.hasPrefix("moltenvk-controls-") {
                    try? fm.removeItem(at: item)
                }
            }
        }

        if fullClean {
            // Remove generated config symlinks so a future clean build starts fresh
            let configDir = repoRoot.appendingPathComponent("recomp/config")
            for linkName in ["output", "output_extra", "output_overlay", "output_ovl"] {
                let linkURL = configDir.appendingPathComponent(linkName)
                if let attrs = try? fm.attributesOfItem(atPath: linkURL.path),
                   attrs[.type] as? FileAttributeType == .typeSymbolicLink {
                    try? fm.removeItem(at: linkURL)
                }
            }
            log("Cleaned temporary build artifacts (minimum disk footprint).\n")
        }
    }

    static func buildOne(
        source: URL,
        repoRoot: URL,
        options: BuildOptions,
        moltenDylib: URL,
        log: @escaping (String) -> Void,
        registerProcess: ((Process?) -> Void)? = nil
    ) throws -> URL {
        let (profile, isAppUpdate) = try inspectSource(source)
        log("Recognized: \(profile.title) (\(profile.elfName))\n")

        let buildDir = repoRoot.appendingPathComponent("build-macos")
        let buildScript = repoRoot.appendingPathComponent("tools/macos/build.py")
        let sourceFlag = isAppUpdate ? "--data-dir" : "--iso"
        let sourceVal = isAppUpdate ? source.appendingPathComponent("Contents/Resources/data").path : source.path

        let env = augmentedEnvironment()
        let python = findExecutable("python3", env: env) ?? "/usr/bin/python3"

        let process = Process()
        process.executableURL = URL(fileURLWithPath: python)
        process.arguments = [
            buildScript.path,
            sourceFlag, sourceVal,
            "--game", profile.key,
            "--jobs", "\(options.jobs)",
            "--build", buildDir.path,
        ]
        process.currentDirectoryURL = repoRoot
        process.environment = env

        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        pipe.fileHandleForReading.readabilityHandler = { handle in
            let data = handle.availableData
            guard !data.isEmpty, let chunk = String(data: data, encoding: .utf8) else { return }
            log(chunk)
        }

        registerProcess?(process)
        try process.run()
        process.waitUntilExit()
        pipe.fileHandleForReading.readabilityHandler = nil
        registerProcess?(nil)

        if process.terminationStatus != 0 {
            throw CompilerError.message("Recompilation failed with exit code \(process.terminationStatus).")
        }

        let recordURL = buildDir.appendingPathComponent("macos-build.json")
        let recordData = try Data(contentsOf: recordURL)
        guard let record = try JSONSerialization.jsonObject(with: recordData) as? [String: Any] else {
            throw CompilerError.message("Invalid macos-build.json")
        }

        let exeKey = profile.key == "file1" ? "executable" : "file2Executable"
        let dataKey = profile.key == "file1" ? "data" : "file2Data"
        guard let exeStr = record[exeKey] as? String, let dataStr = record[dataKey] as? String else {
            throw CompilerError.message("Missing build output keys in macos-build.json")
        }

        return try packageApp(
            profile: profile,
            repoRoot: repoRoot,
            executable: URL(fileURLWithPath: exeStr),
            dataDir: URL(fileURLWithPath: dataStr),
            moltenDylib: moltenDylib,
            options: options,
            log: log
        )
    }
}

// MARK: - CLI Runner (Replaces make_mac_app.py)

enum CLIRunner {
    static func printHelp() {
        print("""
        usage: MakeOutbreakApp.command [options] <iso_or_app>

        Compile a Resident Evil Outbreak PS2 ISO (or update an existing .app) into a standalone macOS App.

        options:
          -h, --help                Show this help message and exit
          -j, --jobs N              Number of parallel compiler jobs (default: CPU cores)
          -o, --output-dir DIR      Destination folder (default: /Applications)
          --cover PATH              Custom cover image (.jpg or .png) for AppIcon.icns
          --resolution {1,2,4}      Internal resolution scale: 1 (480p), 2 (2x HD), 4 (4K Ultra, default)
          --post-aa {smaa,fxaa,none} Post-processing anti-aliasing (default: smaa)
          --no-linear-filter        Use raw nearest-neighbor pixels instead of bilinear smoothing
          --windowed                Start windowed instead of fullscreen (fullscreen triggers Game Mode)
          --modern-controls         Enable Modern Controls (L2 Aim, L2+R2 Shoot, L3/Square Run)
          --keep-build-cache        Keep build-macos/ compiler cache (~1.6 GB) for faster rebuilds
          --install-deps            Auto-install missing Homebrew dependencies
        """)
    }

    static func run(args: [String]) -> Int32 {
        var options = BuildOptions(outputDir: CompilerCore.defaultOutputDir())
        var sourcePath: String?
        var i = 0

        while i < args.count {
            let arg = args[i]
            switch arg {
            case "-h", "--help":
                printHelp()
                return 0
            case "--no-linear-filter":
                options.linearFilter = false
            case "--windowed":
                options.fullscreen = false
            case "--modern-controls":
                options.modernControls = true
            case "--keep-build-cache":
                options.cleanBuildAfter = false
            case "--install-deps":
                options.autoInstallDeps = true
            case "-j", "--jobs":
                i += 1
                guard i < args.count, let n = Int(args[i]), n >= 1 else {
                    fputs("Error: --jobs requires a positive integer.\n", stderr)
                    return 2
                }
                options.jobs = n
            case "-o", "--output-dir":
                i += 1
                guard i < args.count else {
                    fputs("Error: --output-dir requires a path.\n", stderr)
                    return 2
                }
                options.outputDir = URL(fileURLWithPath: (args[i] as NSString).expandingTildeInPath)
            case "--cover":
                i += 1
                guard i < args.count else {
                    fputs("Error: --cover requires a path.\n", stderr)
                    return 2
                }
                options.customCover = URL(fileURLWithPath: (args[i] as NSString).expandingTildeInPath)
            case "--resolution":
                i += 1
                guard i < args.count, let val = Int(args[i]), let res = ResolutionOption(rawValue: val) else {
                    fputs("Error: --resolution must be 1, 2, or 4.\n", stderr)
                    return 2
                }
                options.resolution = res
            case "--post-aa":
                i += 1
                guard i < args.count, let aa = PostAAOption(rawValue: args[i]) else {
                    fputs("Error: --post-aa must be smaa, fxaa, or none.\n", stderr)
                    return 2
                }
                options.postAA = aa
            default:
                if arg.hasPrefix("-") {
                    fputs("Unknown option: \(arg)\n", stderr)
                    return 2
                }
                sourcePath = arg
            }
            i += 1
        }

        guard let src = sourcePath else {
            printHelp()
            return 2
        }

        let expanded = (src as NSString).expandingTildeInPath
        let sourceURL = URL(fileURLWithPath: expanded).standardizedFileURL
        let repoRoot = CompilerCore.resolveRepoRoot()

        do {
            let molten = try CompilerCore.ensureDependencies(autoInstall: options.autoInstallDeps) { chunk in
                print(chunk, terminator: "")
                fflush(stdout)
            }
            let built = try CompilerCore.buildOne(source: sourceURL, repoRoot: repoRoot, options: options, moltenDylib: molten) { chunk in
                print(chunk, terminator: "")
                fflush(stdout)
            }
            CompilerCore.cleanupAfterBuild(repoRoot: repoRoot, fullClean: options.cleanBuildAfter) { chunk in
                print(chunk, terminator: "")
                fflush(stdout)
            }
            print("\n=======================================================")
            print("  BUILD SUCCEEDED!")
            print("=======================================================")
            print("Application Bundle: \(built.path)")
            print("Shortcuts: F2 Filter · F3 Controls · F4 Anti-Aliasing · F11 Fullscreen")
            print("=======================================================\n")
            return 0
        } catch {
            fputs("Error: \(error.localizedDescription)\n", stderr)
            return 1
        }
    }
}

// MARK: - SwiftUI ViewModel & HIG Interface

@MainActor
final class CompilerViewModel: ObservableObject {
    @Published var file1Source: URL?
    @Published var file2Source: URL?
    @Published var customCover: URL?
    @Published var outputDir: URL

    @Published var resolution: ResolutionOption = .x4
    @Published var postAA: PostAAOption = .smaa
    @Published var linearFilter: Bool = true
    @Published var fullscreen: Bool = true
    @Published var modernControls: Bool = false
    @Published var autoInstallDeps: Bool = true
    @Published var cleanBuildAfter: Bool = true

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
        self.repoRoot = CompilerCore.resolveRepoRoot()
        self.outputDir = CompilerCore.defaultOutputDir()
    }

    var selectedCount: Int {
        (file1Source != nil ? 1 : 0) + (file2Source != nil ? 1 : 0)
    }

    var buildButtonTitle: String {
        selectedCount > 1 ? "Build Both Mac Apps" : "Build Mac App"
    }

    func pickSource(forFile2: Bool) {
        let panel = NSOpenPanel()
        panel.title = forFile2 ? "Select File #2 ISO or Existing .app" : "Select File #1 ISO or Existing .app"
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        var allowed: [UTType] = [.applicationBundle]
        if let isoType = UTType(filenameExtension: "iso") {
            allowed.append(isoType)
        }
        panel.allowedContentTypes = allowed
        if panel.runModal() == .OK, let url = panel.url {
            if forFile2 { file2Source = url } else { file1Source = url }
        }
    }

    func pickCover() {
        let panel = NSOpenPanel()
        panel.title = "Choose Cover Art Image (PNG, JPG, ICNS)"
        panel.allowedContentTypes = [.png, .jpeg, .icns, .image]
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url {
            customCover = url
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
        var queue: [(label: String, source: URL)] = []
        if let s1 = file1Source { queue.append(("File #1", s1)) }
        if let s2 = file2Source { queue.append(("File #2", s2)) }
        guard !queue.isEmpty else { return }

        isBuilding = true
        cancelled = false
        errorMessage = nil
        builtApps = []
        logText = ""
        showLog = true

        let options = BuildOptions(
            resolution: resolution,
            postAA: postAA,
            linearFilter: linearFilter,
            fullscreen: fullscreen,
            modernControls: modernControls,
            autoInstallDeps: autoInstallDeps,
            cleanBuildAfter: cleanBuildAfter,
            customCover: customCover,
            outputDir: outputDir
        )
        let root = repoRoot

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let appendLog: (String) -> Void = { chunk in
                DispatchQueue.main.async { self.logText += chunk }
            }

            do {
                let molten = try CompilerCore.ensureDependencies(autoInstall: options.autoInstallDeps, log: appendLog)
                var produced: [URL] = []

                for (index, item) in queue.enumerated() {
                    let prefix = queue.count > 1 ? "[\(index + 1)/\(queue.count)] " : ""
                    DispatchQueue.main.async {
                        self.statusMessage = "\(prefix)Compiling \(item.label)…"
                        self.logText += "=== Starting \(item.label): \(item.source.lastPathComponent) ===\n"
                    }

                    let built = try CompilerCore.buildOne(
                        source: item.source,
                        repoRoot: root,
                        options: options,
                        moltenDylib: molten,
                        log: appendLog,
                        registerProcess: { proc in
                            DispatchQueue.main.async { self.currentProcess = proc }
                        }
                    )
                    produced.append(built)

                    let wasCancelled = DispatchQueue.main.sync { self.cancelled }
                    if wasCancelled {
                        DispatchQueue.main.async {
                            self.isBuilding = false
                            self.statusMessage = "Build cancelled."
                        }
                        return
                    }
                }

                CompilerCore.cleanupAfterBuild(repoRoot: root, fullClean: options.cleanBuildAfter, log: appendLog)

                DispatchQueue.main.async {
                    self.isBuilding = false
                    self.currentProcess = nil
                    self.builtApps = produced
                    self.statusMessage = produced.count > 1 ? "Both Mac apps built successfully!" : "Mac app built successfully!"
                }
            } catch {
                let wasCancelled = DispatchQueue.main.sync { self.cancelled }
                DispatchQueue.main.async {
                    self.isBuilding = false
                    self.currentProcess = nil
                    if wasCancelled {
                        self.statusMessage = "Build cancelled."
                    } else {
                        self.errorMessage = error.localizedDescription
                    }
                }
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
                        url: $model.file1Source,
                        disabled: model.isBuilding,
                        onChoose: { model.pickSource(forFile2: false) }
                    )
                    ISORow(
                        title: "Outbreak File #2",
                        subtitle: "NTSC-U v1.05 (SLUS-20984)",
                        url: $model.file2Source,
                        disabled: model.isBuilding,
                        onChoose: { model.pickSource(forFile2: true) }
                    )
                } header: {
                    Text("Game Discs or Existing Apps (One or Both)")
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
                    LabeledContent("Cover Art") {
                        HStack(spacing: 8) {
                            if let cover = model.customCover {
                                Text(cover.lastPathComponent)
                                    .lineLimit(1)
                                    .truncationMode(.middle)
                                    .foregroundStyle(.primary)
                                Button {
                                    model.customCover = nil
                                } label: {
                                    Image(systemName: "xmark.circle.fill")
                                        .foregroundStyle(.secondary)
                                }
                                .buttonStyle(.plain)
                                .disabled(model.isBuilding)
                            } else {
                                Text("Default bundled cover")
                                    .foregroundStyle(.secondary)
                            }
                            Button("Choose…") {
                                model.pickCover()
                            }
                            .disabled(model.isBuilding)
                        }
                    }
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
                    Toggle(isOn: $model.autoInstallDeps) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Auto-Install Build Tools")
                            Text("Install missing Homebrew packages (cmake, ninja, molten-vk) if needed")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .disabled(model.isBuilding)

                    Toggle(isOn: $model.cleanBuildAfter) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Clean Build Cache After Finish")
                            Text("Removes temporary build files (~5.8 GB) for the smallest footprint")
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
                    Text("Drop .iso or .app…")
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
                   ["iso", "app"].contains(dropped.pathExtension.lowercased()) {
                    DispatchQueue.main.async {
                        self.url = dropped
                    }
                }
            }
            return true
        }
    }
}
