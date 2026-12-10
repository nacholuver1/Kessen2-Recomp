// SPDX-License-Identifier: GPL-3.0+
#include "kz_maps.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace
{
	// A *.kzm file: "KZM1", u32 width, u32 height, u32 palette[256], u8 indices[width * height],
	// u32 picture[(width * kKzMapScale) * (height * kKzMapScale)] (RGBA). Only the picture's part in use is read.
	constexpr size_t kHeader = 4 + 2 * 4 + 256 * 4;

	struct Map
	{
		std::filesystem::path file;
		int w = 0, h = 0;
		uint32_t palette[256];
		std::vector<uint8_t> indices;
	};

	constexpr size_t kSheetPixels = size_t(kKzSheetWidth * kKzSheetScale) * (kKzSheetHeight * kKzSheetScale);

	struct Sheet
	{
		uint64_t hash;
		std::vector<uint8_t> blends; // 2 bytes a pixel: two palette indices, then the second one's weight
	};

	std::filesystem::path g_dir; // written before the GS thread starts drawing
	std::vector<Sheet> g_sheets;
	std::vector<Map> g_maps;     // GS thread only, from here on
	bool g_loaded = false;
	KzMapWindow g_last = {-1, 0, 0};
	std::vector<uint32_t> g_picture; // the upscaled picture of one map, the one being drawn
	int g_pictureMap = -1;

	FILE* open_file(const std::filesystem::path& p)
	{
#ifdef _WIN32
		return _wfopen(p.c_str(), L"rb");
#else
		return std::fopen(p.c_str(), "rb");
#endif
	}

	// "KZS1", u32 width, u32 height, the blends. The name is the hash, 16 hex digits.
	void loadSheet(const std::filesystem::path& p)
	{
		const std::string name = p.stem().string();
		Sheet s;
		s.hash = std::strtoull(name.c_str(), nullptr, 16);
		FILE* f = open_file(p);
		if (!f)
			return;
		char magic[4];
		uint32_t size[2];
		s.blends.resize(kSheetPixels * 2);
		if (name.size() == 16 && std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "KZS1", 4) == 0 &&
			std::fread(size, 4, 2, f) == 2 && size[0] == uint32_t(kKzSheetWidth) && size[1] == uint32_t(kKzSheetHeight) &&
			std::fread(s.blends.data(), 1, s.blends.size(), f) == s.blends.size())
			g_sheets.push_back(std::move(s));
		std::fclose(f);
	}

	void load()
	{
		if (g_loaded)
			return;
		g_loaded = true;
		if (g_dir.empty())
			return;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(g_dir, ec), end; !ec && it != end; it.increment(ec))
		{
			if (it->path().extension() == ".kzs")
				loadSheet(it->path());
			if (it->path().extension() != ".kzm")
				continue;
			FILE* f = open_file(it->path());
			if (!f)
				continue;
			Map m;
			char magic[4];
			uint32_t size[2];
			if (std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "KZM1", 4) == 0 && std::fread(size, 4, 2, f) == 2 &&
				size[0] >= 128 && size[0] <= 1024 && size[1] >= 128 && size[1] <= 1024 && std::fread(m.palette, 4, 256, f) == 256)
			{
				m.w = int(size[0]);
				m.h = int(size[1]);
				m.indices.resize(size_t(m.w) * m.h);
				const uint64_t whole = kHeader + m.indices.size() + uint64_t(m.indices.size()) * kKzMapScale * kKzMapScale * 4;
				if (std::fread(m.indices.data(), 1, m.indices.size(), f) == m.indices.size() &&
					std::filesystem::file_size(it->path(), ec) == whole && !ec)
				{
					m.file = it->path();
					g_maps.push_back(std::move(m));
				}
				ec.clear();
			}
			std::fclose(f);
		}
		std::fprintf(stderr, "[maps] %zu sharp maps, %zu sprite sheets\n", g_maps.size(), g_sheets.size());
	}

	bool samePalette(const Map& m, const uint32_t* clut)
	{
		for (int i = 0; i < 256; ++i)
			if ((m.palette[i] ^ clut[i]) & 0x00ffffffu)
				return false;
		return true;
	}

	bool windowAt(const Map& m, const uint8_t* idx, int w, int h, int x, int y)
	{
		if (x < 0 || y < 0 || x + w > m.w || y + h > m.h)
			return false;
		for (int r = 0; r < h; ++r)
			if (std::memcmp(idx + size_t(r) * w, m.indices.data() + size_t(y + r) * m.w + x, w) != 0)
				return false;
		return true;
	}
}

void KzSetMapDir(const char* utf8)
{
	g_dir = utf8 ? std::filesystem::u8path(utf8) : std::filesystem::path();
	g_maps.clear(); // a renderer opened again reads them again
	g_sheets.clear();
	g_loaded = false;
	g_last = {-1, 0, 0};
	g_picture = {};
	g_pictureMap = -1;
}

bool KzIsMapPalette(const uint32_t* clut)
{
	load();
	return std::any_of(g_maps.begin(), g_maps.end(), [&](const Map& m) { return samePalette(m, clut); });
}

bool KzFindMapWindow(const uint8_t* idx, int w, int h, const uint32_t* clut, KzMapWindow* out)
{
	load();
	constexpr int kProbe = 64;
	if (w < kProbe || h < 1)
		return false;
	// The window usually stands still.
	if (g_last.map >= 0 && g_last.map < int(g_maps.size()) && samePalette(g_maps[g_last.map], clut) &&
		windowAt(g_maps[g_last.map], idx, w, h, g_last.x, g_last.y))
	{
		*out = g_last;
		return true;
	}
	// Otherwise look for the run of 64 texels with the most different colours: the least likely to be found twice.
	const uint8_t* probe = nullptr;
	int probeX = 0, probeY = 0, best = 1; // a window of one colour only is left as it is
	for (int y = 0; y < h && best < 32; ++y)
		for (int x = 0; x + kProbe <= w; x += kProbe / 2)
		{
			bool used[256] = {};
			int kinds = 0;
			for (int i = 0; i < kProbe; ++i)
				if (!used[idx[size_t(y) * w + x + i]])
					used[idx[size_t(y) * w + x + i]] = true, ++kinds;
			if (kinds > best)
				best = kinds, probe = idx + size_t(y) * w + x, probeX = x, probeY = y;
		}
	if (!probe)
		return false;
	const std::boyer_moore_horspool_searcher searcher(probe, probe + kProbe);
	for (size_t i = 0; i < g_maps.size(); ++i)
	{
		const Map& m = g_maps[i];
		if (!samePalette(m, clut))
			continue;
		for (auto from = m.indices.begin();;)
		{
			const auto hit = std::search(from, m.indices.end(), searcher);
			if (hit == m.indices.end())
				break;
			const int at = int(hit - m.indices.begin());
			const int x = at % m.w - probeX, y = at / m.w - probeY;
			if (windowAt(m, idx, w, h, x, y))
			{
				*out = g_last = {int(i), x, y};
				return true;
			}
			from = hit + 1;
		}
	}
	return false;
}

bool KzDrawMapWindow(const KzMapWindow& win, int w, int h, const uint32_t* clut, uint32_t* dst)
{
	constexpr int S = kKzMapScale;
	if (win.map < 0 || win.map >= int(g_maps.size()))
		return false;
	const Map& m = g_maps[win.map];
	if (win.x < 0 || win.y < 0 || win.x + w > m.w || win.y + h > m.h)
		return false;
	// Read once and kept while this map is on screen: a scrolling window then costs no file reads.
	if (g_pictureMap != win.map)
	{
		g_pictureMap = -1;
		FILE* f = open_file(m.file);
		if (!f)
			return false;
		g_picture.resize(m.indices.size() * S * S);
		const bool read = std::fseek(f, long(kHeader + m.indices.size()), SEEK_SET) == 0 &&
			std::fread(g_picture.data(), 4, g_picture.size(), f) == g_picture.size();
		std::fclose(f);
		if (!read)
			return false;
		g_pictureMap = win.map;
	}
	for (int y = 0; y < h * S; ++y)
	{
		const uint32_t* from = g_picture.data() + size_t(win.y * S + y) * (m.w * S) + win.x * S;
		const uint8_t* src = m.indices.data() + size_t(win.y + y / S) * m.w + win.x;
		uint32_t* row = dst + size_t(y) * (w * S);
		for (int x = 0; x < w * S; ++x)
			row[x] = (from[x] & 0x00ffffffu) | (clut[src[x / S]] & 0xff000000u);
	}
	return true;
}

bool KzIsSpriteSheet(uint64_t texHash)
{
	load();
	return std::any_of(g_sheets.begin(), g_sheets.end(), [&](const Sheet& s) { return s.hash == texHash; });
}

bool KzDrawSpriteSheet(uint64_t texHash, const uint32_t* clut, uint32_t* dst)
{
	load();
	const auto s = std::find_if(g_sheets.begin(), g_sheets.end(), [&](const Sheet& v) { return v.hash == texHash; });
	if (s == g_sheets.end())
		return false;
	// A pixel is two bytes (the pair, then the weight): each value that can occur is blended once, not each pixel.
	static std::vector<uint32_t> blend(65536); // GS thread only
	for (uint32_t v = 0; v < 65536; ++v)
	{
		const uint32_t a = clut[v & 15], b = clut[(v >> 4) & 15], weight = v >> 8;
		// A see-through colour has no colour to mix in: the edge falls halfway.
		if ((a >> 24) == 0 || (b >> 24) == 0)
		{
			blend[v] = weight < 128 ? a : b;
			continue;
		}
		uint32_t out = 0;
		for (int c = 0; c < 32; c += 8)
			out |= ((((a >> c) & 255) * (255 - weight) + ((b >> c) & 255) * weight + 127) / 255) << c;
		blend[v] = out;
	}
	for (size_t i = 0; i < kSheetPixels; ++i)
		dst[i] = blend[s->blends[i * 2] | (uint32_t(s->blends[i * 2 + 1]) << 8)];
	return true;
}
