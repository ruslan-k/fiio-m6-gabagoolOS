// Lifts the boot poster's wordmark off its ground for the Settings banner:
//   swift sloppy-dev/gen-wordmark.swift apps/sloppy/splash/splash.png apps/sloppy/sloppy_wordmark.h preview.png

import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers
let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL, nil)!
let img = CGImageSourceCreateImageAtIndex(src, 0, nil)!
let w = img.width, h = img.height
var px = [UInt8](repeating: 0, count: w * h * 4)
let c = CGContext(data: &px, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
c.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
func keep(_ i: Int) -> Int { let k = keep0(i); if k == 0 { return 0 }
    // a lone speck (a halftone dot of the right colour) is not the wordmark: it needs lit neighbours
    let p = i / 4, x = p % w, y = p / w; var n = 0
    for dy in -2...2 { for dx in -2...2 where (dx != 0 || dy != 0) && x+dx >= 0 && x+dx < w && y+dy >= 0 && y+dy < h { if keep0(((y+dy)*w + x+dx)*4) > 60 { n += 1 } } }
    return n >= 6 ? k : 0
}
func keep0(_ i: Int) -> Int {            // 0..255: how much of the wordmark this pixel is
    let r = Int(px[i]), g = Int(px[i+1]), b = Int(px[i+2])
    let l = (r*299 + g*587 + b*114) / 1000
    if b > g || b > r + 12 { return 0 }  // the photo's blues
    let sage = g >= b + 8 && g >= r + 4, yellow = r >= b + 40 && g >= b + 30
    if !sage && !yellow { return 0 }      // the frame white edge, grey specks
    return max(0, min(255, (l - 90) * 255 / 70))
}
var x0 = w, x1 = 0, y0 = h, y1 = 0
for y in 165..<245 { for x in 66..<w where keep((y*w+x)*4) > 60 { x0=min(x0,x);x1=max(x1,x);y0=min(y0,y);y1=max(y1,y) } }
let ow = x1 - x0 + 1, oh = y1 - y0 + 1
var rgb = [UInt16](), a = [UInt8]()
var prev = [UInt8](repeating: 0, count: ow * oh * 4)
for y in y0...y1 { for x in x0...x1 {
    let i = (y*w+x)*4, k = x >= 66 ? keep(i) : 0
    let r = Int(px[i]), g = Int(px[i+1]), b = Int(px[i+2])
    rgb.append(UInt16(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))); a.append(UInt8(k))
    let j = ((y-y0)*ow + (x-x0))*4; prev[j] = UInt8(r*k/255); prev[j+1] = UInt8(g*k/255); prev[j+2] = UInt8(b*k/255); prev[j+3] = UInt8(k)
} }
var out = "/* The boot poster's wordmark (apps/sloppy/splash/splash.png), lifted off its\n * ground: RGB565 then an alpha plane (LV_COLOR_FORMAT_RGB565A8). Made by\n * sloppy-dev/gen-wordmark.swift; do not edit. */\n"
out += "#define SL_WORDMARK_W \(ow)\n#define SL_WORDMARK_H \(oh)\nstatic const uint8_t sl_wordmark_px[] = {"
var bytes = [UInt8]()
for v in rgb { bytes.append(UInt8(v & 0xff)); bytes.append(UInt8(v >> 8)) }
bytes += a
for (n, b) in bytes.enumerated() { out += (n % 24 == 0 ? "\n    " : "") + String(format: "0x%02x,", b) }
out += "\n};\n"
try! out.write(toFile: CommandLine.arguments[2], atomically: true, encoding: .utf8)
let pc = CGContext(data: &prev, width: ow, height: oh, bitsPerComponent: 8, bytesPerRow: ow * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[3]) as CFURL, UTType.png.identifier as CFString, 1, nil)!
CGImageDestinationAddImage(d, pc.makeImage()!, nil); CGImageDestinationFinalize(d)
print(ow, oh, x0, y0)
