// Windows of Wine processes on screen, front to back: "layer <n> x .. y .. w .. h .." (top-left origin). For notch-checks.sh.
//   winlist black <png> <rows>    exit 0 if the first <rows> rows of the picture are black (prints the brightest value).
//                                 The last 24 columns are ignored: macOS draws its privacy dot there (screen capture).
import CoreGraphics
import Foundation
import ImageIO
let a = CommandLine.arguments
if a.count == 4, a[1] == "black", let rows = Int(a[3]) {
    guard let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: a[2]) as CFURL, nil), let img = CGImageSourceCreateImageAtIndex(src, 0, nil),
          let top = img.cropping(to: CGRect(x: 0, y: 0, width: img.width - 24, height: rows)) else { exit(2) }
    var px = [UInt8](repeating: 0, count: top.width * rows * 4)
    CGContext(data: &px, width: top.width, height: rows, bitsPerComponent: 8, bytesPerRow: top.width * 4, space: CGColorSpaceCreateDeviceRGB(),
              bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!.draw(top, in: CGRect(x: 0, y: 0, width: top.width, height: rows))
    let m = px.enumerated().filter { $0.offset % 4 != 3 }.map(\.element).max() ?? 255
    print("  strip brightest value \(m)"); exit(m <= 2 ? 0 : 1)
}
for w in (CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]]) ?? [] {
    guard let o = w["kCGWindowOwnerName"] as? String, o.lowercased().contains("wine"), let b = w["kCGWindowBounds"] as? [String: Double] else { continue }
    print("layer \(w["kCGWindowLayer"] ?? "?") x \(Int(b["X"]!)) y \(Int(b["Y"]!)) w \(Int(b["Width"]!)) h \(Int(b["Height"]!))")
}
