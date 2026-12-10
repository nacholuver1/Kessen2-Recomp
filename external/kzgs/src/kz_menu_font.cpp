// SPDX-License-Identifier: GPL-3.0+
#include "kz_menu_font.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

// The letters are drawn once into a coverage mask (how much of each output pixel the strokes cover); each palette of
// the sheet then only colours that mask, which takes a few milliseconds on the GS thread.
namespace
{
	constexpr int W = kKzFontSheetWidth, H = kKzFontSheetHeight, S = kKzFontScale;
	constexpr int CellW = 14, CellH = 28;
	constexpr float Width = 1.8f; // stroke width in sheet texels: as much ink as the original letters
	constexpr float Inset = 0.75f; // letters sit this far right of the paths, clear of the empty strip at the left

	struct Glyph
	{
		int row, col;
		const char* path;
	};
	const Glyph kGlyphs[] = {
#define G(row, col, path) {row, col, path},
#include "kz_menu_font_glyphs.inc"
#undef G
	};

	// One straight piece of a stroke: round ends, distance measured to the output pixel's centre.
	void segment(std::vector<uint8_t>& mask, float ax, float ay, float bx, float by, float width)
	{
		const float r = width * 0.5f * S;
		ax *= S, ay *= S, bx *= S, by *= S;
		const int x0 = std::max(int(std::floor(std::min(ax, bx) - r - 1)), 0);
		const int y0 = std::max(int(std::floor(std::min(ay, by) - r - 1)), 0);
		const int x1 = std::min(int(std::ceil(std::max(ax, bx) + r + 1)), W * S);
		const int y1 = std::min(int(std::ceil(std::max(ay, by) + r + 1)), H * S);
		const float ex = bx - ax, ey = by - ay, len = ex * ex + ey * ey;
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x)
			{
				const float px = x + 0.5f - ax, py = y + 0.5f - ay;
				const float t = len > 0 ? std::clamp((px * ex + py * ey) / len, 0.0f, 1.0f) : 0.0f;
				const float dx = px - t * ex, dy = py - t * ey;
				const float cover = std::clamp(r + 0.5f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
				uint8_t& m = mask[size_t(y) * W * S + x];
				m = std::max(m, uint8_t(cover * 255.0f + 0.5f));
			}
	}

	// Draws a glyph's path with its cell's top left corner at (ox, oy). The commands are listed in the .inc file.
	void path(std::vector<uint8_t>& mask, const char* p, float ox, float oy)
	{
		float width = Width, penX = 0, penY = 0;
		char command = 0;
		while (*p)
		{
			if (*p == ' ')
			{
				++p;
				continue;
			}
			if (*p >= 'A' && *p <= 'Z')
				command = *p++;
			float v[6];
			const int count = command == 'C' ? 6 : command == 'W' ? 1 : 2;
			for (int i = 0; i < count; ++i)
			{
				char* end = nullptr;
				v[i] = std::strtof(p, &end); // the game never changes the C locale's decimal point
				if (end == p)
					return;
				p = end;
			}
			if (command == 'W')
				width = v[0];
			else if (command == 'U')
			{
				for (const Glyph& g : kGlyphs)
					if (g.row == int(v[0]) && g.col == int(v[1]))
						path(mask, g.path, ox, oy);
			}
			else if (command == 'M')
				penX = v[0], penY = v[1];
			else if (command == 'L')
			{
				segment(mask, ox + penX, oy + penY, ox + v[0], oy + v[1], width);
				penX = v[0], penY = v[1];
			}
			else if (command == 'C')
			{
				float lastX = penX, lastY = penY;
				for (int i = 1; i <= 16; ++i)
				{
					const float t = i / 16.0f, u = 1.0f - t;
					const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
					const float x = a * penX + b * v[0] + c * v[2] + d * v[4];
					const float y = a * penY + b * v[1] + c * v[3] + d * v[5];
					segment(mask, ox + lastX, oy + lastY, ox + x, oy + y, width);
					lastX = x, lastY = y;
				}
				penX = v[4], penY = v[5];
			}
			else
				return;
		}
	}

	const std::vector<uint8_t>& coverage()
	{
		static std::once_flag once;
		static std::vector<uint8_t> mask;
		std::call_once(once, [&]
		{
			const auto start = std::chrono::steady_clock::now();
			mask.assign(size_t(W * S) * (H * S), 0);
			std::vector<uint8_t> cell(mask.size(), 0);
			for (const Glyph& g : kGlyphs)
			{
				if (g.row * CellH >= H || (g.row == 3 && g.col >= 30)) // bases other letters share, not on the sheet
					continue;
				const int cx = g.col * CellW * S, cy = g.row * CellH * S;
				path(cell, g.path, float(g.col * CellW) + Inset, float(g.row * CellH));
				// Copy the letter's own cell only: nothing may bleed into a neighbour the game draws. The game's quads reach
				// half a texel into the next cell (it showed as a tick), and forced bilinear filtering reads a quarter texel
				// further, so the left three quarters of a texel of every cell stay empty.
				for (int y = cy; y < cy + CellH * S; ++y)
					for (int x = cx + S * 3 / 4; x < cx + CellW * S; ++x)
						mask[size_t(y) * W * S + x] = cell[size_t(y) * W * S + x];
				for (int y = std::max(cy - 2 * S, 0); y < std::min(cy + (CellH + 2) * S, H * S); ++y)
					for (int x = std::max(cx - 2 * S, 0); x < std::min(cx + (CellW + 2) * S, W * S); ++x)
						cell[size_t(y) * W * S + x] = 0;
			}
			std::fprintf(stderr, "[font] letters drawn in %.0f ms\n",
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
		});
		return mask;
	}

	std::atomic<bool> g_sharp{false};
	std::atomic<uint32_t> g_changes{0};
}

void kzDrawFontSheet(const uint32_t* src, int srcPitch, uint32_t* dst)
{
	uint32_t ink = 0;
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x)
			if (const uint32_t p = src[y * srcPitch + x]; (p >> 24) > (ink >> 24))
				ink = p;
	const uint32_t rgb = ink & 0x00FFFFFFu, alpha = ink >> 24;
	const std::vector<uint8_t>& mask = coverage();
	for (size_t i = 0; i < mask.size(); ++i)
		dst[i] = rgb | (((mask[i] * alpha + 127) / 255) << 24); // the colour everywhere: no dark fringe
}

void KzSetMenuFontSharp(bool sharp)
{
	if (sharp)
		coverage(); // on the caller's thread, once, so the GS thread never draws the letters
	if (g_sharp.exchange(sharp, std::memory_order_relaxed) != sharp)
		g_changes.fetch_add(1, std::memory_order_release); // after the value: a reader of the count sees it
}

bool KzMenuFontSharp() { return g_sharp.load(std::memory_order_relaxed); }
uint32_t KzMenuFontChanges() { return g_changes.load(std::memory_order_acquire); }
bool KzIsFontSheet(uint64_t texHash) { return texHash == kKzFontSheetHash; }
