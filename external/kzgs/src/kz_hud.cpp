// SPDX-License-Identifier: GPL-3.0+
#include "kz_hud.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <ppl.h>
#endif

namespace
{
	constexpr int W = kKzHudWidth, H = kKzHudHeight, S = kKzHudScale;
	constexpr int OW = W * S, OH = H * S;

	enum Face : int
	{
		Serif, // names and the gauge's words
		Plain, // digits
	};

	// A word on a sheet: the columns it lies in (x0..x1, texels; words touch, so these are cuts between them) and the
	// rows. Its ink within that box is measured from the texture, and the redrawn word fills exactly that.
	struct Word
	{
		const char* text;
		uint16_t x0, x1, y0, y1;
		Face face;
	};

	// The HUD sheet's lettering.
	const Word kHudWords[] = {
		{"Liu", 320, 353, 0, 23, Serif}, {"Cao", 353, 389, 0, 23, Serif}, {"Sun", 390, 430, 0, 23, Serif},
		{"Yi", 432, 455, 0, 23, Serif}, {"Xi", 455, 482, 0, 23, Serif},
		{"0", 368, 380, 32, 50, Plain}, {"1", 381, 389, 32, 50, Plain}, {"2", 392, 403, 32, 50, Plain},
		{"3", 404, 415, 32, 50, Plain}, {"4", 417, 428, 32, 50, Plain}, {"5", 429, 440, 32, 50, Plain},
		{"6", 441, 452, 32, 50, Plain}, {"7", 453, 464, 32, 50, Plain}, {"8", 465, 476, 32, 50, Plain},
		{"9", 477, 488, 32, 50, Plain}, {"Meng", 416, 460, 96, 121, Serif},
	};

	// One row of a name sheet: the cuts between the words, one more than there are words.
	struct Row
	{
		uint16_t y0, y1;
		const char* words; // separated by spaces
		uint16_t cuts[16];
	};
	struct NameSheet
	{
		uint64_t hash;
		Row rows[3];
	};
	const NameSheet kNames[] = {
		{0xe919288068da0abull, {
			{0, 31, "Liu Bei Guan Yu Fei Mei Zhao Yun Li Luo Sun Ma Chao Wei", {0, 31, 63, 111, 136, 166, 200, 246, 280, 302, 342, 381, 414, 462, 498}},
			{32, 68, "Zhang Zhuge Liang Sanniang Huang Zhong Jiang Pang Tong", {0, 55, 110, 165, 248, 304, 360, 408, 453, 501}},
			{72, 103, "Yan Xu Shu Guan Zhou Bu Su Cai Mao Dai Cao Himiko Xun", {0, 32, 61, 102, 151, 198, 224, 248, 279, 320, 351, 390, 455, 495}},
		}},
		{0xefdb177d22e397b4ull, {
			{0, 36, "Ping Cang Dong Xuanfeng Hong Cheng Deng Ning Meng", {0, 39, 86, 135, 221, 270, 326, 374, 421, 473}},
			{40, 71, "Su Xiahou Yuan Ba Liao Ren Hu Zhi Sima Yi De Jin Xi Dun", {0, 24, 89, 133, 160, 199, 232, 256, 287, 335, 359, 385, 415, 439, 477}},
			{72, 105, "Dian He Yue Jin Guo Jia Ai Shao Quan Zhou Gan Taishi Ci", {0, 41, 69, 105, 134, 175, 206, 232, 278, 327, 373, 413, 471, 496}},
		}},
	};

	std::vector<Word> nameWords(const NameSheet& sheet)
	{
		static std::mutex keep;
		static std::vector<std::unique_ptr<char[]>> strings; // the words' text, for the program's life
		std::vector<Word> out;
		for (const Row& row : sheet.rows)
		{
			const char* p = row.words;
			for (int i = 0; *p; ++i)
			{
				const char* end = std::strchr(p, ' ');
				const size_t n = end ? size_t(end - p) : std::strlen(p);
				auto s = std::make_unique<char[]>(n + 1);
				std::memcpy(s.get(), p, n);
				s[n] = 0;
				out.push_back({s.get(), row.cuts[i], row.cuts[i + 1], row.y0, row.y1, Serif});
				std::lock_guard<std::mutex> lock(keep);
				strings.push_back(std::move(s));
				p = end ? end + 1 : p + n;
			}
		}
		return out;
	}

	// ---- the font ----

	// A word's shape: how much of each pixel the letters cover, trimmed to the ink.
	struct Shape
	{
		int w = 0, h = 0;
		std::vector<uint8_t> cover;
	};

	Shape renderWord(const char* text, Face face)
	{
		Shape out;
#ifdef _WIN32
		constexpr int cw = 1024, ch = 200, size = 112;
		BITMAPINFO bi{};
		bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
		bi.bmiHeader.biWidth = cw;
		bi.bmiHeader.biHeight = -ch;
		bi.bmiHeader.biPlanes = 1;
		bi.bmiHeader.biBitCount = 32;
		void* bits = nullptr;
		HDC dc = CreateCompatibleDC(nullptr);
		HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
		HFONT font = CreateFontW(-size, 0, 0, 0, face == Serif ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
			OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face == Serif ? L"Times New Roman" : L"Arial");
		if (bmp && font)
		{
			const HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, font);
			std::memset(bits, 0, size_t(cw) * ch * 4);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, RGB(255, 255, 255));
			TextOutA(dc, 40, 40, text, int(std::strlen(text)));
			GdiFlush();
			const uint32_t* px = static_cast<const uint32_t*>(bits);
			int x0 = cw, y0 = ch, x1 = 0, y1 = 0;
			for (int y = 0; y < ch; ++y)
				for (int x = 0; x < cw; ++x)
					if (px[y * cw + x] & 0xFF)
						x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
			if (x1 > x0)
			{
				out.w = x1 - x0, out.h = y1 - y0;
				out.cover.resize(size_t(out.w) * out.h);
				for (int y = 0; y < out.h; ++y)
					for (int x = 0; x < out.w; ++x)
						out.cover[size_t(y) * out.w + x] = uint8_t(px[(y0 + y) * cw + x0 + x] & 0xFF);
			}
			SelectObject(dc, oldBmp);
			SelectObject(dc, oldFont);
		}
		if (font)
			DeleteObject(font);
		if (bmp)
			DeleteObject(bmp);
		if (dc)
			DeleteDC(dc);
#endif
		return out;
	}

	struct Lettering
	{
		std::vector<Word> words;
		std::vector<Shape> shapes;
	};

	// [0] the HUD sheet, [1..] the name sheets. Built once, by the thread that first turns the setting on.
	const std::vector<Lettering>& lettering()
	{
		static std::once_flag once;
		static std::vector<Lettering> all;
		std::call_once(once, [] {
			all.resize(1 + std::size(kNames));
			all[0].words.assign(std::begin(kHudWords), std::end(kHudWords));
			for (size_t i = 0; i < std::size(kNames); ++i)
				all[1 + i].words = nameWords(kNames[i]);
			for (Lettering& l : all)
				for (const Word& w : l.words)
					l.shapes.push_back(renderWord(w.text, w.face));
		});
		return all;
	}

	// ---- drawing ----

	int lum(uint32_t c) { return int((c & 0xFF) * 3 + ((c >> 8) & 0xFF) * 6 + ((c >> 16) & 0xFF)) / 10; }
	uint32_t alphaOf(uint32_t c) { return c >> 24; }

	uint32_t mix(uint32_t a, uint32_t b, float t)
	{
		uint32_t out = 0;
		for (int s = 0; s < 24; s += 8)
		{
			const float va = float((a >> s) & 0xFF), vb = float((b >> s) & 0xFF);
			out |= uint32_t(va + (vb - va) * t + 0.5f) << s;
		}
		return out;
	}

	// The word's own ink inside its box, and the two colours it is drawn with in this palette: the rim (texels next to
	// nothing) and the letter (the inner texels that differ most from the rim).
	struct Ink
	{
		int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		uint32_t rim = 0, fill = 0;
		bool ok = false;
	};

	Ink inkOf(const uint32_t* src, const Word& w)
	{
		Ink k;
		k.x0 = W, k.y0 = H;
		const auto opaque = [&](int x, int y) {
			return x >= w.x0 && x < w.x1 && y >= w.y0 && y < w.y1 && alphaOf(src[y * W + x]) != 0;
		};
		std::vector<uint32_t> rim, inner;
		for (int y = w.y0; y < std::min<int>(w.y1, H); ++y)
			for (int x = w.x0; x < std::min<int>(w.x1, W); ++x)
			{
				if (!opaque(x, y))
					continue;
				k.x0 = std::min(k.x0, x), k.x1 = std::max(k.x1, x + 1);
				k.y0 = std::min(k.y0, y), k.y1 = std::max(k.y1, y + 1);
				const bool edge = !opaque(x - 1, y) || !opaque(x + 1, y) || !opaque(x, y - 1) || !opaque(x, y + 1);
				(edge ? rim : inner).push_back(src[y * W + x]);
			}
		if (rim.empty() || inner.empty() || k.x1 - k.x0 < 3 || k.y1 - k.y0 < 6)
			return k;
		const auto average = [](const std::vector<uint32_t>& v, size_t n) {
			uint64_t sum[4] = {};
			for (size_t i = 0; i < n; ++i)
				for (int c = 0; c < 4; ++c)
					sum[c] += (v[i] >> (8 * c)) & 0xFF;
			uint32_t out = 0;
			for (int c = 0; c < 4; ++c)
				out |= uint32_t((sum[c] + n / 2) / n) << (8 * c);
			return out;
		};
		k.rim = average(rim, rim.size());
		const int rimLum = lum(k.rim);
		std::stable_sort(inner.begin(), inner.end(), [rimLum](uint32_t a, uint32_t b) {
			return std::abs(lum(a) - rimLum) > std::abs(lum(b) - rimLum);
		});
		k.fill = average(inner, std::max<size_t>(inner.size() / 3, 1));
		k.ok = true;
		return k;
	}

	// Draws one word over its ink's place: letters in the fill colour with a rim of `radius` output pixels round them.
	void drawWord(const Shape& shape, const Word& w, const Ink& k, float radius, uint32_t* dst)
	{
		const int bw = (k.x1 - k.x0) * S, bh = (k.y1 - k.y0) * S;
		const int pad = int(radius + 0.5f);
		const int iw = bw - 2 * pad, ih = bh - 2 * pad;
		if (iw < 2 || ih < 2 || shape.cover.empty())
			return;
		// the letters, scaled to the inside of the box (area average)
		std::vector<float> fill(size_t(bw) * bh, 0.0f);
		for (int y = 0; y < ih; ++y)
			for (int x = 0; x < iw; ++x)
			{
				const int sx0 = x * shape.w / iw, sx1 = std::max((x + 1) * shape.w / iw, sx0 + 1);
				const int sy0 = y * shape.h / ih, sy1 = std::max((y + 1) * shape.h / ih, sy0 + 1);
				int sum = 0;
				for (int sy = sy0; sy < sy1; ++sy)
					for (int sx = sx0; sx < sx1; ++sx)
						sum += shape.cover[size_t(sy) * shape.w + sx];
				fill[size_t(y + pad) * bw + x + pad] = float(sum) / float((sx1 - sx0) * (sy1 - sy0) * 255);
			}
		// Distance from the letters, for the rim: two passes over the box, with a ring of "far" round it so that no
		// pixel needs a bounds test (this runs on the GS thread while the game waits).
		const int dw = bw + 2;
		std::vector<float> dist(size_t(dw) * (bh + 2), 1e9f);
		for (int y = 0; y < bh; ++y)
			for (int x = 0; x < bw; ++x)
				if (fill[size_t(y) * bw + x] >= 0.5f)
					dist[size_t(y + 1) * dw + x + 1] = 0.0f;
		const auto near4 = [](float d, float side, float edge, float corner1, float corner2) {
			return std::min({d, side + 1.0f, edge + 1.0f, std::min(corner1, corner2) + 1.414f});
		};
		for (int y = 1; y <= bh; ++y)
		{
			float* d = &dist[size_t(y) * dw];
			const float* up = d - dw;
			for (int x = 1; x <= bw; ++x)
				d[x] = near4(d[x], d[x - 1], up[x], up[x - 1], up[x + 1]);
		}
		for (int y = bh; y >= 1; --y)
		{
			float* d = &dist[size_t(y) * dw];
			const float* down = d + dw;
			for (int x = bw; x >= 1; --x)
				d[x] = near4(d[x], d[x + 1], down[x], down[x + 1], down[x - 1]);
		}
		// the box is the word's alone: clear it (words' boxes only meet where nothing is drawn), then paint
		for (int y = w.y0 * S; y < std::min<int>(w.y1 * S, OH); ++y)
			for (int x = w.x0 * S; x < std::min<int>(w.x1 * S, OW); ++x)
				dst[size_t(y) * OW + x] = k.rim & 0x00FFFFFFu;
		for (int y = 0; y < bh; ++y)
			for (int x = 0; x < bw; ++x)
			{
				const size_t i = size_t(y) * bw + x;
				const float f = fill[i];
				const float cover = std::clamp(radius + 0.5f - dist[size_t(y + 1) * dw + x + 1], 0.0f, 1.0f);
				if (cover <= 0.0f && f <= 0.0f)
					continue;
				// The game's draws use the alpha in their own way (a name's letter is alpha 1, its rim 128): keep the
				// two values, and only soften the outer edge.
				const uint32_t a = f >= 0.5f ? alphaOf(k.fill) : uint32_t(float(alphaOf(k.rim)) * cover + 0.5f);
				dst[size_t(k.y0 * S + y) * OW + k.x0 * S + x] = mix(k.rim, k.fill, std::min(f, 1.0f)) | (a << 24);
			}
	}

	// Scale2x: doubles a picture and rounds its diagonal steps, keeping one-texel lines.
	void scale2x(const std::vector<uint32_t>& in, int w, int h, std::vector<uint32_t>& out)
	{
		out.resize(size_t(w) * h * 4);
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
			{
				const uint32_t p = in[size_t(y) * w + x];
				const uint32_t a = y ? in[size_t(y - 1) * w + x] : p, b = x + 1 < w ? in[size_t(y) * w + x + 1] : p;
				const uint32_t c = x ? in[size_t(y) * w + x - 1] : p, d = y + 1 < h ? in[size_t(y + 1) * w + x] : p;
				uint32_t* o = &out[size_t(y) * 2 * w * 2 + x * 2];
				o[0] = c == a && c != d && a != b ? a : p;
				o[1] = a == b && a != c && b != d ? b : p;
				o[w * 2] = d == c && d != b && c != a ? c : p;
				o[w * 2 + 1] = b == d && b != a && d != c ? d : p;
			}
	}

	struct Frames
	{
		std::vector<uint8_t> gray;      // OW x OH
		std::vector<uint32_t> reference; // W x H
	};

	std::atomic<int> g_mode{kKzHudOriginal};
	std::atomic<uint32_t> g_changes{0};
	std::mutex g_mutex; // g_frames and g_source
	std::shared_ptr<const Frames> g_frames;
	std::vector<uint32_t> g_source;
	bool g_source_taken = false;

	// The frames from the upscaler's picture, in this palette's colours. false: this palette is no tint of the
	// reference, so the picture does not apply.
	bool tintFrames(const Frames& frames, const uint32_t* src, const uint8_t* idx, const uint32_t* pal, uint32_t* dst)
	{
		// each index's brightness in the reference
		double sum[16] = {}, count[16] = {};
		for (int i = 0; i < W * H; ++i)
			if (alphaOf(frames.reference[i]) != 0)
				sum[idx[i] & 15] += lum(frames.reference[i]), count[idx[i] & 15] += 1;
		struct Node
		{
			float at;
			uint32_t colour;
		};
		std::vector<Node> ramp;
		double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
		for (int i = 0; i < 16; ++i)
		{
			if (count[i] == 0 || alphaOf(pal[i]) == 0)
				continue;
			const double x = sum[i] / count[i], y = lum(pal[i]), c = count[i];
			ramp.push_back({float(x), pal[i]});
			n += c, sx += c * x, sy += c * y, sxx += c * x * x, syy += c * y * y, sxy += c * x * y;
		}
		if (ramp.size() < 3)
			return false;
		const double vx = sxx - sx * sx / n, vy = syy - sy * sy / n;
		if (vx <= 0 || vy <= 0 || std::abs((sxy - sx * sy / n) / std::sqrt(vx * vy)) < 0.85)
			return false;
		std::sort(ramp.begin(), ramp.end(), [](const Node& a, const Node& b) { return a.at < b.at; });
		uint32_t table[256];
		for (int v = 0; v < 256; ++v)
		{
			size_t j = 0;
			while (j < ramp.size() && ramp[j].at < v)
				++j;
			if (j == 0)
				table[v] = ramp.front().colour;
			else if (j == ramp.size())
				table[v] = ramp.back().colour;
			else
				table[v] = mix(ramp[j - 1].colour, ramp[j].colour,
					(v - ramp[j - 1].at) / std::max(ramp[j].at - ramp[j - 1].at, 0.001f));
		}
		// the shapes (and the alpha values the game's draws rely on) from the texture itself, edges rounded
		static std::vector<uint32_t> one, two, four; // GS thread only
		one.assign(src, src + W * H);
		scale2x(one, W, H, two);
		scale2x(two, W * 2, H * 2, four);
		for (int i = 0; i < OW * OH; ++i)
		{
			const uint32_t a = four[i] & 0xFF000000u;
			dst[i] = (a ? table[frames.gray[i]] & 0x00FFFFFFu : four[i] & 0x00FFFFFFu) | a;
		}
		return true;
	}
}

void kzDrawHudSheet(uint64_t texHash, uint64_t clutHash, const uint8_t* idx, const uint32_t* pal, uint32_t* dst)
{
	static std::vector<uint32_t> src; // GS thread only
	src.resize(W * H);
	for (int i = 0; i < W * H; ++i)
		src[i] = pal[idx[i] & 15];

	std::shared_ptr<const Frames> frames;
	if (texHash == kKzHudSheetHash && g_mode.load(std::memory_order_relaxed) == kKzHudAi)
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		frames = g_frames;
		if (!frames && clutHash == kKzHudRefClutHash && !g_source_taken && g_source.empty())
			g_source = src;
	}
	if (!frames || !tintFrames(*frames, src.data(), idx, pal, dst))
		for (int y = 0; y < OH; ++y)
			for (int x = 0; x < OW; ++x)
				dst[size_t(y) * OW + x] = src[(y / S) * W + x / S];

	size_t sheet = 0;
	for (size_t i = 0; i < std::size(kNames); ++i)
		if (kNames[i].hash == texHash)
			sheet = i + 1;
	const Lettering& l = lettering()[sheet];
	const auto one = [&](size_t i) {
		const Ink k = inkOf(src.data(), l.words[i]);
		// the rim as wide as the game's: one texel round the gauge's words and digits, one and a half round the names
		if (k.ok)
			drawWord(l.shapes[i], l.words[i], k, sheet ? 6.0f : 4.0f, dst);
	};
	// The words' boxes do not overlap, so they are drawn side by side: a name sheet's 37 words took 31 ms in a row,
	// and the game waits for this thread.
#ifdef _WIN32
	concurrency::parallel_for(size_t(0), l.words.size(), one);
#else
	for (size_t i = 0; i < l.words.size(); ++i)
		one(i);
#endif
}

void KzSetHudMode(int mode)
{
	if (mode != kKzHudOriginal)
		lettering(); // on the caller's thread, once, so the GS thread never builds the letters
	if (g_mode.exchange(mode, std::memory_order_relaxed) != mode)
		g_changes.fetch_add(1, std::memory_order_release); // after the value: a reader of the count sees it
}

int KzHudMode() { return g_mode.load(std::memory_order_relaxed); }
uint32_t KzHudChanges() { return g_changes.load(std::memory_order_acquire); }

bool KzIsHudSheet(uint64_t texHash)
{
	if (texHash == kKzHudSheetHash)
		return true;
	for (const NameSheet& s : kNames)
		if (s.hash == texHash)
			return true;
	return false;
}

bool KzTakeHudSource(uint32_t* rgba)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_source.empty())
		return false;
	std::memcpy(rgba, g_source.data(), g_source.size() * sizeof(uint32_t));
	g_source.clear();
	g_source_taken = true;
	return true;
}

void KzSetHudFrames(const uint8_t* gray, const uint32_t* reference)
{
	auto f = std::make_shared<Frames>();
	f->gray.assign(gray, gray + size_t(OW) * OH);
	f->reference.assign(reference, reference + size_t(W) * H);
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_frames = std::move(f);
		g_source.clear();
	}
	g_changes.fetch_add(1, std::memory_order_release);
}
