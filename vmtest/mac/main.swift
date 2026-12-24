import AppKit
import Virtualization

// Boots VserTest under Virtualization.framework and checks what the console carries.
// Command line: vztest IMAGE-DIR [case...]   App: no arguments, images in the bundle.

struct Case { let name: String; let image: String; let ports: Int }  // ports 0: serial port, else a console device with that many ports

#if arch(arm64)
let arch = "arm64"
#else
let arch = "x86_64"
#endif
let cases = [
    Case(name: "main fix alone, serial port", image: "main", ports: 0),
    Case(name: "main fix alone, console device with 2 ports", image: "main", ports: 2),
    Case(name: "all four changes, serial port", image: "all", ports: 0),
    Case(name: "all four changes, console device with 2 ports", image: "all", ports: 2),
    Case(name: "unfixed edk2 driver, serial port", image: "stock", ports: 0),
    Case(name: "unfixed edk2 driver, console device with 2 ports", image: "stock", ports: 2),
]

func sysctl(_ name: String) -> String {
    var size = 0; sysctlbyname(name, nil, &size, nil, 0)
    var buf = [CChar](repeating: 0, count: max(size, 1)); sysctlbyname(name, &buf, &size, nil, 0)
    return String(cString: buf)
}

final class Port {
    let toGuest = Pipe(), fromGuest = Pipe()
    private var data = Data(); private let lock = NSLock(); private var stopped = false
    init() {
        fromGuest.fileHandleForReading.readabilityHandler = { [weak self] h in
            let d = h.availableData; guard let s = self, !d.isEmpty else { return }
            s.lock.lock(); s.data.append(d); s.lock.unlock()
        }
        let fd = toGuest.fileHandleForWriting.fileDescriptor
        _ = fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); signal(SIGPIPE, SIG_IGN)
        Thread.detachNewThread { [weak self] in
            var n = 1
            while let s = self, !s.stopped {
                let line = String(format: "HOST-%06d\n", n)
                if write(s.toGuest.fileHandleForWriting.fileDescriptor, line, line.utf8.count) > 0 { n += 1 }
                usleep(20000)
            }
        }
    }
    var attachment: VZSerialPortAttachment {
        VZFileHandleSerialPortAttachment(fileHandleForReading: toGuest.fileHandleForReading, fileHandleForWriting: fromGuest.fileHandleForWriting)
    }
    func finish() -> String {
        stopped = true; fromGuest.fileHandleForReading.readabilityHandler = nil
        lock.lock(); defer { lock.unlock() }
        return String(decoding: data, as: UTF8.self)
    }
}

func check(_ text: String) -> (Bool, String) {
    var ok = true, parts: [String] = []
    let ends = text.components(separatedBy: "VSER-END input ").dropFirst().map { $0.split(whereSeparator: { !$0.isNumber }).prefix(3).compactMap { Int($0) } }
    for r in 0..<3 {
        var next = 0, good = 0
        for line in text.components(separatedBy: "\r\n") where line.hasPrefix("R\(r)-") {
            let want = String(format: "R%d-%04d-abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-%04X", r, next, (next * 7919 + r) & 0xffff)
            if line == want { good += 1; next += 1 }
        }
        let e = r < ends.count ? ends[r] : []
        let inOK = e.count == 3 && e[1] > 20 && e[2] == 0
        ok = ok && good == 300 && inOK
        parts.append("out \(good)/300 in \(e.count == 3 ? "\(e[1])" : "-")\(inOK ? "" : "!")")
    }
    return (ok, parts.joined(separator: " | "))
}

final class Run: NSObject, VZVirtualMachineDelegate {
    var vm: VZVirtualMachine?; var ports: [Port] = []; let c: Case; let done: (String) -> Void; let dir: URL; var over = false
    init(_ c: Case, images: URL, keep: URL?, done: @escaping (String) -> Void) {
        self.c = c; self.done = done
        dir = FileManager.default.temporaryDirectory.appendingPathComponent("vztest-\(UUID().uuidString)")
        super.init()
        do {
            try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            let disk = dir.appendingPathComponent("disk.img")
            try FileManager.default.copyItem(at: images.appendingPathComponent("\(c.image)-\(arch).img"), to: disk)
            try FileManager.default.setAttributes([.posixPermissions: 0o644], ofItemAtPath: disk.path)
            let cfg = VZVirtualMachineConfiguration()
            cfg.cpuCount = max(1, VZVirtualMachineConfiguration.minimumAllowedCPUCount); cfg.memorySize = 1 << 30
            cfg.platform = VZGenericPlatformConfiguration()
            let loader = VZEFIBootLoader(); loader.variableStore = try VZEFIVariableStore(creatingVariableStoreAt: dir.appendingPathComponent("vars"))
            cfg.bootLoader = loader
            cfg.storageDevices = [VZVirtioBlockDeviceConfiguration(attachment: try VZDiskImageStorageDeviceAttachment(url: disk, readOnly: false))]
            let gfx = VZVirtioGraphicsDeviceConfiguration(); gfx.scanouts = [VZVirtioGraphicsScanoutConfiguration(widthInPixels: 1024, heightInPixels: 768)]
            cfg.graphicsDevices = [gfx]
            if c.ports == 0 {
                let p = Port(), s = VZVirtioConsoleDeviceSerialPortConfiguration(); s.attachment = p.attachment; ports = [p]; cfg.serialPorts = [s]
            } else {
                let d = VZVirtioConsoleDeviceConfiguration()
                for i in 0..<c.ports {
                    let p = Port(), q = VZVirtioConsolePortConfiguration(); q.name = "port\(i)"; q.isConsole = true; q.attachment = p.attachment; ports.append(p); d.ports[i] = q
                }
                cfg.consoleDevices = [d]
            }
            try cfg.validate()
            let m = VZVirtualMachine(configuration: cfg); m.delegate = self; vm = m
            m.start { r in if case .failure(let e) = r { self.end("VM did not start: \(e)", keep) } }
            DispatchQueue.main.asyncAfter(deadline: .now() + 100) { self.end("time limit reached", keep) }
        } catch { DispatchQueue.main.async { self.end("setup failed: \(error)", keep) } }
        keepURL = keep
    }
    var keepURL: URL?
    func guestDidStop(_ m: VZVirtualMachine) { DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { self.end("guest powered off", self.keepURL) } }
    func virtualMachine(_ m: VZVirtualMachine, didStopWithError e: Error) { end("VM stopped: \(e)", keepURL) }
    func end(_ how: String, _ keep: URL?) {
        if over { return }; over = true
        var pass = true, lines: [String] = []
        for (i, p) in ports.enumerated() {
            let text = p.finish(); let (ok, s) = check(text); pass = pass && ok
            lines.append("      port \(i): \(text.utf8.count) bytes from the guest; \(s)")
            if let k = keep { try? text.write(to: k.appendingPathComponent("\(c.name.replacingOccurrences(of: " ", with: "-"))-\(i).console"), atomically: true, encoding: .utf8) }
        }
        if ports.isEmpty { pass = false }
        if let k = keep { try? FileManager.default.copyItem(at: dir.appendingPathComponent("disk.img"), to: k.appendingPathComponent("\(c.name.replacingOccurrences(of: " ", with: "-")).img")) }
        let stock = c.image == "stock"
        let ran = how == "guest powered off" || how == "time limit reached"
        if stock ? ran && !pass : pass { asExpected += 1 }
        let verdict = pass ? (stock ? "UNEXPECTED PASS" : "PASS") : (stock && ran ? "EXPECTED FAIL" : "FAIL")
        let report = "\(verdict) \(c.name) (\(how))\n" + lines.joined(separator: "\n")
        let finish = { try? FileManager.default.removeItem(at: self.dir); self.vm = nil; self.done(report) }
        if let m = vm, m.state == .running { m.stop { _ in finish() } } else { finish() }
    }
}

var current: Run?, asExpected = 0
func summary() -> String { "Result: \(asExpected) of 6 as expected" + (asExpected == 6 ? ". The fix works: only the unfixed driver fails, and it should." : ".") }
func runAll(_ list: [Case], images: URL, keep: URL?, say: @escaping (String) -> Void, finished: @escaping () -> Void) {
    guard let c = list.first else { finished(); return }
    current = Run(c, images: images, keep: keep) { r in say(r); DispatchQueue.main.async { runAll(Array(list.dropFirst()), images: images, keep: keep, say: say, finished: finished) } }
}
let v = ProcessInfo.processInfo.operatingSystemVersion
let host = "macOS \(v.majorVersion).\(v.minorVersion).\(v.patchVersion) (\(sysctl("kern.osversion"))), \(arch), \(sysctl("machdep.cpu.brand_string")), virtualization supported: \(VZVirtualMachine.isSupported)"

if CommandLine.arguments.count > 1 && !CommandLine.arguments[1].hasPrefix("-") {
    setvbuf(stdout, nil, _IOLBF, 0); print(host)
    let dir = URL(fileURLWithPath: CommandLine.arguments[1]), pick = Array(CommandLine.arguments.dropFirst(2)), out = URL(fileURLWithPath: "out")
    try? FileManager.default.createDirectory(at: out, withIntermediateDirectories: true)
    runAll(cases.filter { c in pick.isEmpty || pick.contains { c.name.hasPrefix($0) } }, images: dir, keep: out, say: { print($0) }, finished: { print(summary()); exit(0) })
    dispatchMain()
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    var window: NSWindow!; let view = NSTextView(); let copy = NSButton(title: "Copy report", target: nil, action: nil)
    func applicationDidFinishLaunching(_ n: Notification) {
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 760, height: 420), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        window.title = "Virtio Serial Test"; window.center()
        let scroll = NSScrollView(); scroll.documentView = view; scroll.hasVerticalScroller = true
        view.isEditable = false; view.font = .monospacedSystemFont(ofSize: 12, weight: .regular); view.autoresizingMask = [.width]; view.textContainerInset = NSSize(width: 8, height: 8)
        copy.target = self; copy.action = #selector(copyReport); copy.isEnabled = false
        let stack = NSStackView(views: [scroll, copy]); stack.orientation = .vertical; stack.edgeInsets = NSEdgeInsets(top: 0, left: 0, bottom: 10, right: 0)
        window.contentView = stack; window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
        say(host); say("Running 6 tests, about two minutes in total. The unfixed driver of edk2 comes last and should fail.\n")
        runAll(cases, images: Bundle.main.resourceURL!, keep: nil, say: say) { self.say("\n" + summary() + "\nDone. Press Copy report and paste it into the chat."); self.copy.isEnabled = true }
    }
    func say(_ s: String) { view.textStorage?.append(NSAttributedString(string: s + "\n", attributes: [.font: view.font!, .foregroundColor: NSColor.textColor])); view.scrollToEndOfDocument(nil) }
    @objc func copyReport() { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(view.string, forType: .string); copy.title = "Copied" }
    func applicationShouldTerminateAfterLastWindowClosed(_ a: NSApplication) -> Bool { true }
}
let app = NSApplication.shared; let delegate = AppDelegate(); app.delegate = delegate; app.setActivationPolicy(.regular); app.run()
