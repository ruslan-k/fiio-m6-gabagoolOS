// The hand-drawn pieces of the boot poster's send-off (sloppy.c, show_*): the
// pistol in three "boiling" frames, its flash big and small, two smoke puffs
// and a sparkle, as ARGB8888 for LVGL.
//   swift sloppy-dev/gen-boot-gun.swift apps/sloppy/sloppy_boot_gun.h [preview.png]
import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers
var boil = 0
func noise(_ i: Int, _ s: Int) -> Double { let v = sin(Double(i) * 12.9898 + Double(s) * 78.233 + Double(boil) * 37.719) * 43758.5453; return (v - floor(v)) * 2 - 1 }
func wobbly(_ pts: [CGPoint], _ amp: Double, _ seed: Int) -> CGPath {
    let n = pts.count
    let j = pts.enumerated().map { (i, p) in CGPoint(x: p.x + noise(i, seed) * amp, y: p.y + noise(i + 97, seed) * amp) }
    let path = CGMutablePath()
    for i in 0..<n {                                            // Catmull-Rom through the jittered points
        let p0 = j[(i - 1 + n) % n], p1 = j[i], p2 = j[(i + 1) % n], p3 = j[(i + 2) % n]
        if i == 0 { path.move(to: p1) }
        path.addCurve(to: p2, control1: CGPoint(x: p1.x + (p2.x - p0.x) / 6, y: p1.y + (p2.y - p0.y) / 6),
                      control2: CGPoint(x: p2.x - (p3.x - p1.x) / 6, y: p2.y - (p3.y - p1.y) / 6))
    }
    path.closeSubpath(); return path
}
func rrect(_ x: Double, _ y: Double, _ w: Double, _ h: Double, _ r: Double) -> [CGPoint] {
    var p: [CGPoint] = []
    let cs: [(Double, Double, Double)] = [(x + w - r, y + r, -90), (x + w - r, y + h - r, 0), (x + r, y + h - r, 90), (x + r, y + r, 180)]
    for (cx, cy, a0) in cs { for k in 0...3 { let a = (a0 + Double(k) * 30) * .pi / 180; p.append(CGPoint(x: cx + cos(a) * r, y: cy + sin(a) * r)) } }
    return p
}
func circle(_ cx: Double, _ cy: Double, _ r: Double, _ n: Int = 10) -> [CGPoint] { (0..<n).map { CGPoint(x: cx + cos(Double($0) / Double(n) * 2 * .pi) * r, y: cy + sin(Double($0) / Double(n) * 2 * .pi) * r) } }
let ink = CGColor(red: 0.07, green: 0.09, blue: 0.12, alpha: 1)
func col(_ h: Int) -> CGColor { CGColor(red: Double((h >> 16) & 255) / 255, green: Double((h >> 8) & 255) / 255, blue: Double(h & 255) / 255, alpha: 1) }
func blob(_ c: CGContext, _ pts: [CGPoint], _ fill: Int, _ seed: Int, amp: Double = 1.1, lw: Double = 3) {
    let p = wobbly(pts, amp, seed)
    c.addPath(p); c.setFillColor(col(fill)); c.fillPath()
    c.addPath(p); c.setStrokeColor(ink); c.setLineWidth(lw); c.setLineJoin(.round); c.strokePath()
}
func line(_ c: CGContext, _ pts: [(Double, Double)], _ color: CGColor, _ lw: Double, _ seed: Int) {
    let p = CGMutablePath()
    for (i, q) in pts.enumerated() { let pt = CGPoint(x: q.0 + noise(i, seed) * 0.8, y: q.1 + noise(i + 31, seed) * 0.8); if i == 0 { p.move(to: pt) } else { p.addLine(to: pt) } }
    c.addPath(p); c.setStrokeColor(color); c.setLineWidth(lw); c.setLineCap(.round); c.setLineJoin(.round); c.strokePath()
}
// the pistol, drawn facing right, about 80x56, grip pivot at (16, 40)
func pistol(_ c: CGContext) {
    blob(c, [CGPoint(x: 8, y: 20), CGPoint(x: 30, y: 21), CGPoint(x: 27, y: 38), CGPoint(x: 25, y: 54), CGPoint(x: 14, y: 56), CGPoint(x: 4, y: 53), CGPoint(x: 5, y: 36)], 0x9a6440, 1)   // grip
    line(c, [(10, 30), (12, 47)], col(0x7a4a2e), 2, 2); line(c, [(17, 30), (18, 49)], col(0x7a4a2e), 2, 3)   // wood grain
    c.addPath(wobbly(circle(36, 26, 8, 9), 0.7, 4)); c.setStrokeColor(ink); c.setLineWidth(3); c.strokePath()         // trigger guard
    line(c, [(35, 22), (37, 28), (35, 31)], ink, 3, 5)                                                                  // trigger
    blob(c, rrect(66, 5, 14, 11, 4), 0x8c9aa6, 6)                                                                       // barrel tip
    blob(c, rrect(0, 0, 72, 22, 8), 0xcdd8e1, 7)                                                                        // slide
    line(c, [(9, 6), (58, 5)], col(0xffffff), 3, 8)                                                                     // shine on the slide
    for k in 0..<3 { line(c, [(46 + Double(k) * 6, 12), (47 + Double(k) * 6, 18)], col(0x7d8a96), 2, 9 + k) }          // grip lines on the slide
    blob(c, rrect(58, -5, 7, 7, 3), 0x8c9aa6, 12, amp: 0.5, lw: 2.5)                                                    // front sight
}
func starburst(_ c: CGContext, _ cx: Double, _ cy: Double, _ r: Double, _ seed: Int) {
    var pts: [CGPoint] = []
    for i in 0..<14 { let a = Double(i) / 14 * 2 * .pi; let rr = i % 2 == 0 ? r * (0.85 + 0.3 * abs(noise(i, seed))) : r * 0.45
        pts.append(CGPoint(x: cx + cos(a) * rr, y: cy + sin(a) * rr)) }
    let p = CGMutablePath(); p.addLines(between: pts); p.closeSubpath()
    c.addPath(p); c.setFillColor(col(0xffd45a)); c.fillPath()
    c.addPath(p); c.setStrokeColor(ink); c.setLineWidth(2.5); c.setLineJoin(.round); c.strokePath()
    c.addPath(wobbly(circle(cx, cy, r * 0.32, 7), 0.8, seed + 1)); c.setFillColor(col(0xfffbe8)); c.fillPath()
}
func sparkle(_ c: CGContext, _ cx: Double, _ cy: Double, _ r: Double, _ rot: Double) {
    if r <= 0.5 { return }
    let p = CGMutablePath()
    for i in 0..<4 { let a = rot + Double(i) * .pi / 2, b = a + .pi / 4
        let tip = CGPoint(x: cx + cos(a) * r * (i % 2 == 0 ? 1 : 0.78), y: cy + sin(a) * r * (i % 2 == 0 ? 1 : 0.78))
        if i == 0 { p.move(to: tip) } else { p.addQuadCurve(to: tip, control: CGPoint(x: cx + cos(b - .pi / 2) * r * 0.12, y: cy + sin(b - .pi / 2) * r * 0.12)) }
        if i == 3 { p.addQuadCurve(to: CGPoint(x: cx + cos(rot) * r, y: cy + sin(rot) * r), control: CGPoint(x: cx + cos(b) * r * 0.12, y: cy + sin(b) * r * 0.12)) }
    }
    c.addPath(p); c.setFillColor(col(0xfff4c4)); c.fillPath()
}

struct Sprite { let name: String; let w: Int; let h: Int; let px: Int; let py: Int; let draw: (CGContext) -> Void }
let S = Double(ProcessInfo.processInfo.environment["BG_S"] ?? "0.75")!   // the pistol is drawn at 3/4 of its sketch size
// the sketch's grip pivot is (16, 40); its canvas runs from (-6, -12)
let gunW = Int(((86.0 + 6) * S).rounded(.up)), gunH = Int(((62.0 + 12) * S).rounded(.up))
var sprites: [Sprite] = []
for k in 0..<3 { sprites.append(Sprite(name: "gun\(k)", w: gunW, h: gunH, px: Int((16 + 6) * S), py: Int((40 + 12) * S)) { c in
    boil = k; c.scaleBy(x: S, y: S); c.translateBy(x: 6, y: 12); pistol(c) }) }
for (k, r) in [(0, 22.0), (1, 14.0)] { let d = Int((r * 1.3 + 3) * 2 * S); sprites.append(Sprite(name: "flash\(k)", w: d, h: d, px: d / 2, py: d / 2) { c in
    boil = k; c.translateBy(x: Double(d) / 2, y: Double(d) / 2); c.scaleBy(x: S, y: S); starburst(c, 0, 0, r, 20 + k * 7) }) }
for k in 0..<2 { sprites.append(Sprite(name: "puff\(k)", w: 48, h: 48, px: 24, py: 24) { c in
    boil = k * 5; blob(c, circle(24, 24, 20, 9), 0xeef1f4, 40 + k, amp: 1.8, lw: 2.6) }) }
sprites.append(Sprite(name: "spark", w: 36, h: 36, px: 18, py: 18) { c in sparkle(c, 18, 18, 17, 0) })

var out = "/* The boot poster's send-off, drawn by sloppy-dev/gen-boot-gun.swift (do not\n * edit): ARGB8888 sprites with the point each one turns and grows around. */\n"
out += "#define SL_BG_SCALE \(S)f\n"
out += "enum { " + sprites.map { "SL_BG_" + $0.name.uppercased() }.joined(separator: ", ") + ", SL_BG_N };\n"
var table: [String] = []
var sheet: [(CGImage, Int)] = []
for s in sprites {
    var px = [UInt8](repeating: 0, count: s.w * s.h * 4)
    let c = CGContext(data: &px, width: s.w, height: s.h, bitsPerComponent: 8, bytesPerRow: s.w * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.translateBy(x: 0, y: CGFloat(s.h)); c.scaleBy(x: 1, y: -1)
    s.draw(c)
    sheet.append((c.makeImage()!, s.w))
    var bytes = [UInt8]()
    for i in 0..<(s.w * s.h) {                  // straight alpha, B G R A
        let a = Int(px[i*4+3]); func un(_ v: UInt8) -> UInt8 { a == 0 ? 0 : UInt8(min(255, Int(v) * 255 / a)) }
        bytes += [un(px[i*4+2]), un(px[i*4+1]), un(px[i*4]), UInt8(a)]
    }
    out += "static const uint8_t sl_bg_\(s.name)[] = {"
    for (n, b) in bytes.enumerated() { out += (n % 24 == 0 ? "\n    " : "") + String(format: "0x%02x,", b) }
    out += "\n};\n"
    table.append("    { \(s.w), \(s.h), \(s.px), \(s.py), sl_bg_\(s.name) },")
}
out += "static const struct { uint16_t w, h; int16_t px, py; const uint8_t *data; } sl_bg_sprite[SL_BG_N] = {\n" + table.joined(separator: "\n") + "\n};\n"
try! out.write(toFile: CommandLine.arguments[1], atomically: true, encoding: .utf8)
if CommandLine.arguments.count > 2 {
    let tw = sheet.map { $0.1 + 8 }.reduce(0, +), th = sprites.map { $0.h }.max()!
    let c = CGContext(data: nil, width: tw, height: th, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.setFillColor(CGColor(red: 0.06, green: 0.09, blue: 0.11, alpha: 1)); c.fill(CGRect(x: 0, y: 0, width: tw, height: th))
    var x = 0; for (i, (im, w)) in sheet.enumerated() { c.draw(im, in: CGRect(x: x, y: th - sprites[i].h, width: w, height: sprites[i].h)); x += w + 8 }
    let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[2]) as CFURL, UTType.png.identifier as CFString, 1, nil)!
    CGImageDestinationAddImage(d, c.makeImage()!, nil); CGImageDestinationFinalize(d)
}
