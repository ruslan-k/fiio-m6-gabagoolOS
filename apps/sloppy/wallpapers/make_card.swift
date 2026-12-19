// make_card <in> <out-base> <fx> <fy> <zoom>: crop to 480x800 around (fx,fy), writes out-base.rgb565 and out-base.png
// make_card sheet <out.png> <png>...: a contact sheet at half size
import Foundation
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers
let a = CommandLine.arguments
func load(_ p: String) -> CGImage { CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(URL(fileURLWithPath: p) as CFURL, nil)!, 0, nil)! }
func save(_ img: CGImage, _ p: String) {
    let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: p) as CFURL, UTType.png.identifier as CFString, 1, nil)!
    CGImageDestinationAddImage(d, img, nil); CGImageDestinationFinalize(d)
}
let cs = CGColorSpace(name: CGColorSpace.sRGB)!
if a[1] == "sheet" {
    let files = Array(a[3...]); let w = 240, h = 400, cols = 6
    let rows = (files.count + cols - 1) / cols
    let ctx = CGContext(data: nil, width: cols * (w + 8), height: rows * (h + 8), bitsPerComponent: 8, bytesPerRow: 0, space: cs, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    ctx.setFillColor(gray: 0.5, alpha: 1); ctx.fill(CGRect(x: 0, y: 0, width: ctx.width, height: ctx.height))
    for (i, f) in files.enumerated() {
        let x = (i % cols) * (w + 8) + 4, y = ctx.height - ((i / cols) + 1) * (h + 8) + 4
        ctx.interpolationQuality = .high
        ctx.draw(load(f), in: CGRect(x: x, y: y, width: w, height: h))
    }
    save(ctx.makeImage()!, a[2]); exit(0)
}
let img = load(a[1]); let fx = Double(a[3])!, fy = Double(a[4])!, zoom = Double(a[5])!
let W = 480.0, H = 800.0
let s = max(W / Double(img.width), H / Double(img.height)) * zoom
let sw = Double(img.width) * s, sh = Double(img.height) * s
var ox = fx * sw - W / 2, oy = fy * sh - H / 2
ox = min(max(ox, 0), sw - W); oy = min(max(oy, 0), sh - H)
let ctx = CGContext(data: nil, width: 480, height: 800, bitsPerComponent: 8, bytesPerRow: 480 * 4, space: cs, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
ctx.interpolationQuality = .high
// CG origin is bottom-left: top of the crop is oy from the top
ctx.draw(img, in: CGRect(x: -ox, y: -(sh - oy - H), width: sw, height: sh))
let out = ctx.makeImage()!
save(out, a[2] + ".png")
let px = ctx.data!.assumingMemoryBound(to: UInt8.self)
var raw = Data(count: 480 * 800 * 2)
// RGB565 little-endian with a small ordered dither so skies don't band
let bayer: [Int] = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]
raw.withUnsafeMutableBytes { (b: UnsafeMutableRawBufferPointer) in
    let o = b.bindMemory(to: UInt16.self)
    for y in 0..<800 { for x in 0..<480 {
        let i = (y * 480 + x) * 4; let t = bayer[(y & 3) * 4 + (x & 3)]
        let r = min(255, Int(px[i]) + t / 2), g = min(255, Int(px[i + 1]) + t / 4), bb = min(255, Int(px[i + 2]) + t / 2)
        o[y * 480 + x] = UInt16((r >> 3) << 11 | (g >> 2) << 5 | (bb >> 3)).littleEndian
    } }
}
try! raw.write(to: URL(fileURLWithPath: a[2] + ".rgb565"))
