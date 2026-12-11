// CPCSyntaxError: self-contained animated GIF (GIF89a) writer. From Julien Cegarra (PR #6).
// Lossless palette when a frame has <= 256 colours (every classic CPC frame);
// 256-colour median-cut quantiser when a frame has more (Plus rasters, CRT).
// Reuses the Global Color Table when possible, crops each frame to its changed
// rectangle, and coalesces identical consecutive frames.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace cpcse {

class GifWriter {
public:
    GifWriter() = default;
    ~GifWriter();
    GifWriter(const GifWriter&) = delete;
    GifWriter& operator=(const GifWriter&) = delete;

    // delayCs: centiseconds per frame (2 = 50 Hz, 4 = 25 Hz).
    bool open(const std::string& path, int width, int height, int defaultDelayCs = 2, bool loop = true);
    // pixels: 0xAABBGGRR, row-major, width * height. delayCs < 0 uses defaultDelayCs.
    bool addFrame(const uint32_t* pixels, int width, int height, int delayCs = -1);
    bool close();

    bool isOpen() const { return file != nullptr; }
    int frameCount() const { return framesWritten; }
    uint64_t bytesWritten() const { return totalBytes; }
    std::string error;

private:
    std::FILE* file = nullptr;
    int w = 0, h = 0;
    int defaultDelay = 2;
    bool loopAnim = true;
    int framesWritten = 0;
    uint64_t totalBytes = 0;

    bool headerWritten = false;
    std::vector<uint32_t> globalPalette;   // 0x00BBGGRR, size = 1 << globalBits
    int globalBits = 0;
    std::vector<uint32_t> lastWritten;     // 0x00BBGGRR
    std::vector<uint32_t> pending;         // 0x00BBGGRR
    bool hasPending = false;
    int pendingDelay = 0;

    bool flushPending();
    void writeBytes(const void* data, size_t n);
    void writeU16(uint16_t v);
    void writeLzw(const uint8_t* indices, size_t count, int colorBits);
};

} // namespace cpcse
