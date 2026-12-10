// Kessen II's maps, sharper. The game draws a 640x512 window of a map picture as two 8-bit textures; the window can
// be anywhere in the picture, so no texture name fits it. Here the window is found in the picture by its palette
// indices, and the matching part of an upscaled copy is drawn instead. Our own code; reads files the player's own
// PC made from their disc (app/hd_textures.cpp), holds no game data.
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>

constexpr int kKzMapScale = 2;

struct KzMapWindow
{
	int map, x, y;
};

// The folder of *.kzm files; set once, before the GS thread draws. Empty: the maps are the game's own.
void KzSetMapDir(const char* utf8);

// GS thread only. Whether `clut` (256 colours) is a map's palette: cheap, asked before the texture is read.
bool KzIsMapPalette(const uint32_t* clut);
// Whether the w x h texture of indices is a part of a map with that palette.
bool KzFindMapWindow(const uint8_t* idx, int w, int h, const uint32_t* clut, KzMapWindow* out);
// The same part of the upscaled picture, (w * kKzMapScale) x (h * kKzMapScale), with the palette's transparency.
// False if the file cannot be read.
bool KzDrawMapWindow(const KzMapWindow& win, int w, int h, const uint32_t* clut, uint32_t* dst);

// The map's building sprites and place names: 512x128 16-colour sheets, kept as palette blends at 4x (*.kzs in the
// same folder, named by the renderer's hash of the sheet's pixels). GS thread only.
constexpr int kKzSheetWidth = 512, kKzSheetHeight = 128, kKzSheetScale = 4;
bool KzIsSpriteSheet(uint64_t texHash);
// The sheet under `clut` (16 colours), (kKzSheetWidth * kKzSheetScale) x (kKzSheetHeight * kKzSheetScale) RGBA.
bool KzDrawSpriteSheet(uint64_t texHash, const uint32_t* clut, uint32_t* dst);
