// SPDX-License-Identifier: GPL-2.0-only
// Makes kaiibo's pictures: each image in the library (PNG, JPEG or WebP)
// becomes a 128x128 .rgba file next to it, which the overlay draws as it is.
// The figure's picture is the one with its dump's name: "8-Bit Link.png"
// beside "8-Bit Link.bin". Pictures are fitted whole, on a clear background.
//
//   swift tools/make-images.swift /Volumes/SD/kaihen/kaiibo/library
//
// Images are only read; a .rgba newer than its image is left as it is.
import CoreGraphics
import Foundation
import ImageIO

let size = 128
let kinds: Set<String> = ["png", "jpg", "jpeg", "webp"]

guard CommandLine.arguments.count == 2 else {
    print("usage: swift make-images.swift <library folder>")
    exit(2)
}
let library = URL(fileURLWithPath: CommandLine.arguments[1])
let files = FileManager.default
guard let walker = files.enumerator(at: library, includingPropertiesForKeys: [.contentModificationDateKey]) else {
    print("cannot read \(library.path)")
    exit(1)
}

func modified(_ url: URL) -> Date? {
    (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
}

var made = 0, kept = 0, failed = 0, missing = 0
for case let url as URL in walker {
    guard kinds.contains(url.pathExtension.lowercased()), !url.lastPathComponent.hasPrefix(".") else { continue }
    let base = url.deletingPathExtension()
    let out = base.appendingPathExtension("rgba")
    if !files.fileExists(atPath: base.appendingPathExtension("bin").path) {
        missing += 1
        print("no dump named like it (\(base.lastPathComponent).bin): \(url.path)")
    }
    if let a = modified(out), let b = modified(url), a >= b {
        kept += 1
        continue
    }
    guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
        failed += 1
        print("cannot read \(url.path)")
        continue
    }
    var pixels = [UInt8](repeating: 0, count: size * size * 4)
    let drawn: Bool = pixels.withUnsafeMutableBytes { buffer in
        guard let context = CGContext(data: buffer.baseAddress, width: size, height: size, bitsPerComponent: 8,
                                      bytesPerRow: size * 4, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
        context.interpolationQuality = .high
        // Whole and centred: the longer side fills the square.
        let scale = Double(size) / Double(max(image.width, image.height))
        let w = Double(image.width) * scale, h = Double(image.height) * scale
        context.draw(image, in: CGRect(x: (Double(size) - w) / 2, y: (Double(size) - h) / 2, width: w, height: h))
        return true
    }
    if !drawn {
        failed += 1
        continue
    }
    // The overlay blends plain (not premultiplied) colours.
    for i in stride(from: 0, to: pixels.count, by: 4) {
        let a = Int(pixels[i + 3])
        if a > 0 && a < 255 {
            for c in 0..<3 { pixels[i + c] = UInt8(min(255, (Int(pixels[i + c]) * 255 + a / 2) / a)) }
        }
    }
    do {
        try Data(pixels).write(to: out, options: .atomic)
        made += 1
    } catch {
        failed += 1
        print("cannot write \(out.path)")
    }
}
print("\(made) made, \(kept) already made, \(failed) failed, \(missing) without a dump of the same name")
exit(failed == 0 ? 0 : 1)
