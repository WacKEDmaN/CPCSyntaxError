// CPCSyntaxError — the CPC's 50.08 pictures a second on a display with its own refresh rate.
//
// The main loop shows one picture per display refresh. When the refresh rate is not a whole
// multiple of the CPC's (75 Hz: 1.5 refreshes per CPC picture), showing the newest picture whole
// gives the pictures unequal screen time (2 refreshes, 1, 2, 1 ...), and as the two rates drift
// the longer share moves from one picture to the next. A colour that changes on every frame
// (BORDER 22,17 : SPEED INK 1,1) is seen through the eye's persistence as a mixed colour, and
// that mix then drifts from one side to the other every few seconds. On a CPC monitor each
// picture is on for the same 20 ms, so the mixed colour is steady.
//
// So each refresh shows every CPC picture that is on during it, each weighted by how long it is
// on in that refresh: the one on screen when the refresh starts, and each one run during it (on
// a display slower than 50 Hz, a refresh can hold a whole picture and parts of two more). The
// sum of light is what the eye sees, so the mix is made on linear light, not on the sRGB bytes
// (a 50/50 mix of the bytes is too dark). On 50, 100, 150, 200 ... Hz the pictures already line
// up with the refreshes, and the picture on for most of the refresh is shown whole.
#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cpcse {

// The weights (summing to 1) of the pictures on screen during one refresh: [0] the picture on
// screen when the refresh started, then each picture run during it, oldest first.
// sinceNewest: how long the newest picture has been on (the main loop's accumulator, seconds);
// refreshSeconds: this refresh's length; frameSeconds: the length of each picture run during
// it; displayHz: the display's own rate as the system gives it (0 when not known).
inline std::vector<double> frameMixWeights(double sinceNewest, double refreshSeconds,
                                           const std::vector<double>& frameSeconds, int displayHz,
                                           double cpcHz = 50.08) {
    const size_t run = frameSeconds.size();
    std::vector<double> w(run + 1, 0.0);
    if (!(refreshSeconds > 0)) { w[run] = 1.0; return w; }
    // Back from the end of the refresh: the newest picture began sinceNewest ago, each one
    // before it its own length earlier; each is on from its start to the next one's start.
    auto overlap = [&](double from, double to) {   // seconds before the end; to < from
        const double a = std::fmin(from, refreshSeconds), b = std::fmax(to, 0.0);
        return a > b ? a - b : 0.0;
    };
    double end = 0.0, start = std::fmax(0.0, sinceNewest);
    for (size_t k = run; k >= 1; k--) {
        w[k] = overlap(start, end);
        end = start;
        if (k > 1) start += frameSeconds[k - 2];   // picture k-1 began its own length before picture k
    }
    w[0] = overlap(1e9, end);
    double sum = 0.0;
    for (double v : w) sum += v;
    if (!(sum > 0)) { for (double& v : w) v = 0.0; w[run] = 1.0; return w; }
    for (double& v : w) v /= sum;
    if (displayHz > 0) {
        const double ratio = displayHz / cpcHz, whole = std::round(ratio);
        if (whole >= 1 && std::fabs(ratio - whole) < 0.02 * whole) {
            size_t best = 0;
            for (size_t i = 1; i < w.size(); i++) if (w[i] > w[best]) best = i;
            for (double& v : w) v = 0.0;
            w[best] = 1.0;
        }
    }
    return w;
}

// out = the sum of pictures[i] * weights[i], per channel on linear light; RGBA bytes (R in the
// low byte), the alpha from the last picture. A weight of 1 copies that picture.
inline void mixFrames(const std::vector<const uint32_t*>& pictures, const std::vector<double>& weights,
                      uint32_t* out, size_t count) {
    struct Tables {
        std::array<uint16_t, 256> toLinear;     // sRGB byte -> linear 0..65535
        std::array<uint8_t, 4096> toSrgb;       // linear >> 4 -> sRGB byte
        Tables() {
            for (int i = 0; i < 256; i++) {
                const double c = i / 255.0;
                const double l = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
                toLinear[(size_t)i] = (uint16_t)std::lround(l * 65535.0);
            }
            for (int i = 0; i < 4096; i++) {
                const double l = (i + 0.5) / 4096.0;
                const double c = l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
                toSrgb[(size_t)i] = (uint8_t)std::lround(std::fmin(1.0, std::fmax(0.0, c)) * 255.0);
            }
        }
    };
    static const Tables t;
    // the pictures that are on at all, with their weights in 1/256
    std::vector<const uint32_t*> on;
    std::vector<uint32_t> w256;
    for (size_t i = 0; i < pictures.size() && i < weights.size(); i++) {
        const uint32_t w = (uint32_t)std::lround(std::fmin(1.0, std::fmax(0.0, weights[i])) * 256.0);
        if (w && pictures[i]) { on.push_back(pictures[i]); w256.push_back(w); }
    }
    if (on.empty()) return;
    const uint32_t* last = pictures.back() ? pictures.back() : on.back();
    if (on.size() == 1) {
        for (size_t p = 0; p < count; p++) out[p] = (on[0][p] & 0x00ffffffu) | (last[p] & 0xff000000u);
        return;
    }
    uint32_t total = 0;
    for (uint32_t w : w256) total += w;
    for (size_t p = 0; p < count; p++) {
        const uint32_t first = on[0][p];
        bool same = true;
        for (size_t i = 1; i < on.size() && same; i++) same = on[i][p] == first;
        if (same) { out[p] = (first & 0x00ffffffu) | (last[p] & 0xff000000u); continue; }
        uint32_t px = last[p] & 0xff000000u;
        for (int s = 0; s < 24; s += 8) {
            uint64_t l = 0;
            for (size_t i = 0; i < on.size(); i++) l += (uint64_t)t.toLinear[on[i][p] >> s & 0xff] * w256[i];
            l /= total;
            px |= (uint32_t)t.toSrgb[(size_t)(l >> 4)] << s;
        }
        out[p] = px;
    }
}

} // namespace cpcse
