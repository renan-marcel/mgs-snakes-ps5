// PS5 title art: raw RGBA8 to a DX10 BC7_UNORM DDS (pic0.dds / pic1.dds, the profile the Shell takes: one surface, one
// level, straight alpha). Our own encoder, BC7 mode 6 only (one subset, 7-bit RGBA endpoints + a p-bit each, 4-bit
// indices): the endpoints from the block's principal axis (and its bounding box, whichever is better), every p-bit
// pair tried, each pixel's best index searched. Good enough for a menu background; built by
// ps5/tools/title-assets.py.
//
//   bc7enc IN.rgba WIDTH HEIGHT OUT.dds      (WIDTH and HEIGHT multiples of 4)
//   prints the PSNR of the result against the input (decoded back)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

struct Block {
    uint8_t px[16][4];
};

int interp(int e0, int e1, int w) { return ((64 - w) * e0 + w * e1 + 32) >> 6; }

// 7-bit endpoint values + p-bits to the 8-bit colours the decoder uses
void expand(const int q[2][4], const int p[2], int out[2][4]) {
    for (int e = 0; e < 2; e++)
        for (int c = 0; c < 4; c++) out[e][c] = (q[e][c] << 1) | p[e];
}

// the best index of each pixel for the endpoints; returns the squared error
long long fit(const Block& b, const int ep[2][4], int idx[16]) {
    int pal[16][4];
    for (int i = 0; i < 16; i++)
        for (int c = 0; c < 4; c++) pal[i][c] = interp(ep[0][c], ep[1][c], kWeights[i]);
    long long total = 0;
    for (int k = 0; k < 16; k++) {
        long long best = -1;
        for (int i = 0; i < 16; i++) {
            long long d = 0;
            for (int c = 0; c < 4; c++) {
                const int x = pal[i][c] - b.px[k][c];
                d += x * x;
            }
            if (best < 0 || d < best) {
                best = d;
                idx[k] = i;
            }
        }
        total += best;
    }
    return total;
}

// candidate 8-bit endpoints (lo, hi) quantized with every p-bit pair: the best kept
long long tryEndpoints(const Block& b, const float lo[4], const float hi[4], int bestQ[2][4], int bestP[2], int bestIdx[16],
                       long long bestErr) {
    for (int p0 = 0; p0 < 2; p0++) {
        for (int p1 = 0; p1 < 2; p1++) {
            const int p[2] = {p0, p1};
            int q[2][4];
            for (int c = 0; c < 4; c++) {
                q[0][c] = std::clamp(int(std::lround((lo[c] - p0) / 2.0f)), 0, 127);
                q[1][c] = std::clamp(int(std::lround((hi[c] - p1) / 2.0f)), 0, 127);
            }
            int ep[2][4], idx[16];
            expand(q, p, ep);
            const long long err = fit(b, ep, idx);
            if (bestErr < 0 || err < bestErr) {
                bestErr = err;
                memcpy(bestQ, q, sizeof q);
                bestP[0] = p0;
                bestP[1] = p1;
                memcpy(bestIdx, idx, sizeof idx);
            }
        }
    }
    return bestErr;
}

struct Bits {
    uint64_t w[2] = {0, 0};
    int at = 0;
    void put(uint32_t v, int n) {
        for (int i = 0; i < n; i++, at++)
            if ((v >> i) & 1) w[at >> 6] |= uint64_t(1) << (at & 63);
    }
};

void encode(const Block& b, uint8_t out[16]) {
    // the principal axis of the block's colours (power iteration on the covariance)
    float mean[4] = {};
    for (int k = 0; k < 16; k++)
        for (int c = 0; c < 4; c++) mean[c] += b.px[k][c] / 16.0f;
    float cov[4][4] = {};
    for (int k = 0; k < 16; k++)
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) cov[i][j] += (b.px[k][i] - mean[i]) * (b.px[k][j] - mean[j]);
    float axis[4] = {1, 1, 1, 0.25f};
    for (int it = 0; it < 8; it++) {
        float n[4] = {};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) n[i] += cov[i][j] * axis[j];
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + n[3] * n[3]);
        if (len < 1e-6f) break;
        for (int i = 0; i < 4; i++) axis[i] = n[i] / len;
    }
    float tmin = 1e9f, tmax = -1e9f;
    for (int k = 0; k < 16; k++) {
        float t = 0;
        for (int c = 0; c < 4; c++) t += (b.px[k][c] - mean[c]) * axis[c];
        tmin = std::min(tmin, t);
        tmax = std::max(tmax, t);
    }
    float lo[4], hi[4];
    for (int c = 0; c < 4; c++) {
        lo[c] = std::clamp(mean[c] + axis[c] * tmin, 0.0f, 255.0f);
        hi[c] = std::clamp(mean[c] + axis[c] * tmax, 0.0f, 255.0f);
    }
    int q[2][4], p[2], idx[16];
    long long err = tryEndpoints(b, lo, hi, q, p, idx, -1);
    // the bounding box too (a block of two flat colours along no single axis)
    float blo[4] = {255, 255, 255, 255}, bhi[4] = {0, 0, 0, 0};
    for (int k = 0; k < 16; k++)
        for (int c = 0; c < 4; c++) {
            blo[c] = std::min(blo[c], float(b.px[k][c]));
            bhi[c] = std::max(bhi[c], float(b.px[k][c]));
        }
    err = tryEndpoints(b, blo, bhi, q, p, idx, err);
    // the first pixel's index has an implied 0 top bit: swap the endpoints if it needs the upper half
    if (idx[0] >= 8) {
        for (int c = 0; c < 4; c++) std::swap(q[0][c], q[1][c]);
        std::swap(p[0], p[1]);
        for (int k = 0; k < 16; k++) idx[k] = 15 - idx[k];
    }
    Bits bits;
    bits.put(1u << 6, 7);  // mode 6
    for (int c = 0; c < 4; c++) {
        bits.put(q[0][c], 7);
        bits.put(q[1][c], 7);
    }
    bits.put(p[0], 1);
    bits.put(p[1], 1);
    bits.put(idx[0], 3);
    for (int k = 1; k < 16; k++) bits.put(idx[k], 4);
    memcpy(out, bits.w, 16);
}

// decodes a mode 6 block written by encode (the PSNR check)
void decode(const uint8_t in[16], uint8_t px[16][4]) {
    uint64_t w[2];
    memcpy(w, in, 16);
    int at = 7;
    auto get = [&](int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; i++, at++) v |= uint32_t((w[at >> 6] >> (at & 63)) & 1) << i;
        return int(v);
    };
    int q[2][4];
    for (int c = 0; c < 4; c++) {
        q[0][c] = get(7);
        q[1][c] = get(7);
    }
    const int p[2] = {get(1), get(1)};
    int ep[2][4];
    expand(q, p, ep);
    for (int k = 0; k < 16; k++) {
        const int i = get(k == 0 ? 3 : 4);
        for (int c = 0; c < 4; c++) px[k][c] = uint8_t(interp(ep[0][c], ep[1][c], kWeights[i]));
    }
}

void put32(uint8_t* h, int at, uint32_t v) { memcpy(h + at, &v, 4); }

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: bc7enc IN.rgba WIDTH HEIGHT OUT.dds\n");
        return 2;
    }
    const int width = atoi(argv[2]), height = atoi(argv[3]);
    if (width <= 0 || height <= 0 || width % 4 || height % 4) {
        fprintf(stderr, "bc7enc: the size must be a multiple of 4\n");
        return 2;
    }
    std::vector<uint8_t> rgba(size_t(width) * height * 4);
    FILE* f = fopen(argv[1], "rb");
    if (!f || fread(rgba.data(), 1, rgba.size(), f) != rgba.size()) {
        fprintf(stderr, "bc7enc: cannot read %s\n", argv[1]);
        return 1;
    }
    fclose(f);
    const int bw = width / 4, bh = height / 4;
    std::vector<uint8_t> blocks(size_t(bw) * bh * 16);
    double sq = 0;
    for (int by = 0; by < bh; by++) {
        for (int bx = 0; bx < bw; bx++) {
            Block b;
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++)
                    memcpy(b.px[y * 4 + x], &rgba[(size_t(by * 4 + y) * width + bx * 4 + x) * 4], 4);
            uint8_t* out = &blocks[(size_t(by) * bw + bx) * 16];
            encode(b, out);
            uint8_t back[16][4];
            decode(out, back);
            for (int k = 0; k < 16; k++)
                for (int c = 0; c < 3; c++) {
                    const double d = double(back[k][c]) - b.px[k][c];
                    sq += d * d;
                }
        }
    }
    // DDS: the 124-byte header and the DX10 one, BC7_UNORM, a 2D texture, one level, straight alpha
    uint8_t h[148] = {'D', 'D', 'S', ' '};
    put32(h, 4, 124);
    put32(h, 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000);  // caps, height, width, pixel format, mip count, linear size
    put32(h, 12, uint32_t(height));
    put32(h, 16, uint32_t(width));
    put32(h, 20, uint32_t(blocks.size()));
    put32(h, 24, 1);  // depth
    put32(h, 28, 1);  // mip levels
    put32(h, 76, 32);
    put32(h, 80, 0x4);  // FOURCC
    memcpy(h + 84, "DX10", 4);
    put32(h, 108, 0x1000);  // texture
    put32(h, 128, 98);      // DXGI_FORMAT_BC7_UNORM
    put32(h, 132, 3);       // TEXTURE2D
    put32(h, 136, 0);
    put32(h, 140, 1);  // array size
    put32(h, 144, 1);  // straight alpha
    FILE* o = fopen(argv[4], "wb");
    if (!o || fwrite(h, 1, sizeof h, o) != sizeof h || fwrite(blocks.data(), 1, blocks.size(), o) != blocks.size()) {
        fprintf(stderr, "bc7enc: cannot write %s\n", argv[4]);
        return 1;
    }
    fclose(o);
    const double mse = sq / (double(width) * height * 3);
    printf("%s: %dx%d BC7, PSNR %.1f dB\n", argv[4], width, height, mse > 0 ? 10 * std::log10(255.0 * 255.0 / mse) : 99.0);
    return 0;
}
