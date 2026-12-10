// Redrawn controller button icons for Kessen II's icon sheet. Our own shapes and lettering; no game art.
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>

// The game keeps every button picture on one 512x128 paletted sheet (PCSX2 texture hash below), together with some
// banner art and a dial, and draws it with several palettes. The replacement is 4 times larger: the sheet's own pixels
// (each repeated) everywhere, except the icon rectangles, which are drawn anew in the colours the current palette gives them.
constexpr uint64_t kKzIconSheetHash = 0x202ae47d70f6f833ull;
constexpr int kKzIconSheetWidth = 512, kKzIconSheetHeight = 128, kKzIconScale = 4;

enum KzButtonIcons : int
{
	kKzIconsOriginal = 0,
	kKzIconsPlayStation = 1,
	kKzIconsXbox = 2,
};

// src: the decoded sheet (RGBA8, R in the low byte), 512x128, `srcPitch` pixels per row.
// dst: 2048x512 pixels. style: kKzIconsPlayStation or kKzIconsXbox.
void kzDrawButtonSheet(const uint32_t* src, int srcPitch, uint32_t* dst, int style);

// The style in use (any thread sets it; the GS thread reads it), and the sheet's identity for the renderer.
void KzSetButtonIconStyle(int style);
int KzButtonIconStyle();
uint32_t KzButtonIconChanges(); // how often it has changed: textures built before a change must go
bool KzIsButtonSheet(uint64_t texHash);
