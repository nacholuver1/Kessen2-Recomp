// Kessen II's menu font, redrawn smooth. Our own strokes; no game data.
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>

// The dialog and prompt font: one 512x128 4-bit sheet of 14x28 cells (PCSX2 texture hash below), white with soft edges.
// The replacement is 4 times larger; the game keeps its own letter widths, so each letter stays inside its old box.
constexpr uint64_t kKzFontSheetHash = 0xcc6c57c3b4be67b3ull;
constexpr int kKzFontSheetWidth = 512, kKzFontSheetHeight = 128, kKzFontScale = 4;

// src: the decoded sheet (RGBA8, R in the low byte), 512x128, `srcPitch` pixels per row. dst: 2048x512 pixels.
// The letters take the colour and the strength of the sheet's strongest texel.
void kzDrawFontSheet(const uint32_t* src, int srcPitch, uint32_t* dst);

// On or off (any thread sets it; the GS thread reads it), and the sheet's identity for the renderer.
void KzSetMenuFontSharp(bool sharp);
bool KzMenuFontSharp();
uint32_t KzMenuFontChanges(); // how often it has changed: textures built before a change must go
bool KzIsFontSheet(uint64_t texHash);
