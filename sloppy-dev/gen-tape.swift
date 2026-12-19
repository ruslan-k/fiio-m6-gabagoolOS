// Makes the tape Now Playing's card files (apps/sloppy/tape/*.raw) from its
// art (apps/sloppy/tape/art/*.png, drawn by TyElam for a 480x800 R1 and used
// with their permission). Raw pixels, so the player reads them straight in:
//   shell, gloss: RGB888    mask, shadow, icons: A8    hub: BGRA, straight alpha
// usage: swift sloppy-dev/gen-tape.swift apps/sloppy/tape
import Foundation
import ImageIO
import CoreGraphics

let dir = CommandLine.arguments[1]
func load(_ name: String) -> CGImage {
    let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: "\(dir)/art/\(name).png") as CFURL, nil)!
    return CGImageSourceCreateImageAtIndex(src, 0, nil)!
}
func rgba(_ im: CGImage) -> [UInt8] {
    var px = [UInt8](repeating: 0, count: im.width * im.height * 4)
    let c = CGContext(data: &px, width: im.width, height: im.height, bitsPerComponent: 8, bytesPerRow: im.width * 4,
                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.draw(im, in: CGRect(x: 0, y: 0, width: im.width, height: im.height))
    return px
}
func gray(_ im: CGImage) -> [UInt8] {
    var px = [UInt8](repeating: 0, count: im.width * im.height)
    let c = CGContext(data: &px, width: im.width, height: im.height, bitsPerComponent: 8, bytesPerRow: im.width,
                      space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
    c.draw(im, in: CGRect(x: 0, y: 0, width: im.width, height: im.height))
    return px
}
func write(_ name: String, _ bytes: [UInt8], _ im: CGImage) {
    try! Data(bytes).write(to: URL(fileURLWithPath: "\(dir)/\(name).raw"))
    print("\(name).raw \(im.width)x\(im.height) \(bytes.count) bytes")
}
for name in ["shell", "gloss"] {
    let im = load(name), p = rgba(im)
    var out = [UInt8](); out.reserveCapacity(im.width * im.height * 3)
    for i in 0..<(im.width * im.height) { out += [p[i * 4], p[i * 4 + 1], p[i * 4 + 2]] }
    write(name, out, im)
}
for name in ["mask", "shadow", "lp-play", "lp-pause", "ls-shuffle", "ls-repeat", "ls-repeat1", "ls-lyrics", "ls-more"] {
    let im = load(name); write(name, gray(im), im)
}
do {
    let im = load("hub"), p = rgba(im)
    var out = [UInt8](); out.reserveCapacity(im.width * im.height * 4)
    for i in 0..<(im.width * im.height) {
        let a = Int(p[i * 4 + 3]); func un(_ v: UInt8) -> UInt8 { a == 0 ? 0 : UInt8(min(255, Int(v) * 255 / a)) }
        out += [un(p[i * 4 + 2]), un(p[i * 4 + 1]), un(p[i * 4]), UInt8(a)]
    }
    write("hub", out, im)
}
