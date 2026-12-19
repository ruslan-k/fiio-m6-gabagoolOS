// The radio globe's card files, made once on a Mac (apps/sloppy/globe/, copied to .rockbox/globe/):
//   world.bin     "SLGW", width, height, then the world in equirectangular RGB565 (soft green
//                 blobs of land with a lit top-left edge, a pale shore, snow at the poles, sea),
//                 a plane of kinds (0 sea, 1 land, 2 shore) and a plane of countries (row + 1, 0 none)
//   countries.txt a country a line: ISO code, latitude, longitude, then its name in the player's
//                 languages (en es fr de he ar zh it nl pt pl cs ru ja), tab separated
//   dots.bin      the stations' places, latitude and longitude in hundredths of a degree (int16 pairs)
// From Natural Earth's 1:110m countries (public domain) and radio-browser.info's station list:
//   swiftc -O gen-globe.swift -o gen-globe
//   ./gen-globe ne_110m_admin_0_countries.geojson stations.json ../apps/sloppy/globe
import Foundation
import CoreGraphics

let args = CommandLine.arguments
guard args.count == 4 else { print("usage: gen-globe countries.geojson stations.json outdir"); exit(1) }
let out = URL(fileURLWithPath: args[3])
try? FileManager.default.createDirectory(at: out, withIntermediateDirectories: true)

// made at twice the size and halved, as the mockup (branding/radio-globe-mockups/folk.html) drew it
let BW = 2048, BH = 1024, W = 1024, H = 512

struct Country { var iso: String; var lat: Double; var lon: Double; var names: [String]; var rings: [[(Double, Double)]] }
let geo = try! JSONSerialization.jsonObject(with: Data(contentsOf: URL(fileURLWithPath: args[1]))) as! [String: Any]
var countries: [Country] = []
var land: [[(Double, Double)]] = []
let langs = ["EN", "ES", "FR", "DE", "HE", "AR", "ZH", "IT", "NL", "PT", "PL", "CS", "RU", "JA"]
for f in geo["features"] as! [[String: Any]] {
    let p = f["properties"] as! [String: Any], g = f["geometry"] as! [String: Any]
    var rings: [[(Double, Double)]] = []
    let polys: [[[[Double]]]] = (g["type"] as! String) == "Polygon"
        ? [g["coordinates"] as! [[[Double]]]] : g["coordinates"] as! [[[[Double]]]]
    for poly in polys { for ring in poly { rings.append(ring.map { ($0[0], $0[1]) }) } }
    land += rings
    let iso = p["ISO_A2_EH"] as? String ?? "-99"
    if iso.count != 2 { continue }           // places with no code of their own: land, no country
    let en = p["NAME"] as! String
    let names = langs.map { (p["NAME_" + $0] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? en }
    countries.append(Country(iso: iso, lat: p["LABEL_Y"] as! Double, lon: p["LABEL_X"] as! Double, names: names, rings: rings))
}
countries.sort { $0.iso < $1.iso }
precondition(countries.count < 255)

func context(_ w: Int, _ h: Int, aa: Bool) -> CGContext {
    let c = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w,
                      space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
    c.setShouldAntialias(aa)
    c.translateBy(x: 0, y: CGFloat(h)); c.scaleBy(x: 1, y: -1)   // row 0 the north, as the file goes
    return c
}
func path(_ rings: [[(Double, Double)]], _ w: Int, _ h: Int) -> CGPath {
    let p = CGMutablePath()
    for r in rings {
        for (i, (lo, la)) in r.enumerated() {
            let pt = CGPoint(x: (lo + 180) / 360 * Double(w), y: (90 - la) / 180 * Double(h))
            if i == 0 { p.move(to: pt) } else { p.addLine(to: pt) }
        }
        p.closeSubpath()
    }
    return p
}
func pixels(_ c: CGContext, _ w: Int, _ h: Int) -> [UInt8] {
    let d = c.data!.assumingMemoryBound(to: UInt8.self)
    return Array(UnsafeBufferPointer(start: d, count: w * h))
}
// three box blurs, about a Gaussian of sigma r, wrapping round east to west
func blur(_ a: [UInt8], _ w: Int, _ h: Int, _ r: Int) -> [UInt8] {
    var v = a.map { Int($0) }
    for _ in 0..<3 {
        var t = v
        for y in 0..<h {
            var s = 0
            for k in -r...r { s += v[y * w + ((k + w) % w)] }
            for x in 0..<w {
                t[y * w + x] = s / (2 * r + 1)
                s += v[y * w + (x + r + 1) % w] - v[y * w + (x - r + w) % w]
            }
        }
        for x in 0..<w {
            var s = 0
            for k in -r...r { s += t[min(max(k, 0), h - 1) * w + x] }
            for y in 0..<h {
                v[y * w + x] = s / (2 * r + 1)
                s += t[min(y + r + 1, h - 1) * w + x] - t[max(y - r, 0) * w + x]
            }
        }
    }
    return v.map { UInt8($0) }
}
// the mockup's blobs: the land grown by a stroke, softened, cut at 110 of 255
func blob(_ grow: Double) -> [Bool] {
    let c = context(BW, BH, aa: true)
    c.setFillColor(gray: 1, alpha: 1); c.setStrokeColor(gray: 1, alpha: 1)
    c.setLineJoin(.round); c.setLineWidth(CGFloat(grow))
    let p = path(land, BW, BH)
    c.addPath(p); c.fillPath()
    if grow > 0 { c.addPath(p); c.strokePath() }
    return blur(pixels(c, BW, BH), BW, BH, 5).map { $0 > 110 }   // three passes of 5: about the mockup's 9 px blur
}
let isLand = blob(6), isShore = blob(26)

// countries: each filled with its row + 1, no softening
let cc = context(BW, BH, aa: false)
for (i, c) in countries.enumerated() {
    cc.setFillColor(gray: CGFloat(i + 1) / 255, alpha: 1)
    cc.addPath(path(c.rings, BW, BH)); cc.fillPath()
}
let cmap = pixels(cc, BW, BH)

let sea = (80, 160, 220), shore = (150, 214, 226), green = (96, 176, 118), lit = (140, 206, 140), snow = (236, 244, 248)
var rgb = [UInt16](repeating: 0, count: W * H), kind = [UInt8](repeating: 0, count: W * H), who = [UInt8](repeating: 0, count: W * H)
func at(_ m: [Bool], _ x: Int, _ y: Int) -> Bool { m[min(max(y, 0), BH - 1) * BW + ((x % BW) + BW) % BW] }
for y in 0..<H {
    for x in 0..<W {
        var r = 0, g = 0, b = 0, lands = 0, shores = 0
        for dy in 0..<2 { for dx in 0..<2 {
            let bx = 2 * x + dx, by = 2 * y + dy
            let lat = 90 - (Double(by) + 0.5) / Double(BH) * 180
            var col = sea
            if at(isLand, bx, by) {
                lands += 1
                let edgeLit = !at(isLand, bx - 14, by - 14)   // cut-paper light along the top-left edge
                let lon = (Double(bx) + 0.5) / Double(BW) * 360 - 180
                let snowLine = 68 + 2.2 * sin(lon * .pi / 36) + 1.3 * sin(lon * .pi / 13 + 1)   // a wavy edge, not a ruler's
                col = abs(lat) >= snowLine ? snow : edgeLit ? lit : green
            } else if at(isShore, bx, by) { shores += 1; col = shore }
            r += col.0; g += col.1; b += col.2
        } }
        r /= 4; g /= 4; b /= 4
        let o = y * W + x
        rgb[o] = UInt16((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3))
        kind[o] = lands >= 2 ? 1 : shores + lands >= 2 ? 2 : 0
        who[o] = cmap[2 * y * BW + 2 * x]
    }
}
var world = Data("SLGW".utf8)
for v in [UInt16(W), UInt16(H)] { withUnsafeBytes(of: v.littleEndian) { world.append(contentsOf: $0) } }
rgb.withUnsafeBytes { world.append(contentsOf: $0) }   // little-endian, as the R1 reads it
world.append(contentsOf: kind)
world.append(contentsOf: who)
try! world.write(to: out.appendingPathComponent("world.bin"))

var txt = ""
for c in countries {
    txt += "\(c.iso)\t\(String(format: "%.2f", c.lat))\t\(String(format: "%.2f", c.lon))\t"
    txt += c.names.map { $0.replacingOccurrences(of: "\t", with: " ") }.joined(separator: "\t") + "\n"
}
try! txt.write(to: out.appendingPathComponent("countries.txt"), atomically: true, encoding: .utf8)

// stations: one dot each two degrees, the most listened first (the mockup's few, not a crowd)
let st = try! JSONSerialization.jsonObject(with: Data(contentsOf: URL(fileURLWithPath: args[2]))) as! [[String: Any]]
var seen = Set<Int>(), dots = Data()
for s in st {
    guard let la = s["geo_lat"] as? Double, let lo = s["geo_long"] as? Double, abs(la) <= 90, abs(lo) <= 180 else { continue }
    let key = Int((la + 90) / 2) * 1000 + Int((lo + 180) / 2)
    if !seen.insert(key).inserted { continue }
    for v in [Int16(la * 100), Int16(lo * 100)] { withUnsafeBytes(of: v.littleEndian) { dots.append(contentsOf: $0) } }
}
try! dots.write(to: out.appendingPathComponent("dots.bin"))
print("world \(W)x\(H) \(world.count) bytes, \(countries.count) countries, \(dots.count / 4) dots")
