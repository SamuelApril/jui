// RFC 1950 zlib streams around RFC 1951 deflate, written for JUI so callers
// need no third-party compressor.
//
// Decoding follows the structure of Mark Adler's puff reference decoder:
// canonical Huffman tables stored as per-length counts plus a sorted symbol
// list, decoded one bit at a time. That is slower than zlib's table lookup
// but small, allocation-free per block and exact. Every stream is checked
// against its Adler-32 trailer and an output limit.
//
// Encoding is greedy LZ77 over a 32 KiB window (3-byte hash chains whose
// depth follows the level) and per-block selection between stored, fixed
// Huffman and dynamic Huffman encodings, whichever is smallest. Dynamic code
// lengths are limited to 15 bits (7 for the code-length alphabet) by
// flattening frequencies until the tree fits, which converges because equal
// frequencies give a balanced tree.
#include <jui.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <queue>
#include <stdexcept>
#include <vector>

namespace jui {
namespace {
constexpr uint16_t lengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                     35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                     3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t distanceBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                       193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                       6145, 8193, 12289, 16385, 24577};
constexpr uint8_t distanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                       7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// Order in which code-length code lengths are transmitted.
constexpr uint8_t lengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

uint32_t adler32(std::string_view bytes) noexcept {
    uint32_t a = 1, b = 0;
    size_t at = 0;
    while (at < bytes.size()) {
        // 5552 is the largest run before b can overflow 32 bits.
        const size_t end = std::min(bytes.size(), at + 5552);
        for (; at < end; ++at) {
            a += uint8_t(bytes[at]);
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    return b << 16 | a;
}

// ---------------------------------------------------------------- decoding

struct BitReader {
    const uint8_t *data;
    size_t size, at = 0;
    uint32_t buffer = 0;
    int count = 0;
    bool failed = false;
    // Reads need (<= 16) bits, least significant first.
    int bits(int need) noexcept {
        uint32_t value = buffer;
        while (count < need) {
            if (at >= size) { failed = true; return 0; }
            value |= uint32_t(data[at++]) << count;
            count += 8;
        }
        buffer = value >> need;
        count -= need;
        return int(value & ((1u << need) - 1));
    }
};

struct Huffman {
    std::array<uint16_t, 16> count{};
    std::array<uint16_t, 288> symbol{};
    // False when the lengths over-subscribe the code space.
    bool build(const uint8_t *lengths, int n) noexcept {
        count.fill(0);
        for (int i = 0; i < n; ++i) ++count[lengths[i]];
        if (count[0] == n) return true; // No codes; decoding any symbol fails.
        int left = 1;
        for (int len = 1; len < 16; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return false;
        }
        std::array<uint16_t, 16> offset{};
        for (int len = 1; len < 15; ++len) offset[len + 1] = uint16_t(offset[len] + count[len]);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbol[offset[lengths[i]]++] = uint16_t(i);
        return true;
    }
    int decode(BitReader &in) const noexcept {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= in.bits(1);
            if (in.failed) return -1;
            const int n = count[len];
            if (code - n < first) return symbol[index + (code - first)];
            index += n;
            first += n;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

bool inflateCodes(BitReader &in, std::string &out, size_t limit, const Huffman &lengths, const Huffman &distances) {
    for (;;) {
        int symbol = lengths.decode(in);
        if (symbol < 0) return false;
        if (symbol < 256) {
            if (out.size() >= limit) return false;
            out.push_back(char(symbol));
            continue;
        }
        if (symbol == 256) return true;
        symbol -= 257;
        if (symbol >= 29) return false;
        const size_t length = lengthBase[symbol] + size_t(in.bits(lengthExtra[symbol]));
        const int code = distances.decode(in);
        if (code < 0 || code >= 30) return false;
        const size_t distance = distanceBase[code] + size_t(in.bits(distanceExtra[code]));
        if (in.failed || distance > out.size() || out.size() + length > limit) return false;
        // Byte-wise copy: the source may overlap the bytes being written.
        size_t from = out.size() - distance;
        for (size_t i = 0; i < length; ++i) out.push_back(out[from++]);
    }
}

bool inflateStream(BitReader &in, std::string &out, size_t limit) {
    static const auto fixed = [] {
        std::pair<Huffman, Huffman> tables;
        uint8_t lengths[288];
        for (int i = 0; i < 144; ++i) lengths[i] = 8;
        for (int i = 144; i < 256; ++i) lengths[i] = 9;
        for (int i = 256; i < 280; ++i) lengths[i] = 7;
        for (int i = 280; i < 288; ++i) lengths[i] = 8;
        tables.first.build(lengths, 288);
        for (int i = 0; i < 30; ++i) lengths[i] = 5;
        tables.second.build(lengths, 30);
        return tables;
    }();
    for (;;) {
        const int last = in.bits(1);
        const int type = in.bits(2);
        if (in.failed) return false;
        if (type == 0) {
            // Stored: drop the partial byte, then LEN and its complement.
            in.buffer = 0;
            in.count = 0;
            if (in.size - in.at < 4) return false;
            const size_t length = in.data[in.at] | size_t(in.data[in.at + 1]) << 8;
            const size_t check = in.data[in.at + 2] | size_t(in.data[in.at + 3]) << 8;
            in.at += 4;
            if (length != (~check & 0xffff) || in.size - in.at < length || out.size() + length > limit) return false;
            out.append(reinterpret_cast<const char *>(in.data + in.at), length);
            in.at += length;
        } else if (type == 1) {
            if (!inflateCodes(in, out, limit, fixed.first, fixed.second)) return false;
        } else if (type == 2) {
            const int nlen = in.bits(5) + 257, ndist = in.bits(5) + 1, ncode = in.bits(4) + 4;
            if (in.failed || nlen > 286 || ndist > 30) return false;
            uint8_t lengths[320]{};
            for (int i = 0; i < ncode; ++i) lengths[lengthOrder[i]] = uint8_t(in.bits(3));
            Huffman codes;
            if (in.failed || !codes.build(lengths, 19)) return false;
            std::fill(std::begin(lengths), std::end(lengths), uint8_t(0));
            for (int at = 0; at < nlen + ndist;) {
                int symbol = codes.decode(in);
                if (symbol < 0) return false;
                if (symbol < 16) { lengths[at++] = uint8_t(symbol); continue; }
                uint8_t value = 0;
                int repeat;
                if (symbol == 16) {
                    if (!at) return false;
                    value = lengths[at - 1];
                    repeat = 3 + in.bits(2);
                } else if (symbol == 17) repeat = 3 + in.bits(3);
                else repeat = 11 + in.bits(7);
                if (in.failed || at + repeat > nlen + ndist) return false;
                while (repeat--) lengths[at++] = value;
            }
            if (!lengths[256]) return false; // No end-of-block code.
            Huffman literal, distance;
            if (!literal.build(lengths, nlen) || !distance.build(lengths + nlen, ndist)) return false;
            if (!inflateCodes(in, out, limit, literal, distance)) return false;
        } else return false;
        if (last) return true;
    }
}

// ---------------------------------------------------------------- encoding

struct BitWriter {
    std::string &out;
    uint64_t buffer = 0;
    int count = 0;
    void put(uint32_t value, int bits) {
        buffer |= uint64_t(value) << count;
        count += bits;
        while (count >= 8) {
            out.push_back(char(buffer & 0xff));
            buffer >>= 8;
            count -= 8;
        }
    }
    void align() {
        if (count) put(0, 8 - count);
    }
};

uint32_t reverse(uint32_t code, int length) noexcept {
    uint32_t out = 0;
    for (int i = 0; i < length; ++i, code >>= 1) out = out << 1 | (code & 1);
    return out;
}

// Canonical codes, bit-reversed for the LSB-first stream.
void canonical(const uint8_t *lengths, int n, uint16_t *codes) {
    uint16_t counts[16]{}, next[16]{};
    for (int i = 0; i < n; ++i) ++counts[lengths[i]];
    counts[0] = 0;
    uint16_t code = 0;
    for (int len = 1; len < 16; ++len) {
        code = uint16_t((code + counts[len - 1]) << 1);
        next[len] = code;
    }
    for (int i = 0; i < n; ++i)
        if (lengths[i]) codes[i] = uint16_t(reverse(next[lengths[i]]++, lengths[i]));
}

// Huffman code lengths no longer than limit; at least two codes are assigned
// so that every decoder sees a complete code.
void codeLengths(const uint32_t *frequency, int n, int limit, uint8_t *lengths) {
    std::vector<uint32_t> weights(frequency, frequency + n);
    int used = 0;
    for (int i = 0; i < n; ++i) used += weights[i] != 0;
    for (int i = 0; used < 2 && i < n; ++i)
        if (!weights[i]) { weights[i] = 1; ++used; }
    for (;;) {
        struct Node { uint32_t weight; int parent; };
        std::vector<Node> nodes;
        nodes.reserve(size_t(2 * n));
        std::vector<int> leaf(size_t(n), -1);
        using Entry = std::pair<uint32_t, int>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        for (int i = 0; i < n; ++i)
            if (weights[i]) {
                leaf[size_t(i)] = int(nodes.size());
                queue.push({weights[i], int(nodes.size())});
                nodes.push_back({weights[i], -1});
            }
        while (queue.size() > 1) {
            const auto a = queue.top(); queue.pop();
            const auto b = queue.top(); queue.pop();
            const int parent = int(nodes.size());
            nodes.push_back({a.first + b.first, -1});
            nodes[size_t(a.second)].parent = parent;
            nodes[size_t(b.second)].parent = parent;
            queue.push({a.first + b.first, parent});
        }
        int longest = 0;
        for (int i = 0; i < n; ++i) {
            int depth = 0;
            for (int at = leaf[size_t(i)]; at >= 0 && nodes[size_t(at)].parent >= 0; at = nodes[size_t(at)].parent) ++depth;
            lengths[i] = uint8_t(depth);
            longest = std::max(longest, depth);
        }
        if (longest <= limit) return;
        // Flatten the distribution and try again.
        for (auto &weight : weights)
            if (weight) weight = (weight >> 1) | 1;
    }
}

int lengthCode(int length) noexcept {
    if (length == 258) return 28;
    int code = 0;
    while (code < 27 && lengthBase[code + 1] <= length) ++code;
    return code;
}
int distanceCode(int distance) noexcept {
    int code = 0;
    while (code < 29 && distanceBase[code + 1] <= distance) ++code;
    return code;
}

// A token is a literal byte, or bit 31 set with length in bits 16..24 and
// the distance in bits 0..15.
constexpr uint32_t matchFlag = 0x80000000u;

struct Block {
    std::vector<uint32_t> tokens;
    size_t start = 0, end = 0; // Source bytes covered, for stored blocks.
};

void writeTokens(BitWriter &bits, const std::vector<uint32_t> &tokens, const uint16_t *literalCodes,
                 const uint8_t *literalLengths, const uint16_t *distanceCodes, const uint8_t *distanceLengths) {
    for (const auto token : tokens) {
        if (!(token & matchFlag)) {
            bits.put(literalCodes[token], literalLengths[token]);
            continue;
        }
        const int length = int(token >> 16 & 0x1ff), distance = int(token & 0xffff);
        const int lc = lengthCode(length), dc = distanceCode(distance);
        bits.put(literalCodes[257 + lc], literalLengths[257 + lc]);
        if (lengthExtra[lc]) bits.put(uint32_t(length - lengthBase[lc]), lengthExtra[lc]);
        bits.put(distanceCodes[dc], distanceLengths[dc]);
        if (distanceExtra[dc]) bits.put(uint32_t(distance - distanceBase[dc]), distanceExtra[dc]);
    }
    bits.put(literalCodes[256], literalLengths[256]);
}

void writeBlock(BitWriter &bits, std::string_view source, const Block &block, bool last) {
    uint32_t literalFrequency[286]{}, distanceFrequency[30]{};
    uint64_t extra = 0;
    for (const auto token : block.tokens) {
        if (!(token & matchFlag)) { ++literalFrequency[token]; continue; }
        const int lc = lengthCode(int(token >> 16 & 0x1ff)), dc = distanceCode(int(token & 0xffff));
        ++literalFrequency[257 + lc];
        ++distanceFrequency[dc];
        extra += lengthExtra[lc] + distanceExtra[dc];
    }
    literalFrequency[256] = 1;

    // Fixed Huffman.
    static const auto fixed = [] {
        struct Tables { uint8_t literalLengths[288], distanceLengths[30]; uint16_t literalCodes[288], distanceCodes[30]; } t{};
        for (int i = 0; i < 288; ++i) t.literalLengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        for (auto &l : t.distanceLengths) l = 5;
        canonical(t.literalLengths, 288, t.literalCodes);
        canonical(t.distanceLengths, 30, t.distanceCodes);
        return t;
    }();
    uint64_t fixedBits = 3 + extra;
    for (int i = 0; i < 286; ++i) fixedBits += uint64_t(literalFrequency[i]) * fixed.literalLengths[i];
    for (int i = 0; i < 30; ++i) fixedBits += uint64_t(distanceFrequency[i]) * 5;

    // Dynamic Huffman.
    uint8_t literalLengths[286]{}, distanceLengths[30]{};
    codeLengths(literalFrequency, 286, 15, literalLengths);
    codeLengths(distanceFrequency, 30, 15, distanceLengths);
    int nlen = 286, ndist = 30;
    while (nlen > 257 && !literalLengths[nlen - 1]) --nlen;
    while (ndist > 1 && !distanceLengths[ndist - 1]) --ndist;
    uint8_t all[316];
    std::copy(literalLengths, literalLengths + nlen, all);
    std::copy(distanceLengths, distanceLengths + ndist, all + nlen);
    // Run-length encode the code lengths: (symbol, extra value) pairs.
    std::vector<std::pair<int, int>> runs;
    for (int at = 0, total = nlen + ndist; at < total;) {
        const uint8_t value = all[at];
        int run = 1;
        while (at + run < total && all[at + run] == value) ++run;
        at += run;
        if (!value) {
            while (run >= 11) { const int n = std::min(run, 138); runs.push_back({18, n - 11}); run -= n; }
            if (run >= 3) { runs.push_back({17, run - 3}); run = 0; }
            while (run--) runs.push_back({0, 0});
        } else {
            runs.push_back({value, 0});
            --run;
            while (run >= 3) { const int n = std::min(run, 6); runs.push_back({16, n - 3}); run -= n; }
            while (run--) runs.push_back({value, 0});
        }
    }
    uint32_t codeFrequency[19]{};
    for (const auto &run : runs) ++codeFrequency[run.first];
    uint8_t codeLengthLengths[19]{};
    codeLengths(codeFrequency, 19, 7, codeLengthLengths);
    int ncode = 19;
    while (ncode > 4 && !codeLengthLengths[lengthOrder[ncode - 1]]) --ncode;
    uint64_t dynamicBits = 3 + 5 + 5 + 4 + 3 * uint64_t(ncode) + extra;
    for (const auto &run : runs)
        dynamicBits += codeLengthLengths[run.first] + (run.first == 16 ? 2 : run.first == 17 ? 3 : run.first == 18 ? 7 : 0);
    for (int i = 0; i < nlen; ++i) dynamicBits += uint64_t(literalFrequency[i]) * literalLengths[i];
    for (int i = 0; i < ndist; ++i) dynamicBits += uint64_t(distanceFrequency[i]) * distanceLengths[i];

    const size_t raw = block.end - block.start;
    const uint64_t storedBits = 8 * (raw + 5 * (raw / 65535 + 1)) + 7;

    if (storedBits <= fixedBits && storedBits <= dynamicBits) {
        size_t at = block.start;
        do {
            const size_t n = std::min<size_t>(65535, block.end - at);
            const bool final = last && at + n == block.end;
            bits.put(final ? 1 : 0, 3);
            bits.align();
            bits.put(uint32_t(n), 16);
            bits.put(uint32_t(~n & 0xffff), 16);
            bits.out.append(source.substr(at, n));
            at += n;
        } while (at < block.end);
        return;
    }
    if (fixedBits <= dynamicBits) {
        bits.put(last ? 1 : 0, 1);
        bits.put(1, 2);
        writeTokens(bits, block.tokens, fixed.literalCodes, fixed.literalLengths, fixed.distanceCodes, fixed.distanceLengths);
        return;
    }
    uint16_t literalCodes[286]{}, distanceCodes[30]{}, codeCodes[19]{};
    canonical(literalLengths, 286, literalCodes);
    canonical(distanceLengths, 30, distanceCodes);
    canonical(codeLengthLengths, 19, codeCodes);
    bits.put(last ? 1 : 0, 1);
    bits.put(2, 2);
    bits.put(uint32_t(nlen - 257), 5);
    bits.put(uint32_t(ndist - 1), 5);
    bits.put(uint32_t(ncode - 4), 4);
    for (int i = 0; i < ncode; ++i) bits.put(codeLengthLengths[lengthOrder[i]], 3);
    for (const auto &run : runs) {
        bits.put(codeCodes[run.first], codeLengthLengths[run.first]);
        if (run.first == 16) bits.put(uint32_t(run.second), 2);
        else if (run.first == 17) bits.put(uint32_t(run.second), 3);
        else if (run.first == 18) bits.put(uint32_t(run.second), 7);
    }
    writeTokens(bits, block.tokens, literalCodes, literalLengths, distanceCodes, distanceLengths);
}
} // namespace

std::string zlibCompress(std::string_view bytes, int level) {
    if (bytes.size() > 0xffffffffu) throw std::length_error("zlibCompress input exceeds 4 GiB");
    level = std::clamp(level, 0, 9);
    std::string out;
    out.reserve(bytes.size() / 2 + 64);
    // CMF: deflate with a 32 KiB window. FLG carries FLEVEL and the check bits.
    const uint8_t flags = level < 2 ? 0x01 : level < 6 ? 0x5e : level == 6 ? 0x9c : 0xda;
    out.push_back(char(0x78));
    out.push_back(char(flags));
    BitWriter bits{out};
    const auto *data = reinterpret_cast<const uint8_t *>(bytes.data());
    const size_t n = bytes.size();
    if (!level || n < 4) {
        size_t at = 0;
        do {
            const size_t count = std::min<size_t>(65535, n - at);
            bits.put(at + count == n ? 1 : 0, 3);
            bits.align();
            bits.put(uint32_t(count), 16);
            bits.put(uint32_t(~count & 0xffff), 16);
            out.append(bytes.substr(at, count));
            at += count;
        } while (at < n);
    } else {
        static constexpr int chains[10] = {0, 4, 8, 16, 32, 64, 128, 256, 1024, 4096};
        const int chainLimit = chains[level];
        const size_t nice = level <= 3 ? 32 : level <= 6 ? 128 : 258;
        constexpr uint32_t windowSize = 32768, windowMask = windowSize - 1, none = 0xffffffffu;
        constexpr uint32_t hashMask = (1u << 15) - 1;
        std::vector<uint32_t> head(hashMask + 1, none), previous(windowSize, none);
        const auto hash = [&](size_t at) { return (uint32_t(data[at]) << 10 ^ uint32_t(data[at + 1]) << 5 ^ data[at + 2]) & hashMask; };
        const auto insert = [&](size_t at) {
            if (at + 2 >= n) return;
            const auto h = hash(at);
            previous[at & windowMask] = head[h];
            head[h] = uint32_t(at);
        };
        Block block;
        block.tokens.reserve(16384);
        size_t at = 0;
        while (at < n) {
            size_t bestLength = 0, bestDistance = 0;
            if (at + 2 < n) {
                const size_t maxLength = std::min<size_t>(258, n - at);
                uint32_t candidate = head[hash(at)];
                for (int chain = chainLimit; candidate != none && chain > 0; --chain) {
                    const size_t distance = at - candidate;
                    if (distance > windowSize) break;
                    if (data[candidate + bestLength] == data[at + bestLength]) {
                        size_t length = 0;
                        while (length < maxLength && data[candidate + length] == data[at + length]) ++length;
                        if (length > bestLength) {
                            bestLength = length;
                            bestDistance = distance;
                            if (length >= nice) break;
                        }
                    }
                    const uint32_t next = previous[candidate & windowMask];
                    if (next == none || next >= candidate) break;
                    candidate = next;
                }
            }
            if (bestLength >= 3) {
                block.tokens.push_back(matchFlag | uint32_t(bestLength) << 16 | uint32_t(bestDistance));
                for (size_t i = 0; i < bestLength; ++i) insert(at + i);
                at += bestLength;
            } else {
                block.tokens.push_back(data[at]);
                insert(at);
                ++at;
            }
            if (block.tokens.size() >= 16384 || at >= n) {
                block.end = at;
                writeBlock(bits, bytes, block, at >= n);
                block.tokens.clear();
                block.start = at;
            }
        }
    }
    bits.align();
    const auto check = adler32(bytes);
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(char(check >> shift & 0xff));
    return out;
}

std::optional<std::string> zlibDecompress(std::string_view stream, size_t limit) {
    if (stream.size() < 6) return std::nullopt;
    const auto *data = reinterpret_cast<const uint8_t *>(stream.data());
    // Deflate method, window <= 32 KiB, valid check bits, no preset dictionary.
    if ((data[0] & 0x0f) != 8 || (data[0] >> 4) > 7 || (data[0] << 8 | data[1]) % 31 || (data[1] & 0x20))
        return std::nullopt;
    BitReader in{data + 2, stream.size() - 2};
    std::string out;
    try {
        if (!inflateStream(in, out, limit)) return std::nullopt;
    } catch (const std::bad_alloc &) {
        return std::nullopt;
    }
    if (in.size - in.at < 4) return std::nullopt;
    const uint32_t check = uint32_t(in.data[in.at]) << 24 | uint32_t(in.data[in.at + 1]) << 16 |
                           uint32_t(in.data[in.at + 2]) << 8 | in.data[in.at + 3];
    if (check != adler32(out)) return std::nullopt;
    return out;
}
std::string packBlock(std::string_view bytes, int level) {
    const auto size = uint32_t(bytes.size());
    std::string out{char(size >> 24), char(size >> 16), char(size >> 8), char(size)};
    if (!bytes.empty()) out += zlibCompress(bytes, level);
    return out;
}

std::optional<std::string> unpackBlock(std::string_view block, uint32_t maximum) {
    if (block.size() < 4) return std::nullopt;
    const auto *p = reinterpret_cast<const uint8_t *>(block.data());
    const uint32_t size = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    if (size > maximum) return std::nullopt;
    if (!size) return block.size() == 4 ? std::optional<std::string>(std::string()) : std::nullopt;
    auto out = zlibDecompress(block.substr(4), size);
    if (!out || out->size() != size) return std::nullopt;
    return out;
}
} // namespace jui
