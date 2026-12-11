// CPCSyntaxError: animated GIF (GIF89a) writer (see gif_encode.h). From Julien Cegarra (PR #6).
#include "gif_encode.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_map>

namespace cpcse {

namespace {

inline uint32_t maskRgb(uint32_t p) { return p & 0x00ffffffu; }
inline int rgbR(uint32_t p) { return (int)(p & 0xffu); }
inline int rgbG(uint32_t p) { return (int)((p >> 8) & 0xffu); }
inline int rgbB(uint32_t p) { return (int)((p >> 16) & 0xffu); }

int bitsForCount(size_t n) {
    int b = 1;
    while ((size_t(1) << b) < n && b < 8) b++;
    return b;
}

// Fast 256-colour median-cut quantiser over a 5-bit-per-channel RGB histogram.
void quantizeMedianCut(const std::vector<uint32_t>& rectPixels,
                       std::vector<uint32_t>& palette,
                       int& outBits,
                       std::vector<uint8_t>& outIndices) {
    struct Bin {
        uint64_t count = 0, rSum = 0, gSum = 0, bSum = 0;
        uint8_t r5 = 0, g5 = 0, b5 = 0;
    };
    std::vector<Bin> hist(32768);
    std::vector<int> active;
    active.reserve(2048);
    for (uint32_t p : rectPixels) {
        const int r = rgbR(p), g = rgbG(p), b = rgbB(p);
        const int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        Bin& bn = hist[(size_t)key];
        if (bn.count == 0) {
            bn.r5 = (uint8_t)(r >> 3);
            bn.g5 = (uint8_t)(g >> 3);
            bn.b5 = (uint8_t)(b >> 3);
            active.push_back(key);
        }
        bn.count++;
        bn.rSum += (uint64_t)r;
        bn.gSum += (uint64_t)g;
        bn.bSum += (uint64_t)b;
    }

    struct Box {
        size_t begin = 0, end = 0;
        uint64_t totalCount = 0;
        int rMin = 31, rMax = 0, gMin = 31, gMax = 0, bMin = 31, bMax = 0;
        int span() const { return std::max({ rMax - rMin, gMax - gMin, bMax - bMin }); }
        int axis() const {
            const int sr = rMax - rMin, sg = gMax - gMin, sb = bMax - bMin;
            if (sr >= sg && sr >= sb) return 0;
            if (sg >= sb) return 1;
            return 2;
        }
    };
    auto fitBox = [&](size_t begin, size_t end) {
        Box bx;
        bx.begin = begin; bx.end = end;
        for (size_t i = begin; i < end; i++) {
            const Bin& bn = hist[(size_t)active[i]];
            bx.totalCount += bn.count;
            bx.rMin = std::min(bx.rMin, (int)bn.r5); bx.rMax = std::max(bx.rMax, (int)bn.r5);
            bx.gMin = std::min(bx.gMin, (int)bn.g5); bx.gMax = std::max(bx.gMax, (int)bn.g5);
            bx.bMin = std::min(bx.bMin, (int)bn.b5); bx.bMax = std::max(bx.bMax, (int)bn.b5);
        }
        return bx;
    };

    std::vector<Box> boxes;
    boxes.reserve(256);
    boxes.push_back(fitBox(0, active.size()));

    while (boxes.size() < 256) {
        int best = -1, bestSpan = 0;
        for (size_t i = 0; i < boxes.size(); i++) {
            if (boxes[i].end - boxes[i].begin <= 1) continue;
            const int sp = boxes[i].span();
            if (sp > bestSpan) { bestSpan = sp; best = (int)i; }
        }
        if (best < 0) break;
        Box b = boxes[(size_t)best];
        const int ax = b.axis();
        std::sort(active.begin() + (std::ptrdiff_t)b.begin, active.begin() + (std::ptrdiff_t)b.end,
                  [&](int a, int c) {
                      const Bin& ba = hist[(size_t)a];
                      const Bin& bc = hist[(size_t)c];
                      return ax == 0 ? ba.r5 < bc.r5 : ax == 1 ? ba.g5 < bc.g5 : ba.b5 < bc.b5;
                  });
        uint64_t half = b.totalCount / 2, acc = 0;
        size_t mid = b.begin + 1;
        for (size_t i = b.begin; i + 1 < b.end; i++) {
            acc += hist[(size_t)active[i]].count;
            mid = i + 1;
            if (acc >= half) break;
        }
        boxes[(size_t)best] = fitBox(b.begin, mid);
        boxes.push_back(fitBox(mid, b.end));
    }

    outBits = bitsForCount(boxes.size());
    const size_t palSize = size_t(1) << outBits;
    palette.assign(palSize, 0);
    std::vector<uint8_t> lut(32768, 0);
    for (size_t bi = 0; bi < boxes.size(); bi++) {
        uint64_t c = 0, rs = 0, gs = 0, bs = 0;
        for (size_t i = boxes[bi].begin; i < boxes[bi].end; i++) {
            const int key = active[i];
            const Bin& bn = hist[(size_t)key];
            c += bn.count; rs += bn.rSum; gs += bn.gSum; bs += bn.bSum;
            lut[(size_t)key] = (uint8_t)bi;
        }
        if (c > 0) {
            const uint32_t r = (uint32_t)(rs / c), g = (uint32_t)(gs / c), b = (uint32_t)(bs / c);
            palette[bi] = r | (g << 8) | (b << 16);
        }
    }

    outIndices.resize(rectPixels.size());
    for (size_t i = 0; i < rectPixels.size(); i++) {
        const uint32_t p = rectPixels[i];
        const int key = ((rgbR(p) >> 3) << 10) | ((rgbG(p) >> 3) << 5) | (rgbB(p) >> 3);
        outIndices[i] = lut[(size_t)key];
    }
}

bool buildPalette(const std::vector<uint32_t>& rectPixels,
                  std::vector<uint32_t>& palette,
                  int& outBits,
                  std::vector<uint8_t>& outIndices) {
    std::unordered_map<uint32_t, uint8_t> map;
    map.reserve(256);
    palette.clear();
    outIndices.resize(rectPixels.size());
    bool exact = true;
    for (size_t i = 0; i < rectPixels.size(); i++) {
        const uint32_t p = rectPixels[i];
        auto it = map.find(p);
        if (it == map.end()) {
            if (palette.size() >= 256) { exact = false; break; }
            const uint8_t idx = (uint8_t)palette.size();
            map.emplace(p, idx);
            palette.push_back(p);
            outIndices[i] = idx;
        } else {
            outIndices[i] = it->second;
        }
    }
    if (exact) {
        outBits = bitsForCount(std::max<size_t>(palette.size(), 2));
        palette.resize(size_t(1) << outBits, 0);
        return true;
    }
    quantizeMedianCut(rectPixels, palette, outBits, outIndices);
    return false;
}

} // namespace

GifWriter::~GifWriter() {
    if (file) close();
}

bool GifWriter::open(const std::string& path, int width, int height, int defaultDelayCs, bool loop) {
    close();
    error.clear();
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535) {
        error = "invalid GIF dimensions";
        return false;
    }
    file = std::fopen(path.c_str(), "wb");
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    w = width;
    h = height;
    defaultDelay = std::clamp(defaultDelayCs, 1, 65535);
    loopAnim = loop;
    framesWritten = 0;
    totalBytes = 0;
    headerWritten = false;
    globalPalette.clear();
    globalBits = 0;
    lastWritten.clear();
    pending.clear();
    hasPending = false;
    pendingDelay = 0;
    return true;
}

void GifWriter::writeBytes(const void* data, size_t n) {
    if (!file || n == 0) return;
    if (std::fwrite(data, 1, n, file) != n && error.empty()) error = "disk write error";
    totalBytes += n;
}

void GifWriter::writeU16(uint16_t v) {
    const uint8_t b[2] = { (uint8_t)(v & 0xff), (uint8_t)(v >> 8) };
    writeBytes(b, 2);
}

void GifWriter::writeLzw(const uint8_t* indices, size_t count, int colorBits) {
    const int minCodeSize = std::max(2, colorBits);
    const uint8_t mcs = (uint8_t)minCodeSize;
    writeBytes(&mcs, 1);

    const int clearCode = 1 << minCodeSize;
    const int eoiCode = clearCode + 1;

    // 8191-slot open-addressing hash table for (prefix << 8 | suffix) -> code (up to 4095).
    static constexpr int HASH_SIZE = 8191;
    std::array<uint32_t, HASH_SIZE> hKeys;
    std::array<int16_t, HASH_SIZE> hVals;
    hKeys.fill(0xffffffffu);

    uint8_t subBlock[256];
    int subLen = 0;
    auto flushSubBlock = [&]() {
        if (subLen > 0) {
            const uint8_t len = (uint8_t)subLen;
            writeBytes(&len, 1);
            writeBytes(subBlock, (size_t)subLen);
            subLen = 0;
        }
    };

    uint32_t bitBuf = 0;
    int bitCount = 0;
    auto emit = [&](int code, int bits) {
        bitBuf |= (uint32_t)code << bitCount;
        bitCount += bits;
        while (bitCount >= 8) {
            subBlock[subLen++] = (uint8_t)(bitBuf & 0xff);
            if (subLen == 255) flushSubBlock();
            bitBuf >>= 8;
            bitCount -= 8;
        }
    };

    int codeBits = minCodeSize + 1;
    int nextCode = eoiCode + 1;
    emit(clearCode, codeBits);

    if (count > 0) {
        int prefix = indices[0];
        for (size_t i = 1; i < count; i++) {
            const int suffix = indices[i];
            const uint32_t key = ((uint32_t)prefix << 8) | (uint32_t)suffix;
            int slot = (int)((key * 2654435761u) % HASH_SIZE);
            int found = -1;
            while (hKeys[(size_t)slot] != 0xffffffffu) {
                if (hKeys[(size_t)slot] == key) { found = hVals[(size_t)slot]; break; }
                if (++slot == HASH_SIZE) slot = 0;
            }
            if (found >= 0) {
                prefix = found;
            } else {
                emit(prefix, codeBits);
                if (nextCode < 4096) {
                    hKeys[(size_t)slot] = key;
                    hVals[(size_t)slot] = (int16_t)nextCode++;
                    if (nextCode > (1 << codeBits) && codeBits < 12) codeBits++;
                } else {
                    emit(clearCode, codeBits);
                    hKeys.fill(0xffffffffu);
                    nextCode = eoiCode + 1;
                    codeBits = minCodeSize + 1;
                }
                prefix = suffix;
            }
        }
        emit(prefix, codeBits);
        // a decoder adds an entry for that code too: its width goes up here as in the loop
        if (nextCode == (1 << codeBits) && codeBits < 12) codeBits++;
    }

    emit(eoiCode, codeBits);
    if (bitCount > 0) {
        subBlock[subLen++] = (uint8_t)(bitBuf & 0xff);
        if (subLen == 255) flushSubBlock();
    }
    flushSubBlock();
    const uint8_t zero = 0;
    writeBytes(&zero, 1);
}

bool GifWriter::flushPending() {
    if (!file || !hasPending) return true;
    hasPending = false;

    int x0 = 0, y0 = 0, x1 = w - 1, y1 = h - 1;
    if (headerWritten && lastWritten.size() == pending.size()) {
        x0 = w; y0 = h; x1 = -1; y1 = -1;
        for (int y = 0; y < h; y++) {
            const uint32_t* pRow = &pending[(size_t)y * w];
            const uint32_t* lRow = &lastWritten[(size_t)y * w];
            for (int x = 0; x < w; x++) {
                if (pRow[x] != lRow[x]) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
            }
        }
        if (x1 < x0) {
            x0 = 0; y0 = 0; x1 = 0; y1 = 0;   // identical: 1x1 pixel fallback (e.g. delay overflow split)
        }
    }

    const int rw = x1 - x0 + 1, rh = y1 - y0 + 1;
    std::vector<uint32_t> rect((size_t)rw * rh);
    for (int y = 0; y < rh; y++) {
        std::memcpy(&rect[(size_t)y * rw], &pending[(size_t)(y0 + y) * w + x0], (size_t)rw * 4);
    }

    bool useLocal = false;
    std::vector<uint32_t> localPalette;
    int activeBits = globalBits;
    std::vector<uint8_t> indices;

    if (!headerWritten) {
        buildPalette(rect, globalPalette, globalBits, indices);
        activeBits = globalBits;

        writeBytes("GIF89a", 6);
        writeU16((uint16_t)w);
        writeU16((uint16_t)h);
        const uint8_t packed = (uint8_t)(0x80 | ((globalBits - 1) << 4) | (globalBits - 1));
        const uint8_t lsdTail[3] = { packed, 0, 0 };
        writeBytes(lsdTail, 3);
        for (uint32_t c : globalPalette) {
            const uint8_t rgb[3] = { (uint8_t)rgbR(c), (uint8_t)rgbG(c), (uint8_t)rgbB(c) };
            writeBytes(rgb, 3);
        }
        if (loopAnim) {
            const uint8_t netscape[19] = {
                0x21, 0xFF, 0x0B,
                'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
                0x03, 0x01, 0x00, 0x00, 0x00
            };
            writeBytes(netscape, 19);
        }
        headerWritten = true;
    } else {
        // Check if every colour in the changed rectangle is in the Global Color Table.
        std::unordered_map<uint32_t, uint8_t> gmap;
        gmap.reserve(globalPalette.size() * 2);
        for (size_t i = 0; i < globalPalette.size(); i++) gmap.emplace(globalPalette[i], (uint8_t)i);

        indices.resize(rect.size());
        bool allInGlobal = true;
        for (size_t i = 0; i < rect.size(); i++) {
            auto it = gmap.find(rect[i]);
            if (it == gmap.end()) { allInGlobal = false; break; }
            indices[i] = it->second;
        }
        if (!allInGlobal) {
            useLocal = true;
            buildPalette(rect, localPalette, activeBits, indices);
        }
    }

    // Graphic Control Extension: disposal = 1 (leave in place), no transparency.
    const uint8_t gceHead[4] = { 0x21, 0xF9, 0x04, 0x04 };
    writeBytes(gceHead, 4);
    writeU16((uint16_t)std::clamp(pendingDelay, 1, 65535));
    const uint8_t gceTail[2] = { 0, 0 };
    writeBytes(gceTail, 2);

    // Image Descriptor.
    const uint8_t imgSep = 0x2C;
    writeBytes(&imgSep, 1);
    writeU16((uint16_t)x0);
    writeU16((uint16_t)y0);
    writeU16((uint16_t)rw);
    writeU16((uint16_t)rh);
    const uint8_t imgPacked = useLocal ? (uint8_t)(0x80 | (activeBits - 1)) : 0x00;
    writeBytes(&imgPacked, 1);
    if (useLocal) {
        for (uint32_t c : localPalette) {
            const uint8_t rgb[3] = { (uint8_t)rgbR(c), (uint8_t)rgbG(c), (uint8_t)rgbB(c) };
            writeBytes(rgb, 3);
        }
    }

    writeLzw(indices.data(), indices.size(), activeBits);
    lastWritten = pending;
    framesWritten++;
    return error.empty();
}

bool GifWriter::addFrame(const uint32_t* pixels, int width, int height, int delayCs) {
    if (!file || !pixels) return false;
    if (width != w || height != h) {
        error = "GIF frame size changed";
        return false;
    }
    const int d = std::clamp(delayCs > 0 ? delayCs : defaultDelay, 1, 65535);
    const size_t n = (size_t)w * h;

    if (!hasPending) {
        pending.resize(n);
        for (size_t i = 0; i < n; i++) pending[i] = maskRgb(pixels[i]);
        pendingDelay = d;
        hasPending = true;
        return true;
    }

    bool same = true;
    for (size_t i = 0; i < n; i++) {
        if (maskRgb(pixels[i]) != pending[i]) { same = false; break; }
    }
    if (same && pendingDelay + d <= 65535) {
        pendingDelay += d;
        return true;
    }

    if (!flushPending()) return false;
    pending.resize(n);
    for (size_t i = 0; i < n; i++) pending[i] = maskRgb(pixels[i]);
    pendingDelay = d;
    hasPending = true;
    return true;
}

bool GifWriter::close() {
    if (!file) return true;
    bool ok = flushPending();
    if (headerWritten) {
        const uint8_t trailer = 0x3B;
        writeBytes(&trailer, 1);
    }
    std::fclose(file);
    file = nullptr;
    return ok && error.empty();
}

} // namespace cpcse
