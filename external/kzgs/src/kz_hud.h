// Kessen II's battle HUD, sharper. Our own code; draws from the game's textures at run time, holds no game data.
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>

// The banners, gauge, frames and digits are one 512x128 4-bit sheet; general names are word pieces on other sheets
// (PCSX2 texture hashes). The replacements are 4 times larger.
constexpr uint64_t kKzHudSheetHash = 0x821671af0ccbfc28ull;
constexpr int kKzHudWidth = 512, kKzHudHeight = 128, kKzHudScale = 4;
// The palette the frames upscaler reads (the plain green banner). Every other palette is a tint of the same picture,
// so one upscale serves them all.
constexpr uint64_t kKzHudRefClutHash = 0x825b147cb06299b2ull;

enum KzHudMode : int
{
	kKzHudOriginal = 0,
	kKzHudSharp = 1, // lettering redrawn, frames as the game's
	kKzHudAi = 2,    // lettering redrawn, frames from the upscaler's picture when there is one
};

// Any thread sets these; the GS thread reads them.
void KzSetHudMode(int mode);
int KzHudMode();
uint32_t KzHudChanges(); // how often the picture of the sheets has changed: textures built before must go
bool KzIsHudSheet(uint64_t texHash);

// The reference picture for the upscaler: RGBA8, 512x128. True once, when the GS thread has seen it and nobody has taken it.
bool KzTakeHudSource(uint32_t* rgba);
// The upscaled picture as brightness, 2048x512, and the reference picture it was made from (512x128 RGBA8).
void KzSetHudFrames(const uint8_t* gray, const uint32_t* reference);

// GS thread. idx: the sheet's palette indices, 512x128. pal: its 16 colours (RGBA8, R low). dst: 2048x512.
void kzDrawHudSheet(uint64_t texHash, uint64_t clutHash, const uint8_t* idx, const uint32_t* pal, uint32_t* dst);
