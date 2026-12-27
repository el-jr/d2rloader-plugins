#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace StashDropdownSprites {

struct SpritePair {
	std::vector<uint8_t> hd;
	std::vector<uint8_t> lowend;
};

namespace detail {

inline uint32_t hash2d(int32_t x, int32_t y, uint32_t seed) noexcept {
	uint32_t h = static_cast<uint32_t>(x) * 374761393U + static_cast<uint32_t>(y) * 668265263U + seed * 1442695041U;
	h = (h ^ (h >> 13U)) * 1274126177U;
	return h ^ (h >> 16U);
}

inline float valueNoise(float x, float y, uint32_t seed) noexcept {
	int32_t xi = static_cast<int32_t>(std::floor(x));
	int32_t yi = static_cast<int32_t>(std::floor(y));
	float   xf = x - static_cast<float>(xi);
	float   yf = y - static_cast<float>(yi);
	float   u  = xf * xf * (3.0f - 2.0f * xf);
	float   v  = yf * yf * (3.0f - 2.0f * yf);

	auto sample = [&](int32_t ix, int32_t iy) -> float {
		return static_cast<float>(hash2d(ix, iy, seed) & 0xFFFFU) / 65535.0f;
	};
	float a = sample(xi, yi);
	float b = sample(xi + 1, yi);
	float c = sample(xi, yi + 1);
	float d = sample(xi + 1, yi + 1);
	return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

inline float fbm(float x, float y, uint32_t seed, int octaves = 5) noexcept {
	float sum  = 0.0f;
	float amp  = 0.5f;
	float freq = 1.0f;
	for (int i = 0; i < octaves; ++i) {
		sum += amp * valueNoise(x * freq, y * freq, seed + static_cast<uint32_t>(i) * 97U);
		freq *= 2.07f;
		amp *= 0.5f;
	}
	return sum;
}

// High-detail aged/pitted/cracked D2R stone height field
inline float agedStoneHeight(float x, float y, uint32_t seed) noexcept {
	// Broad weathering blotches
	float broad = fbm(x * 0.014f, y * 0.014f, seed, 4);
	// Medium rock grain
	float med   = fbm(x * 0.065f, y * 0.065f, seed + 401U, 4);
	// Fine porous pitting
	float fine  = valueNoise(x * 0.32f, y * 0.32f, seed + 907U);
	float micro = valueNoise(x * 0.72f, y * 0.72f, seed + 1301U);

	// Sharp pits where fine noise dips low
	float pit = (fine < 0.24f) ? -(0.24f - fine) * 1.9f : 0.0f;

	// Hairline stone fractures (ridged noise)
	float c1 = std::abs(fbm(x * 0.028f + broad * 1.6f, y * 0.028f - broad * 1.2f, seed + 1709U, 3) - 0.5f);
	float crack = (c1 < 0.032f) ? -(0.032f - c1) * 10.5f : 0.0f;

	return broad * 0.45f + med * 0.35f + fine * 0.14f + micro * 0.08f + pit + crack;
}

// Distance from point (px, py) to segment (ax, ay)-(bx, by)
inline float distToSegment(float px, float py, float ax, float ay, float bx, float by) noexcept {
	float vx = bx - ax, vy = by - ay;
	float wx = px - ax, wy = py - ay;
	float len2 = vx * vx + vy * vy;
	float t = (len2 > 1e-5f) ? std::clamp((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
	float dx = px - (ax + t * vx);
	float dy = py - (ay + t * vy);
	return std::sqrt(dx * dx + dy * dy);
}

// Carved gothic fleur-de-lis / scroll filigree relief height in normalized local coords [0..1, 0..1]
inline float cornerFiligreeHeight(float u, float v) noexcept {
	if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return 0.0f;
	float h = 0.0f;

	// Diagonal gothic spear / fleur stem from corner (0.14, 0.14) to (0.58, 0.58)
	float dDiag = distToSegment(u, v, 0.14f, 0.14f, 0.56f, 0.56f);
	if (dDiag < 0.075f) {
		float ridge = 1.0f - (dDiag / 0.075f);
		h = std::max(h, ridge * 0.95f);
	}

	// Diamond leaf head on the diagonal
	float dDia = std::abs((u - 0.42f) + (v - 0.42f)) * 0.65f + std::abs((u - 0.42f) - (v - 0.42f)) * 1.15f;
	if (dDia < 0.14f) {
		h = std::max(h, (1.0f - dDia / 0.14f) * 1.0f);
	}

	// Upper acanthus curl arc (centered around 0.62, 0.28)
	{
		float dx = u - 0.64f, dy = v - 0.28f;
		float r  = std::sqrt(dx * dx + dy * dy);
		float ang = std::atan2(dy, dx);
		if (ang > -2.5f && ang < 1.2f) {
			float dr = std::abs(r - 0.18f);
			if (dr < 0.055f) h = std::max(h, (1.0f - dr / 0.055f) * 0.85f);
		}
	}
	// Lower mirrored acanthus curl arc (centered around 0.28, 0.64)
	{
		float dx = u - 0.28f, dy = v - 0.64f;
		float r  = std::sqrt(dx * dx + dy * dy);
		float ang = std::atan2(dy, dx);
		if (ang > -1.2f && ang < 2.5f) {
			float dr = std::abs(r - 0.18f);
			if (dr < 0.055f) h = std::max(h, (1.0f - dr / 0.055f) * 0.85f);
		}
	}
	// Tight inner corner scroll arc
	{
		float dx = u - 0.22f, dy = v - 0.22f;
		float r  = std::sqrt(dx * dx + dy * dy);
		float dr = std::abs(r - 0.12f);
		if (dr < 0.045f && (u + v) > 0.30f) {
			h = std::max(h, (1.0f - dr / 0.045f) * 0.78f);
		}
	}
	return h;
}

// Header flanking filigree scrollwork (horizontal gothic leaf + twin scrolls, u in [0..1] from outer edge to header bar, v in [0..1] top to bottom)
inline float headerScrollFiligreeHeight(float u, float v) noexcept {
	if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return 0.0f;
	float h = 0.0f;
	float sv = std::abs(v - 0.5f) * 2.0f; // 0 at vertical center, 1 at top/bottom

	// Flowing S-curve stem from outer edge toward the gold diamond accent
	float curveY = 0.18f + 0.55f * std::sin(u * 2.7f) * (1.0f - u * 0.35f);
	float dCurve = std::abs(sv - curveY);
	if (dCurve < 0.13f) {
		h = std::max(h, (1.0f - dCurve / 0.13f) * 0.90f);
	}

	// Secondary scroll loop near outer edge
	float dx = u - 0.34f, dy = sv - 0.54f;
	float r  = std::sqrt(dx * dx + dy * dy);
	float dr = std::abs(r - 0.22f);
	if (dr < 0.085f) {
		h = std::max(h, (1.0f - dr / 0.085f) * 0.80f);
	}

	// Carved leaf flare near outer top/bottom corners
	float dLeaf = distToSegment(u, sv, 0.08f, 0.82f, 0.45f, 0.36f);
	if (dLeaf < 0.095f) {
		h = std::max(h, (1.0f - dLeaf / 0.095f) * 0.75f);
	}
	return h;
}

inline uint8_t clampByte(float v) noexcept {
	if (v <= 0.0f) return 0;
	if (v >= 255.0f) return 255;
	return static_cast<uint8_t>(v + 0.5f);
}

inline void writeLe16(std::vector<uint8_t>& out, uint16_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFFU));
	out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
}

inline void writeLe32(std::vector<uint8_t>& out, uint32_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFFU));
	out.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
	out.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
	out.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
}

inline std::vector<uint8_t> packSpA1(const std::vector<uint8_t>& rgba, uint32_t totalW, uint32_t h, uint32_t frameCount) {
	const uint16_t frameW = static_cast<uint16_t>(totalW / frameCount);
	std::vector<uint8_t> out;
	out.reserve(40 + rgba.size());
	out.push_back('S');
	out.push_back('p');
	out.push_back('A');
	out.push_back('1');
	writeLe16(out, 31);
	writeLe16(out, frameW);
	writeLe32(out, totalW);
	writeLe32(out, h);
	writeLe32(out, 0);
	writeLe32(out, frameCount);
	for (int i = 0; i < 16; ++i) out.push_back(0);
	out.insert(out.end(), rgba.begin(), rgba.end());
	return out;
}

inline std::vector<uint8_t> downsample2x(const std::vector<uint8_t>& src, uint32_t w, uint32_t h, uint32_t frameCount,
                                         uint32_t& outW, uint32_t& outH) {
	const uint32_t frameW    = w / frameCount;
	const uint32_t lowFrameW = std::max<uint32_t>(1U, frameW / 2U);
	outW = lowFrameW * frameCount;
	outH = std::max<uint32_t>(1U, h / 2U);
	std::vector<uint8_t> dst(static_cast<size_t>(outW) * outH * 4U, 0);

	for (uint32_t f = 0; f < frameCount; ++f) {
		for (uint32_t y = 0; y < outH; ++y) {
			uint32_t sy0 = std::min(y * 2U, h - 1U);
			uint32_t sy1 = std::min(sy0 + 1U, h - 1U);
			for (uint32_t x = 0; x < lowFrameW; ++x) {
				uint32_t sx0 = f * frameW + std::min(x * 2U, frameW - 1U);
				uint32_t sx1 = f * frameW + std::min(x * 2U + 1U, frameW - 1U);
				uint32_t acc[4] = { 0, 0, 0, 0 };
				const uint32_t coords[4][2] = { { sx0, sy0 }, { sx1, sy0 }, { sx0, sy1 }, { sx1, sy1 } };
				for (const auto& c : coords) {
					size_t idx = (static_cast<size_t>(c[1]) * w + c[0]) * 4U;
					for (int ch = 0; ch < 4; ++ch) acc[ch] += src[idx + ch];
				}
				size_t dstIdx = (static_cast<size_t>(y) * outW + (f * lowFrameW + x)) * 4U;
				for (int ch = 0; ch < 4; ++ch) dst[dstIdx + ch] = static_cast<uint8_t>((acc[ch] + 2U) / 4U);
			}
		}
	}
	return dst;
}

inline SpritePair makePair(const std::vector<uint8_t>& rgba, uint32_t totalW, uint32_t h, uint32_t frameCount = 1) {
	SpritePair pair;
	pair.hd = packSpA1(rgba, totalW, h, frameCount);
	uint32_t lowW = 0, lowH = 0;
	auto lowRgba = downsample2x(rgba, totalW, h, frameCount, lowW, lowH);
	pair.lowend = packSpA1(lowRgba, lowW, lowH, frameCount);
	return pair;
}

} // namespace detail

// Heavily aged, pitted, cracked normal-mapped D2R charcoal-slate stone (100% opaque).
inline SpritePair makeOpaqueStoneBg(uint32_t w, uint32_t h, uint32_t seed = 0x57A54U) {
	std::vector<float> hf(static_cast<size_t>(w) * h, 0.0f);
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			hf[static_cast<size_t>(y) * w + x] = detail::agedStoneHeight(static_cast<float>(x), static_cast<float>(y), seed);
		}
	}

	std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4U, 255);
	for (uint32_t y = 0; y < h; ++y) {
		float ny = static_cast<float>(y) / static_cast<float>(h);
		uint32_t ym = (y > 0) ? y - 1U : 0U;
		uint32_t yp = (y + 1U < h) ? y + 1U : h - 1U;
		for (uint32_t x = 0; x < w; ++x) {
			float nx = static_cast<float>(x) / static_cast<float>(w);
			uint32_t xm = (x > 0) ? x - 1U : 0U;
			uint32_t xp = (x + 1U < w) ? x + 1U : w - 1U;

			float hc = hf[static_cast<size_t>(y) * w + x];
			float dx = hf[static_cast<size_t>(y) * w + xp] - hf[static_cast<size_t>(y) * w + xm];
			float dy = hf[static_cast<size_t>(yp) * w + x] - hf[static_cast<size_t>(ym) * w + x];
			// Directional top-left emboss light for crisp rock pitting & fractures
			float emboss = (-dx * 0.72f - dy * 0.72f) * 38.0f;

			float edgeX = std::min(nx, 1.0f - nx) * 2.0f;
			float edgeY = std::min(ny, 1.0f - ny) * 2.0f;
			float vig   = std::clamp(std::min(edgeX, edgeY) * 4.5f, 0.0f, 1.0f);
			float shade = 0.76f + 0.24f * vig;

			float base = (18.0f + hc * 28.0f + emboss) * shade;
			size_t idx = (static_cast<size_t>(y) * w + x) * 4U;
			rgba[idx + 0] = detail::clampByte(base * 0.97f);
			rgba[idx + 1] = detail::clampByte(base * 0.99f);
			rgba[idx + 2] = detail::clampByte(base * 1.03f);
			rgba[idx + 3] = 255;
		}
	}
	return detail::makePair(rgba, w, h, 1);
}

// Native D2R weathered slate-iron modal window with:
// - Normal-mapped pitted/cracked dark stone & weathered iron outer frame
// - Carved 3D gothic scroll filigree flanking the header plate + carved corner filigree inside body corners
// - Recessed dark stone header plate with aged thin gold trim & gold diamond accents
// - Deep pitted matte obsidian-charcoal body below
inline SpritePair makeNativeModalBg(uint32_t w, uint32_t h) {
	constexpr uint32_t kShadow = 10;
	const uint32_t totalW = w + kShadow * 2U;
	const uint32_t totalH = h + kShadow * 2U;

	const uint32_t hdrTop    = 14;
	const uint32_t hdrBot    = 88;
	const uint32_t hdrLeft   = 92;
	const uint32_t hdrRight  = w - 92;
	const uint32_t bodyTop   = 102;
	const uint32_t bodyBot   = h - 18;
	const uint32_t bodyLeft  = 22;
	const uint32_t bodyRight = w - 22;

	// Precompute combined stone + carved filigree height field over w x h
	std::vector<float> stoneHf(static_cast<size_t>(w) * h, 0.0f);
	std::vector<float> filiHf(static_cast<size_t>(w) * h, 0.0f);

	for (uint32_t ly = 0; ly < h; ++ly) {
		for (uint32_t lx = 0; lx < w; ++lx) {
			size_t p = static_cast<size_t>(ly) * w + lx;
			stoneHf[p] = detail::agedStoneHeight(static_cast<float>(lx), static_cast<float>(ly), 0xC001U);

			float fh = 0.0f;
			// Left & right header scroll filigree (between outer frame and gold-trimmed title plate)
			if (ly >= hdrTop && ly < hdrBot) {
				float fv = static_cast<float>(ly - hdrTop) / static_cast<float>(hdrBot - hdrTop);
				if (lx >= 14 && lx < hdrLeft - 14) {
					float fu = static_cast<float>(lx - 14) / static_cast<float>(hdrLeft - 28);
					fh = std::max(fh, detail::headerScrollFiligreeHeight(fu, fv));
				} else if (lx >= hdrRight + 14 && lx < w - 14) {
					float fu = static_cast<float>((w - 14) - lx) / static_cast<float>(hdrLeft - 28);
					fh = std::max(fh, detail::headerScrollFiligreeHeight(fu, fv));
				}
			}

			// 4 subtle carved gothic corner filigree reliefs inside the recessed body corners
			constexpr uint32_t kCornerSz = 56;
			if (lx >= bodyLeft + 6 && lx < bodyRight - 6 && ly >= bodyTop + 6 && ly < bodyBot - 6) {
				uint32_t dl = lx - (bodyLeft + 6);
				uint32_t dr = (bodyRight - 7) - lx;
				uint32_t dt = ly - (bodyTop + 6);
				uint32_t db = (bodyBot - 7) - ly;
				if (dl < kCornerSz && dt < kCornerSz) {
					fh = std::max(fh, detail::cornerFiligreeHeight(static_cast<float>(dl) / kCornerSz, static_cast<float>(dt) / kCornerSz) * 0.75f);
				} else if (dr < kCornerSz && dt < kCornerSz) {
					fh = std::max(fh, detail::cornerFiligreeHeight(static_cast<float>(dr) / kCornerSz, static_cast<float>(dt) / kCornerSz) * 0.75f);
				} else if (dl < kCornerSz && db < kCornerSz) {
					fh = std::max(fh, detail::cornerFiligreeHeight(static_cast<float>(dl) / kCornerSz, static_cast<float>(db) / kCornerSz) * 0.75f);
				} else if (dr < kCornerSz && db < kCornerSz) {
					fh = std::max(fh, detail::cornerFiligreeHeight(static_cast<float>(dr) / kCornerSz, static_cast<float>(db) / kCornerSz) * 0.75f);
				}
			}
			filiHf[p] = fh;
		}
	}

	std::vector<uint8_t> rgba(static_cast<size_t>(totalW) * totalH * 4U, 0);

	for (uint32_t y = 0; y < totalH; ++y) {
		for (uint32_t x = 0; x < totalW; ++x) {
			size_t idx = (static_cast<size_t>(y) * totalW + x) * 4U;

			bool inside = (x >= kShadow && x < kShadow + w && y >= kShadow && y < kShadow + h);
			if (!inside) {
				int32_t dx = (x < kShadow) ? static_cast<int32_t>(kShadow - x)
				           : (x >= kShadow + w ? static_cast<int32_t>(x - (kShadow + w - 1U)) : 0);
				int32_t dy = (y < kShadow) ? static_cast<int32_t>(kShadow - y)
				           : (y >= kShadow + h ? static_cast<int32_t>(y - (kShadow + h - 1U)) : 0);
				float dist  = std::sqrt(static_cast<float>(dx * dx + dy * dy));
				float alpha = std::clamp(1.0f - dist / static_cast<float>(kShadow), 0.0f, 1.0f);
				rgba[idx + 0] = 0;
				rgba[idx + 1] = 0;
				rgba[idx + 2] = 0;
				rgba[idx + 3] = detail::clampByte(alpha * alpha * 205.0f);
				continue;
			}

			const uint32_t lx = x - kShadow;
			const uint32_t ly = y - kShadow;
			const uint32_t edge = std::min({ lx, w - 1U - lx, ly, h - 1U - ly });

			const uint32_t xm = (lx > 0) ? lx - 1U : 0U;
			const uint32_t xp = (lx + 1U < w) ? lx + 1U : w - 1U;
			const uint32_t ym = (ly > 0) ? ly - 1U : 0U;
			const uint32_t yp = (ly + 1U < h) ? ly + 1U : h - 1U;

			const float sh = stoneHf[static_cast<size_t>(ly) * w + lx];
			const float sdx = stoneHf[static_cast<size_t>(ly) * w + xp] - stoneHf[static_cast<size_t>(ly) * w + xm];
			const float sdy = stoneHf[static_cast<size_t>(yp) * w + lx] - stoneHf[static_cast<size_t>(ym) * w + lx];
			const float stoneEmboss = (-sdx * 0.72f - sdy * 0.72f) * 34.0f;

			const float fh  = filiHf[static_cast<size_t>(ly) * w + lx];
			const float fdx = filiHf[static_cast<size_t>(ly) * w + xp] - filiHf[static_cast<size_t>(ly) * w + xm];
			const float fdy = filiHf[static_cast<size_t>(yp) * w + lx] - filiHf[static_cast<size_t>(ym) * w + lx];
			const float filiEmboss = (-fdx * 0.72f - fdy * 0.72f) * 72.0f;

			// Weathering patina chip factor for edges
			float chip = (detail::valueNoise(static_cast<float>(lx) * 0.25f, static_cast<float>(ly) * 0.25f, 0x9931U) - 0.5f) * 26.0f;

			// Base carved weathered iron-slate frame
			float base = 36.0f + sh * 30.0f + stoneEmboss;
			float r = base * 0.97f;
			float g = base * 0.99f;
			float b = base * 1.03f;

			// Outer carved iron border bevel with aged pitting/chips
			if (edge < 2) {
				r = 14.0f; g = 15.0f; b = 17.0f;
			} else if (edge < 4) {
				bool tl = (lx == edge || ly == edge);
				float v = (tl ? 92.0f : 32.0f) + chip + stoneEmboss * 0.4f;
				r = v * 0.96f; g = v * 0.98f; b = v * 1.02f;
			} else if (edge < 10) {
				float v = 48.0f + sh * 26.0f + stoneEmboss * 0.7f;
				r = v * 0.96f; g = v * 0.98f; b = v * 1.02f;
			} else if (edge < 12) {
				r = 18.0f; g = 19.0f; b = 22.0f;
			}

			// Horizontal divider band under header
			if (ly >= 92 && ly <= 97 && lx >= 12 && lx < w - 12) {
				float v = (ly == 92) ? 16.0f : (ly == 93 ? (74.0f + chip * 0.6f) : (26.0f + sh * 14.0f));
				r = v * 0.96f; g = v * 0.98f; b = v * 1.02f;
			}

			// Recessed header title bar with aged thin gold trim
			if (lx >= hdrLeft && lx < hdrRight && ly >= hdrTop && ly < hdrBot) {
				uint32_t he = std::min({ lx - hdrLeft, hdrRight - 1U - lx, ly - hdrTop, hdrBot - 1U - ly });
				if (he == 0) {
					r = 18.0f; g = 19.0f; b = 22.0f;
				} else if (he == 1 || he == 2) {
					float ageGold = 0.85f + 0.25f * sh + chip * 0.008f;
					r = 146.0f * ageGold;
					g = 120.0f * ageGold;
					b = 68.0f  * ageGold;
				} else if (he == 3) {
					r = 13.0f; g = 14.0f; b = 16.0f;
				} else {
					float v = 18.0f + sh * 24.0f + stoneEmboss * 0.85f;
					r = v * 0.97f; g = v * 0.99f; b = v * 1.03f;
				}
			}

			// Flanking gold diamond/fleur accent right beside header bar (like Screenshot 6)
			const float midHdrY = 0.5f * static_cast<float>(hdrTop + hdrBot);
			const float accentXs[2] = { static_cast<float>(hdrLeft) - 10.0f, static_cast<float>(hdrRight) + 9.0f };
			for (float ax : accentXs) {
				float md = std::abs(static_cast<float>(lx) - ax) * 0.65f + std::abs(static_cast<float>(ly) - midHdrY);
				if (md < 7.5f) {
					float lit = 1.0f - md / 8.5f;
					r = 176.0f * lit;
					g = 144.0f * lit;
					b = 76.0f  * lit;
				}
			}

			// Deep matte pitted obsidian-charcoal recessed body
			if (lx >= bodyLeft && lx < bodyRight && ly >= bodyTop && ly < bodyBot) {
				uint32_t be = std::min({ lx - bodyLeft, bodyRight - 1U - lx, ly - bodyTop, bodyBot - 1U - ly });
				if (be < 2) {
					r = 11.0f; g = 12.0f; b = 14.0f;
				} else if (be < 4) {
					float v = 42.0f + chip * 0.6f;
					r = v * 0.96f; g = v * 0.98f; b = v * 1.02f;
				} else if (be < 6) {
					r = 10.0f; g = 11.0f; b = 13.0f;
				} else {
					float v = 9.0f + sh * 18.0f + stoneEmboss * 0.65f;
					r = v * 0.97f; g = v * 0.99f; b = v * 1.02f;
				}
			}

			// Apply 3D carved gothic stone filigree relief
			if (fh > 0.01f || std::abs(filiEmboss) > 0.5f) {
				float lift = fh * 30.0f + filiEmboss;
				r += lift * 0.96f;
				g += lift * 0.98f;
				b += lift * 1.02f;
			}

			rgba[idx + 0] = detail::clampByte(r);
			rgba[idx + 1] = detail::clampByte(g);
			rgba[idx + 2] = detail::clampByte(b);
			rgba[idx + 3] = 255;
		}
	}
	return detail::makePair(rgba, totalW, totalH, 1);
}

} // namespace StashDropdownSprites
