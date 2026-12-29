// The logo's own lettering at the goodbye screen's size, as a mask (its two colours are flat):
//   swift sloppy-dev/gen-tag.swift logo.png apps/sloppy/sloppy_tag.h preview.png
// logo.png: the 1500 px logo. Everything left of SPLIT is the sage "gabagool", right of it the yellow "os".

import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers
let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL, nil)!
let img = CGImageSourceCreateImageAtIndex(src, 0, nil)!
let w = img.width, h = img.height, OUT = 424, SPLIT = 1052
var px = [UInt8](repeating: 0, count: w * h * 4)
let c = CGContext(data: &px, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
c.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
let Y0 = 10, Y1 = 212, X0 = 255, X1 = 1245, cw = X1 - X0, ch = Y1 - Y0
var on = [Bool](repeating: false, count: cw * ch)
for y in 0..<ch { for x in 0..<cw {
    let i = ((y + Y0) * w + x + X0) * 4, r = Int(px[i]), g = Int(px[i+1]), b = Int(px[i+2])
    on[y * cw + x] = x + X0 < SPLIT ? g >= r + 9 && g >= b + 9 && g > 165 && r > 150 : r > 150 && g > 145 && r >= b + 45
} }
// only whole letters: specks of the picture's dots go, and pinholes in a letter close
func sweep(_ want: Bool, _ least: Int) {
    var seen = [Bool](repeating: false, count: cw * ch)
    for s in 0..<cw * ch where on[s] == want && !seen[s] {
        var part = [s], k = 0; seen[s] = true
        while k < part.count { let p = part[k], x = p % cw, y = p / cw; k += 1
            for (dx, dy) in [(1, 0), (-1, 0), (0, 1), (0, -1)] where x+dx >= 0 && x+dx < cw && y+dy >= 0 && y+dy < ch {
                let q = (y + dy) * cw + x + dx
                if on[q] == want && !seen[q] { seen[q] = true; part.append(q) } } }
        if part.count < least { for p in part { on[p] = !want } }
    }
}
sweep(true, 700); sweep(false, 120)
var x0 = cw, x1 = 0, y0 = ch, y1 = 0
for y in 0..<ch { for x in 0..<cw where on[y * cw + x] { x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y) } }
let s = Double(x1 - x0 + 1) / Double(OUT), oh = Int((Double(y1 - y0 + 1) / s).rounded(.up))
var a = [UInt8]()
for y in 0..<oh { for x in 0..<OUT {         // how much of each small pixel the letter covers
    var sum = 0.0
    let fy0 = Double(y) * s, fy1 = fy0 + s, fx0 = Double(x) * s, fx1 = fx0 + s
    for sy in Int(fy0)...Int(fy1) { for sx in Int(fx0)...Int(fx1) {
        let cy = min(fy1, Double(sy + 1)) - max(fy0, Double(sy)), cx = min(fx1, Double(sx + 1)) - max(fx0, Double(sx))
        if cy > 0 && cx > 0 && sy + y0 < ch && sx + x0 < cw && on[(sy + y0) * cw + sx + x0] { sum += cy * cx } } }
    a.append(UInt8(min(255, (sum / (s * s) * 255).rounded())))
} }
let split = Int(Double(SPLIT - X0 - x0) / s)
var out = "/* The logo's lettering, a mask: how much of each pixel it covers. Sage left of SL_TAG_SPLIT, yellow from it on.\n * Made by sloppy-dev/gen-tag.swift; do not edit. */\n#define SL_TAG_W \(OUT)\n#define SL_TAG_H \(oh)\n#define SL_TAG_SPLIT \(split)\nstatic const uint8_t sl_tag_a[SL_TAG_W * SL_TAG_H] = {"
for (n, v) in a.enumerated() { out += (n % 32 == 0 ? "\n    " : "") + "\(v)," }
out += "\n};\n"
try! out.write(toFile: CommandLine.arguments[2], atomically: true, encoding: .utf8)
var prev = [UInt8]()
for (n, v) in a.enumerated() { let col = n % OUT < split ? [200, 220, 196] : [220, 215, 110]; for k in col { prev.append(UInt8(k * Int(v) / 255)) }; prev.append(255) }
let pc = CGContext(data: &prev, width: OUT, height: oh, bitsPerComponent: 8, bytesPerRow: OUT * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[3]) as CFURL, UTType.png.identifier as CFString, 1, nil)!
CGImageDestinationAddImage(d, pc.makeImage()!, nil); CGImageDestinationFinalize(d)
print(OUT, oh, split, "from", x0 + X0, y0 + Y0, x1 + X0, y1 + Y0)
