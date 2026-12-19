// Renders the R1 boot menu's text and icons (Source Sans 3) into 4-bit alpha
// masks for bootloader/sloppy_boot_art.h. The bootloader has no font engine
// worth using at 311 ppi and must work when the card does not, so the art is
// compiled in. Run on a Mac:  swift bootloader/gen-boot-art.swift
import CoreGraphics
import CoreImage
import CoreText
import Foundation

let root = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
let fonts = root.appendingPathComponent("sloppy-dev/fonts-src")

func font(_ file: String, _ px: CGFloat) -> CTFont {
    let url = fonts.appendingPathComponent(file) as CFURL
    let descs = CTFontManagerCreateFontDescriptorsFromURL(url) as! [CTFontDescriptor]
    return CTFontCreateWithFontDescriptor(descs[0], px, nil)
}

struct Mask { let name: String; let w: Int; let h: Int; let a: [UInt8] }
var masks: [Mask] = []

func render(_ name: String, w: Int, h: Int, _ draw: (CGContext) -> Void) {
    var px = [UInt8](repeating: 0, count: w * h)
    px.withUnsafeMutableBytes { buf in
        let ctx = CGContext(data: buf.baseAddress, width: w, height: h, bitsPerComponent: 8,
                            bytesPerRow: w, space: CGColorSpaceCreateDeviceGray(),
                            bitmapInfo: CGImageAlphaInfo.none.rawValue)!
        ctx.setAllowsAntialiasing(true)
        ctx.setShouldSmoothFonts(false)
        ctx.setFillColor(gray: 1, alpha: 1)
        ctx.setStrokeColor(gray: 1, alpha: 1)
        draw(ctx)
    }
    masks.append(Mask(name: name, w: w, h: h, a: px))
}

func text(_ name: String, _ s: String, _ f: CTFont, tracking: CGFloat = 0) {
    let attrs: [NSAttributedString.Key: Any] = [
        NSAttributedString.Key(kCTFontAttributeName as String): f,
        NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true,
        NSAttributedString.Key(kCTKernAttributeName as String): tracking]
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: attrs))
    var ascent: CGFloat = 0, descent: CGFloat = 0
    let width = CTLineGetTypographicBounds(line, &ascent, &descent, nil)
    let w = Int(ceil(width)) + 2, h = Int(ceil(ascent + descent)) + 2
    render(name, w: w, h: h) { ctx in
        ctx.textPosition = CGPoint(x: 1, y: 1 + descent)
        CTLineDraw(line, ctx)
    }
}

// The launcher's lettering is the splash's face, small and without its
// colours. Its line box is far taller than its letters, so these masks are
// cut to the ink and placed by eye.
func lettering(_ name: String, _ s: String, _ f: CTFont) {
    let attrs: [NSAttributedString.Key: Any] = [
        NSAttributedString.Key(kCTFontAttributeName as String): f,
        NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true]
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: attrs))
    let b = CTLineGetImageBounds(line, nil)
    render(name, w: Int(ceil(b.width)) + 4, h: Int(ceil(b.height)) + 4) { ctx in
        ctx.textPosition = CGPoint(x: 2 - b.minX, y: 2 - b.minY)
        CTLineDraw(line, ctx)
    }
}

let bold = "SourceSans3-Bold.ttf", semi = "SourceSans3-Semibold.ttf", reg = "SourceSans3-Regular.ttf"
text("wordmark", "GabagoolOS", font(bold, 76), tracking: -1.5)
let brand = "Shrikhand-Regular.ttf"
lettering("l_gab", "Gabagool", font(brand, 54))
lettering("l_lau", "Launcher", font(brand, 54))
lettering("l_other", "Other OSes", font(brand, 42))
lettering("l_tools", "Tools", font(brand, 42))
text("t_sloppy", "GabagoolOS", font(semi, 30))
text("t_hiby", "HiBy Player", font(semi, 30))
text("t_tools", "Tools", font(semi, 30))
text("s_sloppy", "Your music, your way", font(reg, 20))
text("s_hiby", "The stock HiBy firmware", font(reg, 20))
text("s_tools", "USB, ADB and recovery", font(reg, 20))
text("t_other", "Other OSes", font(semi, 30))
text("t_back", "Back", font(semi, 30))
for n in 1...3 { text("s_other\(n)", "\(n) on your card", font(reg, 20)) }
text("hint", "Tap one, or use Volume and Next", font(reg, 19))
// the Tools list, in the order hibyos_linux.c acts on
for (i, s) in ["ADB start", "ADB stop", "Run script", "Remount SD", "Restart", "Shutdown", "Recovery", "Back"].enumerated() {
    text("tl\(i)", s, font(semi, 25))
}

// The card screen: shown when GabagoolOS isn't on the card, or can't start.
// English only: with the card wrong there is no language setting to read, and
// the QR code opens the guide, which can be read in any language.
text("m_title", "GabagoolOS isn\u{2019}t on this card", font(semi, 34))
text("m_title_bad", "GabagoolOS couldn\u{2019}t start", font(semi, 34))
text("m_l1", "Unzip the GabagoolOS zip and copy its", font(reg, 23))
text("m_l2", ".rockbox folder to the top of the card.", font(reg, 23))
text("m_l3", "On a Mac the folder is hidden: in Finder,", font(reg, 23))
text("m_l4", "press Cmd + Shift + . (the period key).", font(reg, 23))
text("m_bad1", "Copy a fresh .rockbox folder from the", font(reg, 23))
text("m_bad2", "zip to the top of the card, replacing", font(reg, 23))
text("m_bad3", "the old one, then turn the R1 on again.", font(reg, 23))
text("m_scan", "Scan for the full install guide", font(reg, 21))
text("m_hint", "Press any button for the boot menu", font(reg, 21))

// QR code for the install guide, from Core Image: dark modules are alpha 1.
let guideURL = "https://github.com/SmallGaps/gabagoolOS/blob/main/INSTALL.md"
do {
    let f = CIFilter(name: "CIQRCodeGenerator")!
    f.setValue(guideURL.data(using: .utf8), forKey: "inputMessage")
    f.setValue("M", forKey: "inputCorrectionLevel")
    let img = f.outputImage!                          // 1 px per module, quiet zone included
    let n = Int(img.extent.width), scale = 5
    let cg = CIContext(options: [.useSoftwareRenderer: true]).createCGImage(img, from: img.extent)!
    var mod = [UInt8](repeating: 0, count: n * n)
    mod.withUnsafeMutableBytes { buf in
        let ctx = CGContext(data: buf.baseAddress, width: n, height: n, bitsPerComponent: 8, bytesPerRow: n,
                            space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
        ctx.draw(cg, in: CGRect(x: 0, y: 0, width: n, height: n))
    }
    let side = n * scale
    var px = [UInt8](repeating: 0, count: side * side)
    for y in 0..<side { for x in 0..<side where mod[(y / scale) * n + x / scale] < 128 { px[y * side + x] = 255 } }
    masks.append(Mask(name: "m_qr", w: side, h: side, a: px))
}

// Icons, 44 px, drawn as plain paths (no symbol fonts) on a 56-unit grid.
let icon = 44
func glyph(_ name: String, _ draw: @escaping (CGContext) -> Void) {
    render(name, w: icon, h: icon) { c in
        c.scaleBy(x: CGFloat(icon) / 56, y: CGFloat(icon) / 56)
        draw(c)
    }
}
glyph("i_sloppy") { c in            // two beamed eighth notes
    c.fillEllipse(in: CGRect(x: 6, y: 6, width: 17, height: 13))
    c.fillEllipse(in: CGRect(x: 31, y: 11, width: 17, height: 13))
    c.fill(CGRect(x: 19, y: 12, width: 5, height: 34))
    c.fill(CGRect(x: 44, y: 17, width: 5, height: 34))
    c.beginPath()
    c.move(to: CGPoint(x: 19, y: 39)); c.addLine(to: CGPoint(x: 49, y: 46))
    c.addLine(to: CGPoint(x: 49, y: 54)); c.addLine(to: CGPoint(x: 19, y: 47))
    c.closePath(); c.fillPath()
}
glyph("i_hiby") { c in              // a little player: screen and wheel
    c.setLineWidth(4.5)
    c.addPath(CGPath(roundedRect: CGRect(x: 12, y: 3, width: 32, height: 50), cornerWidth: 7, cornerHeight: 7, transform: nil))
    c.strokePath()
    c.fill(CGRect(x: 18, y: 33, width: 20, height: 13))
    c.strokeEllipse(in: CGRect(x: 20, y: 9, width: 16, height: 16))
}
glyph("i_tools") { c in             // three sliders
    for (i, k) in [(0, 36.0), (1, 16.0), (2, 30.0)] {
        let y = 12.0 + Double(i) * 16
        c.fill(CGRect(x: 6, y: y - 2, width: 44, height: 4))
        c.fillEllipse(in: CGRect(x: k - 7, y: y - 7, width: 14, height: 14))
    }
}

// Other OSes: firmware the owner keeps in folders on the card
// (bootloader/sloppy_boot_other.h). Their names are the folders' names, so
// they are set from the glyph tables below; these are the words around them.
text("o_title", "It couldn\u{2019}t start", font(semi, 34))
text("o_l1", "It stopped as soon as it started.", font(reg, 23))
text("o_l2", "Check the files in its folder in", font(reg, 23))
text("o_l3", "other-firmware, or copy them again.", font(reg, 23))
text("o_l4", "start.log in that folder says more.", font(reg, 23))
glyph("i_other") { c in             // a memory card
    c.setLineWidth(4.5)
    c.setLineJoin(.round)
    c.beginPath()
    c.move(to: CGPoint(x: 12, y: 9)); c.addLine(to: CGPoint(x: 12, y: 47))
    c.addQuadCurve(to: CGPoint(x: 18, y: 53), control: CGPoint(x: 12, y: 53))
    c.addLine(to: CGPoint(x: 33, y: 53)); c.addLine(to: CGPoint(x: 44, y: 42))
    c.addLine(to: CGPoint(x: 44, y: 9))
    c.addQuadCurve(to: CGPoint(x: 38, y: 3), control: CGPoint(x: 44, y: 3))
    c.addLine(to: CGPoint(x: 18, y: 3))
    c.addQuadCurve(to: CGPoint(x: 12, y: 9), control: CGPoint(x: 12, y: 3))
    c.closePath(); c.strokePath()
    for x in [19.0, 25.5, 32.0] { c.fill(CGRect(x: x - 1.75, y: 35, width: 3.5, height: 11)) }
}
glyph("i_back") { c in              // back: an arrowhead to the left
    c.setLineWidth(5.5); c.setLineCap(.round); c.setLineJoin(.round)
    c.beginPath(); c.move(to: CGPoint(x: 33, y: 12)); c.addLine(to: CGPoint(x: 18, y: 28))
    c.addLine(to: CGPoint(x: 33, y: 44)); c.strokePath()
}
render("i_go", w: 18, h: 30) { c in                    // at a row's right end: it opens
    c.setLineWidth(3.5); c.setLineCap(.round); c.setLineJoin(.round)
    c.beginPath(); c.move(to: CGPoint(x: 5, y: 6)); c.addLine(to: CGPoint(x: 13, y: 15))
    c.addLine(to: CGPoint(x: 5, y: 24)); c.strokePath()
}

// Glyph tables for text that isn't known until the card is read: printable
// ASCII, Latin-1 and the ellipsis, in the card title's face and the small
// one. Each glyph sits in a box as tall as the line masks above, so a name
// set from these shares a baseline with the masks beside it.
struct Glyph { let w: Int; let adv16: Int; let a: [UInt8] }
let glyphCodes: [UInt32] = Array(32...126) + Array(160...255) + [0x2026]
let glyphPad = 2
func glyphTable(_ f: CTFont) -> (h: Int, g: [Glyph]) {
    let ascent = CTFontGetAscent(f), descent = CTFontGetDescent(f)
    let h = Int(ceil(ascent + descent)) + 2
    var out: [Glyph] = []
    for code in glyphCodes {
        let attrs: [NSAttributedString.Key: Any] = [
            NSAttributedString.Key(kCTFontAttributeName as String): f,
            NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true]
        let s = NSAttributedString(string: String(UnicodeScalar(code)!), attributes: attrs)
        let line = CTLineCreateWithAttributedString(s)
        let adv = CTLineGetTypographicBounds(line, nil, nil, nil)
        let w = Int(ceil(adv)) + 2 * glyphPad
        var px = [UInt8](repeating: 0, count: w * h)
        px.withUnsafeMutableBytes { buf in
            let ctx = CGContext(data: buf.baseAddress, width: w, height: h, bitsPerComponent: 8,
                                bytesPerRow: w, space: CGColorSpaceCreateDeviceGray(),
                                bitmapInfo: CGImageAlphaInfo.none.rawValue)!
            ctx.setAllowsAntialiasing(true)
            ctx.setShouldSmoothFonts(false)
            ctx.setFillColor(gray: 1, alpha: 1)
            ctx.textPosition = CGPoint(x: CGFloat(glyphPad), y: 1 + descent)
            CTLineDraw(line, ctx)
        }
        let blank = !px.contains { $0 > 8 }             // a space: only the pen moves
        out.append(Glyph(w: blank ? 0 : w, adv16: Int((adv * 16).rounded()), a: blank ? [] : px))
    }
    return (h, out)
}
let glyphFonts: [(String, CTFont)] = [("f_title", font(semi, 30)), ("f_small", font(reg, 20))]

// 4-bit alpha, two pixels a byte (high nibble first), rows top to bottom.
var out = """
/* Generated by bootloader/gen-boot-art.swift from Source Sans 3 (SIL OFL,
 * sloppy-dev/fonts-src). Do not edit; run the generator. */
#ifndef SLOPPY_BOOT_ART_H
#define SLOPPY_BOOT_ART_H
struct sb_mask { short w, h; const unsigned char *a; };
/* One character: w 0 draws nothing; the pen moves adv16 / 16 px. The mask
 * starts SB_GLYPH_PAD columns left of the pen. */
struct sb_glyph { short w, adv16; const unsigned char *a; };
struct sb_font { short h, n; const struct sb_glyph *g; };
#define SB_GLYPH_PAD \(glyphPad)

"""
var total = 0
func pack(_ a: [UInt8], w: Int, h: Int) -> [UInt8] {
    let stride = (w + 1) / 2
    var bytes = [UInt8](repeating: 0, count: stride * h)
    for y in 0..<h {                                  // bitmap memory is top row first
        for x in 0..<w {
            let v = UInt8((Int(a[y * w + x]) * 15 + 127) / 255)
            bytes[y * stride + x / 2] |= x % 2 == 0 ? v << 4 : v
        }
    }
    return bytes
}
func array(_ name: String, _ bytes: [UInt8]) -> String {
    var s = "static const unsigned char \(name)[] = {"
    for (i, b) in bytes.enumerated() { s += (i % 24 == 0 ? "\n    " : "") + String(format: "0x%02x,", b) }
    return s + "\n};\n"
}
for m in masks {
    let bytes = pack(m.a, w: m.w, h: m.h)
    total += bytes.count
    out += array("sb_\(m.name)_a", bytes)
    out += "static const struct sb_mask sb_\(m.name) = { \(m.w), \(m.h), sb_\(m.name)_a };\n"
}
for (name, f) in glyphFonts {
    let t = glyphTable(f)
    var rows = ""
    for (i, g) in t.g.enumerated() {
        if g.w == 0 { rows += "    { 0, \(g.adv16), 0 },\n"; continue }
        let bytes = pack(g.a, w: g.w, h: t.h)
        total += bytes.count
        out += array("sb_\(name)_\(i)", bytes)
        rows += "    { \(g.w), \(g.adv16), sb_\(name)_\(i) },\n"
    }
    out += "static const struct sb_glyph sb_\(name)_g[] = {\n\(rows)};\n"
    out += "static const struct sb_font sb_\(name) = { \(t.h), \(t.g.count), sb_\(name)_g };\n"
}
out += "#endif\n"
try! out.write(to: root.appendingPathComponent("bootloader/sloppy_boot_art.h"), atomically: true, encoding: .utf8)
print("wrote \(masks.count) masks and \(glyphFonts.count) glyph tables, \(total) bytes")
