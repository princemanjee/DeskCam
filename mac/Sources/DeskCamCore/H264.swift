import Foundation

/// The pictures of docs/protocol.md, section 7: H.264 in Annex B form, checked before a decoder sees them.
public enum H264 {
    static func check(_ data: ArraySlice<UInt8>, isKey: Bool, size: FrameSize) throws {
        let units = try split(data)
        for unit in units {
            try need(unit.count >= 2 && unit.first! < 0x80 && [1, 5, 6, 7, 8, 9, 12].contains(kind(unit)), .nal)
        }
        // Without the extras a key frame is 7 8 5 5..., any other frame 1 1...
        let order = units.map(kind).filter { ![6, 9, 12].contains($0) }
        if isKey {
            try need(order.count >= 3 && order[0] == 7 && order[1] == 8 && order[2...].allSatisfy { $0 == 5 }, .key)
            try checkSPS(units.first { kind($0) == 7 }!, size)
        } else {
            try need(!order.isEmpty && order.allSatisfy { $0 == 1 }, .key)
        }
    }

    /// The type of a unit that is not empty.
    public static func kind(_ unit: ArraySlice<UInt8>) -> UInt8 { unit.first! & 31 }

    /// The units without their start codes, which may have 3 or 4 bytes. Zero bytes after a unit belong to nothing.
    public static func split(_ data: ArraySlice<UInt8>) throws -> [ArraySlice<UInt8>] {
        var starts: [Int] = []
        data.withUnsafeBufferPointer { d in
            var i = 0
            while i + 2 < d.count {
                if d[i + 2] > 1 {
                    i += 3 // no start code can begin at any of these
                } else if d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1 {
                    starts.append(data.startIndex + i + 3)
                    i += 3
                } else {
                    i += 1
                }
            }
        }
        let first = starts.first.map { $0 - data.startIndex }
        try need(first == 3 || (first == 4 && data.first == 0), .startCode)
        return starts.indices.map { n in
            var end = n + 1 < starts.count ? starts[n + 1] - 3 : data.endIndex
            while end > starts[n] && data[end - 1] == 0 { end -= 1 }
            return data[starts[n]..<end]
        }
    }

    /// Refuses every sequence parameter set that is not plain 8 bit 4:2:0 in exactly the announced size.
    private static func checkSPS(_ unit: ArraySlice<UInt8>, _ size: FrameSize) throws {
        var bits = Bits(unit.dropFirst())
        let profile = try bits.read(8)
        try need([66, 77, 100].contains(profile), .sps)
        _ = try bits.read(16) // constraint flags, level
        _ = try bits.exp(max: 31)
        if profile == 100 {
            try need(try bits.exp(max: 3) == 1, .sps) // 4:2:0
            _ = try bits.exp(max: 0) // luma, 8 bit
            _ = try bits.exp(max: 0) // chroma, 8 bit
            try need(try bits.read(1) == 0, .sps) // lossless
            try need(try bits.read(1) == 0, .sps) // scaling matrix
        }
        _ = try bits.exp(max: 12)
        let order = try bits.exp(max: 2)
        try need(order != 1, .sps)
        if order == 0 { _ = try bits.exp(max: 12) }
        _ = try bits.exp(max: 16) // reference frames
        _ = try bits.read(1)
        let codedWidth = (try bits.exp(max: 65534) + 1) * 16
        let codedHeight = (try bits.exp(max: 65534) + 1) * 16
        try need(try bits.read(1) == 1, .sps) // whole frames, not fields
        _ = try bits.read(1)
        var crop = [0, 0, 0, 0]
        if try bits.read(1) == 1 { crop = try crop.map { _ in try bits.exp(max: 65534) } }
        _ = try bits.read(1) // is there a VUI; what is in it does not matter
        // The coded size too: a small crop of a giant picture costs as much as the giant picture.
        try need(codedWidth == (size.width + 15) / 16 * 16 && codedHeight == (size.height + 15) / 16 * 16, .spsSize)
        try need(codedWidth - 2 * (crop[0] + crop[1]) == size.width && codedHeight - 2 * (crop[2] + crop[3]) == size.height, .spsSize)
    }

    private struct Bits {
        private var raw: [UInt8] = []
        private var at = 0

        init(_ unit: ArraySlice<UInt8>) {
            var zeros = 0
            for b in unit {
                if zeros >= 2 && b == 3 { // the 03 of 00 00 03 is not data
                    zeros = 0
                    continue
                }
                zeros = b == 0 ? zeros + 1 : 0
                raw.append(b)
            }
        }

        mutating func read(_ count: Int) throws -> Int {
            var value = 0
            for _ in 0..<count {
                try need(at / 8 < raw.count, .sps)
                value = value * 2 + Int(raw[at / 8] >> (7 - at % 8) & 1)
                at += 1
            }
            return value
        }

        mutating func exp(max: Int) throws -> Int {
            var zeros = 0
            while try read(1) == 0 {
                zeros += 1
                try need(zeros <= 16, .sps)
            }
            let value = (1 << zeros) - 1 + (try read(zeros))
            try need(value <= max, .sps)
            return value
        }
    }
}
