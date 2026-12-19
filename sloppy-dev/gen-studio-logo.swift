// A picture for About as RGB565, resized (and cut, when a box is given):
//   swift sloppy-dev/gen-studio-logo.swift <in.png> <out.h> <px> <name> [x y w h]
// The Small Gaps logo:  ~/Developer/sites/brand/small-gaps-logo.png apps/sloppy/sloppy_studio_logo.h 96 sl_studio_logo
// GabagoolOS's photo:   apps/sloppy/splash/splash.png apps/sloppy/sloppy_gabagool_logo.h 200 sl_gabagool_logo 40 238 398 398
import CoreGraphics
import Foundation
import ImageIO
let a = CommandLine.arguments
let n = Int(a[3])!, name = a[4]
let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: a[1]) as CFURL, nil)!
var img = CGImageSourceCreateImageAtIndex(src, 0, nil)!
if a.count >= 9 { img = img.cropping(to: CGRect(x: Int(a[5])!, y: Int(a[6])!, width: Int(a[7])!, height: Int(a[8])!))! }
var px = [UInt8](repeating: 0, count: n * n * 4)
let c = CGContext(data: &px, width: n, height: n, bitsPerComponent: 8, bytesPerRow: n * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
c.interpolationQuality = .high
c.draw(img, in: CGRect(x: 0, y: 0, width: n, height: n))
let up = name.uppercased()
var out = "/* \(name), \(n) px, RGB565. Made by sloppy-dev/gen-studio-logo.swift; do not edit. */\n#define \(up)_N \(n)\nstatic const uint8_t \(name)_px[] = {"
var k = 0
for i in 0..<(n * n) {
    let r = Int(px[i*4]), g = Int(px[i*4+1]), b = Int(px[i*4+2])
    let v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    for byte in [v & 0xff, v >> 8] { out += (k % 24 == 0 ? "\n    " : "") + String(format: "0x%02x,", byte); k += 1 }
}
out += "\n};\n"
try! out.write(toFile: a[2], atomically: true, encoding: .utf8)
