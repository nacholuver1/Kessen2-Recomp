// SPDX-License-Identifier: GPL-3.0+
#include "kz_button_icons.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

// All coordinates are texels of the original 512x128 sheet. Shapes are tests of a point; each output pixel is sampled
// 4x4 times. Alpha is kept as the palette has it (0, 1 or 128: the game alpha-tests some of these draws), so the outer
// edge of a shape is hard at the output resolution and only the colour edges inside it are smoothed.
namespace
{
	constexpr int W = kKzIconSheetWidth, H = kKzIconSheetHeight, S = kKzIconScale, SS = 4;

	struct Color
	{
		int r = 0, g = 0, b = 0, a = 0;
		bool visible() const { return a > 0; }
	};

	Color unpack(uint32_t p) { return {int(p & 255), int((p >> 8) & 255), int((p >> 16) & 255), int(p >> 24)}; }
	uint32_t pack(const Color& c) { return uint32_t(c.r) | (uint32_t(c.g) << 8) | (uint32_t(c.b) << 16) | (uint32_t(c.a) << 24); }

	Color shade(Color c, float f)
	{
		c.r = std::clamp(int(c.r * f), 0, 255);
		c.g = std::clamp(int(c.g * f), 0, 255);
		c.b = std::clamp(int(c.b * f), 0, 255);
		return c;
	}

	// ---- shapes ----

	bool inEllipse(float x, float y, float cx, float cy, float rx, float ry)
	{
		const float dx = (x - cx) / rx, dy = (y - cy) / ry;
		return dx * dx + dy * dy <= 1.0f;
	}

	bool inRound(float x, float y, float x0, float y0, float x1, float y1, float r)
	{
		if (x < x0 || x > x1 || y < y0 || y > y1)
			return false;
		const float dx = std::max({x0 + r - x, 0.0f, x - (x1 - r)});
		const float dy = std::max({y0 + r - y, 0.0f, y - (y1 - r)});
		return dx * dx + dy * dy <= r * r;
	}

	// Convex polygon, points in either order.
	template <int N>
	bool inPoly(float x, float y, const float (&p)[N][2], float grow = 0.0f)
	{
		float area = 0.0f;
		for (int i = 0; i < N; ++i)
			area += p[i][0] * p[(i + 1) % N][1] - p[(i + 1) % N][0] * p[i][1];
		const float sign = area > 0 ? 1.0f : -1.0f;
		for (int i = 0; i < N; ++i)
		{
			const float ex = p[(i + 1) % N][0] - p[i][0], ey = p[(i + 1) % N][1] - p[i][1];
			const float d = sign * (ex * (y - p[i][1]) - ey * (x - p[i][0])) / std::sqrt(ex * ex + ey * ey);
			if (d < -grow)
				return false;
		}
		return true;
	}

	float segDist(float x, float y, float ax, float ay, float bx, float by)
	{
		const float ex = bx - ax, ey = by - ay, len = ex * ex + ey * ey;
		const float t = len > 0 ? std::clamp(((x - ax) * ex + (y - ay) * ey) / len, 0.0f, 1.0f) : 0.0f;
		const float dx = x - (ax + t * ex), dy = y - (ay + t * ey);
		return std::sqrt(dx * dx + dy * dy);
	}

	// ---- lettering: polylines in a unit box; -1 breaks the line ----

	const float* glyph(char c, int& n)
	{
#define KZ_GLYPH(ch, ...)                          \
	case ch:                                       \
	{                                              \
		static const float p[] = {__VA_ARGS__};    \
		n = int(sizeof(p) / sizeof(p[0])) / 2;     \
		return p;                                  \
	}
		switch (c)
		{
			KZ_GLYPH('A', 0, 1, .5f, 0, 1, 1, -1, -1, .2f, .65f, .8f, .65f)
			KZ_GLYPH('B', 0, 0, 0, 1, .7f, 1, 1, .85f, 1, .65f, .7f, .5f, 0, .5f, -1, -1, 0, 0, .65f, 0, .9f, .13f, .9f, .37f, .7f, .5f)
			KZ_GLYPH('C', 1, .15f, .75f, 0, .25f, 0, 0, .2f, 0, .8f, .25f, 1, .75f, 1, 1, .85f)
			KZ_GLYPH('E', 1, 0, 0, 0, 0, 1, 1, 1, -1, -1, 0, .5f, .8f, .5f)
			KZ_GLYPH('I', .5f, 0, .5f, 1)
			KZ_GLYPH('K', 0, 0, 0, 1, -1, -1, 1, 0, 0, .6f, -1, -1, .3f, .4f, 1, 1)
			KZ_GLYPH('L', 0, 0, 0, 1, 1, 1)
			KZ_GLYPH('M', 0, 1, 0, 0, .5f, .55f, 1, 0, 1, 1)
			KZ_GLYPH('N', 0, 1, 0, 0, 1, 1, 1, 0)
			KZ_GLYPH('R', 0, 1, 0, 0, .7f, 0, 1, .15f, 1, .38f, .7f, .53f, 0, .53f, -1, -1, .55f, .53f, 1, 1)
			KZ_GLYPH('S', 1, .12f, .75f, 0, .25f, 0, 0, .14f, 0, .36f, .25f, .5f, .75f, .5f, 1, .64f, 1, .86f, .75f, 1, .25f, 1, 0, .88f)
			KZ_GLYPH('T', 0, 0, 1, 0, -1, -1, .5f, 0, .5f, 1)
			KZ_GLYPH('U', 0, 0, 0, .8f, .25f, 1, .75f, 1, 1, .8f, 1, 0)
			KZ_GLYPH('V', 0, 0, .5f, 1, 1, 0)
			KZ_GLYPH('W', 0, 0, .25f, 1, .5f, .4f, .75f, 1, 1, 0)
			KZ_GLYPH('X', 0, 0, 1, 1, -1, -1, 1, 0, 0, 1)
			KZ_GLYPH('Y', 0, 0, .5f, .5f, 1, 0, -1, -1, .5f, .5f, .5f, 1)
			KZ_GLYPH('1', .15f, .22f, .6f, 0, .6f, 1)
			KZ_GLYPH('2', 0, .2f, .25f, 0, .75f, 0, 1, .2f, 1, .38f, 0, 1, 1, 1)
			KZ_GLYPH('3', 0, .1f, .25f, 0, .75f, 0, 1, .16f, 1, .34f, .75f, .49f, .35f, .5f, -1, -1, .75f, .49f, 1, .66f, 1, .84f, .75f, 1, .25f, 1, 0, .9f)
		default:
			n = 0;
			return nullptr;
		}
#undef KZ_GLYPH
	}

	// A line of text filling the box x0..x1, y0..y1 with strokes `weight` thick.
	bool inText(float x, float y, const char* text, float x0, float y0, float x1, float y1, float weight)
	{
		const float h = weight * 0.5f;
		if (x < x0 || x > x1 || y < y0 || y > y1)
			return false;
		const int len = int(std::strlen(text));
		const float gap = len > 1 ? weight * 0.7f : 0.0f;
		const float gw = (x1 - x0 - gap * float(len - 1)) / float(len);
		for (int i = 0; i < len; ++i)
		{
			int n = 0;
			const float* p = glyph(text[i], n);
			const float ox = x0 + float(i) * (gw + gap) + h, oy = y0 + h;
			const float sx = std::max(gw - weight, 0.0f), sy = y1 - y0 - weight;
			for (int k = 0; k + 1 < n; ++k)
			{
				if (p[2 * k] < 0 || p[2 * k + 2] < 0)
					continue;
				if (segDist(x, y, ox + p[2 * k] * sx, oy + p[2 * k + 1] * sy, ox + p[2 * k + 2] * sx, oy + p[2 * k + 3] * sy) <= h)
					return true;
			}
		}
		return false;
	}

	// ---- drawing ----

	// What a point of an icon is painted with: one of the colours its caller read from the sheet, lightened or darkened.
	// The shapes never depend on the colours, so they are worked out once per style (recorded below) and each palette
	// only fills them in: building a sheet took about 240 ms when every sample was tested again, on the GS thread, for
	// every colour set a banner uses.
	struct Ink
	{
		int role = -1;     // index into the icon's colours, -1: nothing
		float shade = 1.0f;
		bool lend = false; // invisible, only lends its colour to the filtered edge
	};

	struct Run // the samples of one output pixel that share a colour and (nearly) a shade
	{
		uint8_t role, lend, count;
		float shadeSum;
	};
	struct Pixel
	{
		uint32_t offset;
		uint16_t first, runs;
	};
	struct Rect // one replace() call
	{
		std::vector<Pixel> pixels;
		std::vector<Run> runs;
		std::vector<uint32_t> start; // per pixel: its first run
	};
	using Layout = std::vector<Rect>;

	struct Sheet
	{
		const uint32_t* src;
		int pitch;
		uint32_t* dst;
		Layout* record;       // set: only record the shapes
		const Layout* layout; // else: colour these
		mutable size_t next = 0;

		Color texel(int x, int y) const { return unpack(src[y * pitch + x]); }

		// The most frequent visible colour of a rectangle (labels are one flat colour).
		Color common(int x0, int y0, int x1, int y1) const
		{
			uint32_t seen[64];
			int count[64], n = 0;
			for (int y = y0; y < y1; ++y)
				for (int x = x0; x < x1; ++x)
				{
					const uint32_t p = src[y * pitch + x];
					if (!(p >> 24))
						continue;
					int i = 0;
					while (i < n && seen[i] != p)
						++i;
					if (i == n && n < 64)
						seen[n] = p, count[n++] = 0;
					if (i < n)
						++count[i];
				}
			int best = -1;
			for (int i = 0; i < n; ++i)
				if (best < 0 || count[i] > count[best])
					best = i;
			return best < 0 ? Color{} : unpack(seen[best]);
		}

		// Replaces the rectangle with the icon: `paint(x, y)` says what covers a point relative to its top left corner,
		// `colors` are the colours its Inks refer to.
		template <typename F>
		void replace(int x0, int y0, int x1, int y1, std::initializer_list<Color> colors, F paint) const
		{
			if (record)
			{
				Rect rect;
				for (int Y = y0 * S; Y < y1 * S; ++Y)
					for (int X = x0 * S; X < x1 * S; ++X)
					{
						Run runs[SS * SS];
						int n = 0;
						for (int j = 0; j < SS; ++j)
							for (int i = 0; i < SS; ++i)
							{
								const Ink ink = paint((X + (i + 0.5f) / SS) / S - x0, (Y + (j + 0.5f) / SS) / S - y0);
								if (ink.role < 0)
									continue;
								int k = 0;
								while (k < n && !(runs[k].role == ink.role && runs[k].lend == uint8_t(ink.lend) &&
								                  std::fabs(runs[k].shadeSum / runs[k].count - ink.shade) < 0.1f))
									++k;
								if (k == n)
									runs[n++] = {uint8_t(ink.role), uint8_t(ink.lend), 0, 0.0f};
								++runs[k].count;
								runs[k].shadeSum += ink.shade;
							}
						rect.pixels.push_back({uint32_t(Y * W * S + X), 0, uint16_t(n)});
						rect.start.push_back(uint32_t(rect.runs.size()));
						rect.runs.insert(rect.runs.end(), runs, runs + n);
					}
				record->push_back(std::move(rect));
				return;
			}

			const Rect& rect = (*layout)[next++];
			const Color* role = colors.begin();
			for (size_t p = 0; p < rect.pixels.size(); ++p)
			{
				int r = 0, g = 0, b = 0, a = 0, covered = 0, any = 0, ar = 0, ag = 0, ab = 0;
				const Run* run = rect.runs.data() + rect.start[p];
				for (const Run* const end = run + rect.pixels[p].runs; run != end; ++run)
				{
					const Color base = role[run->role];
					const Color c = shade(base, run->shadeSum / run->count);
					const int count = run->count;
					if (!run->lend && c.visible())
						r += c.r * count, g += c.g * count, b += c.b * count, a = std::max(a, c.a), covered += count;
					else if (c.r | c.g | c.b)
						ar += c.r * count, ag += c.g * count, ab += c.b * count, any += count;
				}
				Color out;
				if (covered * 2 >= SS * SS)
					out = {r / covered, g / covered, b / covered, a};
				else if (covered)
					out = {r / covered, g / covered, b / covered, 0}; // no dark fringe under bilinear sampling
				else if (any)
					out = {ar / any, ag / any, ab / any, 0};
				dst[rect.pixels[p].offset] = pack(out);
			}
		}
	};

	// The sheet's own pixels, each repeated: draws that take the nearest texel look exactly as before, and filtered
	// ones keep their pixel edges within a quarter texel.
	void enlarge(const Sheet& s)
	{
		for (int Y = 0; Y < H * S; ++Y)
			for (int X = 0; X < W * S; ++X)
				s.dst[Y * W * S + X] = s.src[(Y / S) * s.pitch + X / S];
	}

	// An invisible pixel that still lends its colour to the filtered edge.
	Ink edgeOf(Ink ink)
	{
		ink.lend = true;
		return ink;
	}
	Ink shade(Ink ink, float f)
	{
		ink.shade *= f;
		return ink;
	}

	Color xboxColor(char letter, Color sampled)
	{
		// A grey or tan symbol is the game's dimmed look: keep it. A coloured one takes the Xbox colour.
		if (std::max({sampled.r, sampled.g, sampled.b}) - std::min({sampled.r, sampled.g, sampled.b}) < 45)
			return sampled;
		Color c = letter == 'A' ? Color{110, 200, 80, 0} : letter == 'B' ? Color{230, 80, 70, 0}
		          : letter == 'X' ? Color{80, 150, 240, 0} : Color{245, 200, 50, 0};
		c.a = sampled.a;
		return c;
	}

	enum Face { Circle, Cross, Triangle, Square };

	// A face button, 26 wide and 25 high: a short cylinder with the symbol on its top.
	void faceButton(const Sheet& s, int x0, int y0, int x1, int y1, Face face, int symX, int symY, int style)
	{
		// (symX, symY) is on the symbol's stroke; the strokes alternate two palette entries, so look around it too.
		Color top = s.texel(x0 + 3, y0 + 7), edgeColor = s.texel(x0 + 12, y1 - 1);
		const char letter = face == Circle ? 'B' : face == Cross ? 'A' : face == Triangle ? 'Y' : 'X';
		Color sym = s.texel(symX, symY);
		const auto contrast = [&](const Color& c)
		{ return c.visible() ? std::abs(c.r - top.r) + std::abs(c.g - top.g) + std::abs(c.b - top.b) : -1; };
		for (const int d : {-1, 1})
			for (const Color c : {s.texel(symX + d, symY), s.texel(symX, symY + d)})
				if (contrast(c) > contrast(sym))
					sym = c;
		if (style == kKzIconsXbox)
			sym = xboxColor(letter, sym);
		if (!top.visible())
			edgeColor = {}; // a palette that only draws the symbols
		if (!sym.visible())
			sym = top;
		if (!top.visible())
			top = {};

		const Ink symbol{0}, body{1}, edge{2};
		s.replace(x0, y0, x1, y1, {sym, top, edgeColor}, [&](float x, float y) -> Ink
		{
			const float w = float(x1 - x0);
			const float cx = w * 0.5f;
			y *= 25.0f / float(y1 - y0); // some copies on the sheet are a row shorter
			{
				bool on = false;
				if (style == kKzIconsXbox)
				{
					const char text[2] = {letter, 0};
					on = inText(x, y, text, cx - 5.0f, 3.2f, cx + 5.0f, 15.0f, 2.3f);
				}
				else if (face == Circle)
					on = inEllipse(x, y, cx, 9.0f, 9.0f, 6.0f) && !inEllipse(x, y, cx, 9.0f, 7.2f, 4.3f);
				else if (face == Cross)
					on = segDist(x, y, cx - 7.5f, 4.6f, cx + 7.5f, 13.4f) <= 1.05f || segDist(x, y, cx + 7.5f, 4.6f, cx - 7.5f, 13.4f) <= 1.05f;
				else if (face == Triangle)
					on = segDist(x, y, cx, 3.4f, cx - 8.0f, 12.6f) <= 1.0f || segDist(x, y, cx, 3.4f, cx + 8.0f, 12.6f) <= 1.0f ||
					     segDist(x, y, cx - 8.0f, 12.6f, cx + 8.0f, 12.6f) <= 1.0f;
				else
					on = inRound(x, y, cx - 7.5f, 3.6f, cx + 7.5f, 14.4f, 0.6f) && !inRound(x, y, cx - 5.6f, 5.4f, cx + 5.6f, 12.6f, 0.3f);
				if (on)
					return symbol;
			}
			const bool outer = inEllipse(x, y, cx, 9.5f, cx, 9.5f) || inEllipse(x, y, cx, 15.0f, cx, 10.0f) ||
			                   (x >= 0 && x <= w && y >= 9.5f && y <= 15.0f);
			if (!outer)
				return edgeOf(edge);
			if (inEllipse(x, y, cx, 9.4f, cx - 1.6f, 8.6f))
				return shade(body, 1.07f - 0.14f * (y / 18.0f)); // the lit top
			if (inEllipse(x, y, cx, 10.1f, cx - 1.0f, 8.8f))
				return x < cx ? shade(body, 1.7f) : shade(body, 0.85f); // rim: bright lower left
			const bool inner = inEllipse(x, y, cx, 9.5f, cx - 1.0f, 8.7f) || inEllipse(x, y, cx, 15.0f, cx - 1.0f, 9.0f) ||
			                   (x >= 1.0f && x <= w - 1.0f && y >= 9.5f && y <= 15.0f);
			if (!inner)
				return y > 11.0f ? edge : shade(body, 0.75f);
			const float t = x / w;
			return shade(body, 0.80f - 0.32f * t); // the side, darker to the right
		});
	}

	// L1 R1 L2 R2: 50 x 25.
	void shoulder(const Sheet& s, int x0, int y0, const char* ps, const char* xbox, int style)
	{
		const Color top = s.texel(x0 + 30, y0 + 15);
		const Color edgeColor = top.visible() ? s.texel(x0 + 30, y0 + 24) : Color{};
		const Color textColor = s.texel(x0 + 16, y0 + 10);
		const char* label = style == kKzIconsXbox ? xbox : ps;
		const Ink text{0}, body{1}, edge{2};
		s.replace(x0, y0, x0 + 50, y0 + 25, {textColor.visible() ? textColor : top, top, edgeColor}, [&](float x, float y) -> Ink
		{
			if (inText(x, y, label, 15.0f, 4.5f, 35.0f, 15.5f, 2.0f))
				return text;
			// The silhouette: a raised middle on a rounded block.
			if (!(inRound(x, y, 0.0f, 2.0f, 50.0f, 25.0f, 6.0f) || inRound(x, y, 17.0f, 0.0f, 34.0f, 8.0f, 1.0f)))
				return edgeOf(edge);
			if (!(inRound(x, y, 1.0f, 3.0f, 49.0f, 24.0f, 5.2f) || inRound(x, y, 17.5f, 1.0f, 33.5f, 8.0f, 1.0f)))
				return y > 8.0f ? edge : shade(body, 0.7f);
			if (inRound(x, y, 4.5f, 1.0f, 45.5f, 17.5f, 3.5f))
			{
				if (x < 14.0f)
					return shade(body, 1.45f - 0.012f * y); // the lit left end
				return shade(body, (x > 36.0f ? 0.80f : 1.06f) - 0.006f * y);
			}
			return shade(body, y < 17.5f ? 0.75f : 0.48f); // sides and front
		});
	}

	// The D-pad, 27 x 26: four arms pointing inwards. `lit`: bits up, right, down, left are drawn highlighted.
	void dpad(const Sheet& s, int x0, int y0, unsigned lit, Color litColor, Color grey, Color edge)
	{
		const Ink litInk{0}, greyInk{1}, edgeInk{2};
		s.replace(x0, y0, x0 + 27, y0 + 26, {litColor, grey, edge}, [&](float x, float y) -> Ink
		{
			static const float arm[4][5][2] = {
				{{9.0f, 0.0f}, {18.5f, 0.0f}, {18.5f, 8.0f}, {13.75f, 12.4f}, {9.0f, 8.0f}},
				{{27.0f, 7.0f}, {27.0f, 18.0f}, {20.5f, 18.0f}, {15.6f, 12.75f}, {20.5f, 7.0f}},
				{{18.5f, 26.0f}, {9.0f, 26.0f}, {9.0f, 18.0f}, {13.75f, 13.8f}, {18.5f, 18.0f}},
				{{0.5f, 18.0f}, {0.5f, 7.0f}, {7.0f, 7.0f}, {11.9f, 12.75f}, {7.0f, 18.0f}}};
			for (int i = 0; i < 4; ++i)
			{
				if (!inPoly(x, y, arm[i]))
					continue;
				const bool on = (lit >> i) & 1;
				const Ink c = on ? litInk : greyInk;
				if (!inPoly(x, y, arm[i], -1.0f))
					return on ? shade(c, 0.72f) : edgeInk;
				return shade(c, 1.12f - 0.010f * y);
			}
			return edgeOf(edgeInk);
		});
	}

	// A stick, 25 x 21: a round cap on a short stem.
	void stick(const Sheet& s, int x0, int y0)
	{
		const Color top = s.texel(x0 + 12, y0 + 4);
		const Color edgeColor = top.visible() ? s.texel(x0 + 12, y0 + 20) : Color{};
		const Ink body{0}, edge{1};
		s.replace(x0, y0, x0 + 25, y0 + 21, {top, edgeColor}, [&](float x, float y) -> Ink
		{
			const bool cap = inEllipse(x, y, 12.5f, 7.0f, 12.5f, 7.0f);
			const bool stem = inRound(x, y, 7.0f, 10.0f, 18.0f, 21.0f, 1.5f);
			if (!cap && !stem)
				return edgeOf(edge);
			if (cap)
			{
				if (inEllipse(x, y, 12.0f, 5.6f, 10.0f, 4.8f))
					return inEllipse(x, y, 8.5f, 3.9f, 4.0f, 1.3f) ? shade(body, 1.45f) : shade(body, 1.10f - 0.025f * y);
				return inEllipse(x, y, 12.5f, 6.6f, 11.4f, 6.2f) ? shade(body, 0.78f) : edge;
			}
			if (x < 8.0f || x > 17.0f || y > 20.0f)
				return edge;
			return shade(body, x < 11.0f ? 0.75f : 0.45f);
		});
	}

	// SELECT (a bar) and START (a wedge); the Xbox View and Menu buttons are round.
	void smallButton(const Sheet& s, int x0, int y0, int x1, int y1, bool start, int style)
	{
		const Color top = s.texel(x0 + 9, y0 + 5);
		const Color edgeColor = top.visible() ? s.common(x0, y1 - 1, x1, y1) : Color{};
		const float w = float(x1 - x0), h = float(y1 - y0);
		const Ink body{0}, edge{1};
		s.replace(x0, y0, x1, y1, {top, edgeColor}, [&, start, style](float x, float y) -> Ink
		{
			if (style == kKzIconsXbox)
			{
				const float cx = w * 0.5f, cy = h * 0.5f;
				if (!inEllipse(x, y, cx, cy, h * 0.56f, h * 0.5f))
					return edgeOf(edge);
				if (!inEllipse(x, y, cx, cy, h * 0.56f - 0.9f, h * 0.5f - 0.9f))
					return edge;
				const Ink ink = shade(body, 2.3f);
				if (start) // Menu: three lines
				{
					for (int i = -1; i <= 1; ++i)
						if (inRound(x, y, cx - 3.6f, cy + i * 2.4f - 0.6f, cx + 3.6f, cy + i * 2.4f + 0.6f, 0.5f))
							return ink;
				}
				else // View: two overlapping windows
				{
					const bool back = inRound(x, y, cx - 3.8f, cy - 3.4f, cx + 1.4f, cy + 1.0f, 0.4f) &&
					                  !inRound(x, y, cx - 2.8f, cy - 2.4f, cx + 0.4f, cy, 0.2f);
					const bool front = inRound(x, y, cx - 1.4f, cy - 1.0f, cx + 3.8f, cy + 3.4f, 0.4f);
					const bool hole = inRound(x, y, cx - 0.4f, cy, cx + 2.8f, cy + 2.4f, 0.2f);
					if ((front && !hole) || (back && !front))
						return ink;
				}
				return shade(body, 1.05f - 0.02f * y);
			}
			static const float wedge[4][2] = {{0.5f, 0.5f}, {23.0f, 6.0f}, {23.0f, 8.0f}, {0.5f, 14.5f}};
			const bool in = start ? inPoly(x, y, wedge) : inRound(x, y, 0.0f, 0.0f, w, h, 2.0f);
			if (!in)
				return edgeOf(edge);
			const bool inner = start ? inPoly(x, y, wedge, -1.0f) : inRound(x, y, 1.0f, 1.0f, w - 1.0f, h - 1.0f, 1.2f);
			if (!inner)
				return edge;
			if (y > h * 0.70f)
				return shade(body, 0.60f);
			return shade(body, y > h * 0.55f && x > 2.0f && x < w - 3.0f ? 1.5f : 1.05f);
		});
	}

	// A caption such as SELECT or L3, redrawn sharp in its own colour.
	void caption(const Sheet& s, int x0, int y0, int x1, int y1, const char* text, float weight)
	{
		const Color c = s.common(x0, y0, x1, y1);
		const float w = float(x1 - x0), h = float(y1 - y0);
		const Ink ink{0};
		s.replace(x0, y0, x1, y1, {c}, [&](float x, float y) -> Ink
		{ return inText(x, y, text, 0.0f, 0.0f, w, h, weight) ? ink : edgeOf(ink); });
	}

	void drawIcons(const Sheet& s, int style)
	{
		const bool xbox = style == kKzIconsXbox;

		faceButton(s, 128, 1, 154, 26, Circle, 133, 9, style);
		faceButton(s, 160, 1, 186, 26, Cross, 173, 9, style);
		faceButton(s, 192, 1, 218, 26, Triangle, 205, 13, style);
		faceButton(s, 224, 1, 250, 26, Square, 237, 5, style);
		faceButton(s, 304, 34, 330, 58, Cross, 317, 43, style);
		faceButton(s, 336, 35, 362, 58, Cross, 349, 44, style);
		faceButton(s, 304, 66, 330, 90, Triangle, 317, 78, style);
		faceButton(s, 336, 67, 362, 90, Triangle, 349, 79, style);

		shoulder(s, 131, 65, "L1", "LB", style);
		shoulder(s, 187, 65, "R1", "RB", style);
		shoulder(s, 131, 97, "L2", "LT", style);
		shoulder(s, 187, 97, "R2", "RT", style);

		// All D-pads take their greys from the unlit one, and the highlight colour from the first lit arm.
		const Color grey = s.texel(141, 36), padEdge = s.texel(140, 57), lit = s.texel(253, 70);
		dpad(s, 128, 33, 0x0, lit, grey, padEdge);
		dpad(s, 240, 65, 0x5, lit, grey, padEdge); // up, down
		dpad(s, 272, 65, 0xA, lit, grey, padEdge); // right, left
		dpad(s, 240, 97, 0xE, lit, grey, padEdge); // right, down, left
		dpad(s, 272, 97, 0xD, lit, grey, padEdge); // up, down, left
		dpad(s, 304, 97, 0xB, lit, grey, padEdge); // up, right, left
		dpad(s, 336, 97, 0x7, lit, grey, padEdge); // up, right, down

		stick(s, 1, 68);
		stick(s, 30, 100);
		stick(s, 260, 4);
		stick(s, 339, 4);

		smallButton(s, 177, 33, 199, 46, false, style);
		smallButton(s, 233, 32, 256, 47, true, style);

		caption(s, 35, 68, 45, 79, "L", 2.0f);
		caption(s, 25, 81, 56, 89, "STICK", 1.3f);
		caption(s, 10, 100, 21, 111, "R", 2.0f);
		caption(s, 1, 113, 32, 121, "STICK", 1.3f);
		caption(s, 289, 13, 308, 25, xbox ? "LS" : "L3", 2.2f);
		caption(s, 316, 13, 336, 25, xbox ? "RS" : "R3", 2.2f);
		caption(s, 165, 48, 213, 60, xbox ? "VIEW" : "SELECT", 1.7f);
		caption(s, 223, 48, 265, 60, xbox ? "MENU" : "START", 1.7f);
	}
}

namespace
{
	std::atomic<int> g_iconStyle{kKzIconsOriginal};
	std::atomic<uint32_t> g_iconChanges{0};

	// The recorded shapes of a style (1 or 2), worked out on first use.
	const Layout& layoutFor(int style)
	{
		static std::once_flag once[2];
		static Layout layouts[2];
		const int i = style == kKzIconsXbox ? 1 : 0;
		std::call_once(once[i], [&]
		{
			const std::vector<uint32_t> blank(size_t(W) * H, 0);
			drawIcons(Sheet{blank.data(), W, nullptr, &layouts[i], nullptr}, style);
		});
		return layouts[i];
	}
}

void KzSetButtonIconStyle(int style)
{
	const int wanted = style == kKzIconsPlayStation || style == kKzIconsXbox ? style : kKzIconsOriginal;
	if (wanted != kKzIconsOriginal)
	{
		// Both now, on the caller's thread (about half a second, once, at start-up): none of it on the GS thread later.
		static std::once_flag logged;
		const auto start = std::chrono::steady_clock::now();
		layoutFor(kKzIconsPlayStation);
		layoutFor(kKzIconsXbox);
		std::call_once(logged, [&]
		{
			std::fprintf(stderr, "[icons] shapes recorded in %.0f ms\n",
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
		});
	}
	if (g_iconStyle.exchange(wanted, std::memory_order_relaxed) != wanted)
		g_iconChanges.fetch_add(1, std::memory_order_release); // after the style: a reader of the count sees it
}

int KzButtonIconStyle() { return g_iconStyle.load(std::memory_order_relaxed); }
uint32_t KzButtonIconChanges() { return g_iconChanges.load(std::memory_order_acquire); }

// uint64_t is not the same type as PCSX2's u64 on every compiler; MSVC's are both unsigned long long.
bool KzIsButtonSheet(uint64_t texHash) { return texHash == kKzIconSheetHash; }

void kzDrawButtonSheet(const uint32_t* src, int srcPitch, uint32_t* dst, int style)
{
	const Sheet s{src, srcPitch, dst, nullptr, &layoutFor(style)};
	enlarge(s);
	drawIcons(s, style);
}
