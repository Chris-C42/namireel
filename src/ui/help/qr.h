// SPDX-License-Identifier: GPL-3.0-or-later
// QR codes for the help cards (wave 9), made by Project Nayuki's QR Code generator library
// (third_party/qrcodegen, MIT).
//
// Every code is made the library's ordinary way: QrCode::encodeText(text, Ecc::MEDIUM), which picks
// the smallest version that holds the text, raises the error correction where that costs no size,
// and chooses the mask itself. The guide's printed card uses the same library's Python version with
// QrCode.encode_text(text, QrCode.Ecc.MEDIUM), so the two give the same symbol for the same text
// (tests/ui/test_qr.cpp holds the Python version's output for the library's own examples and for
// the guide's addresses).
//
// Drawn as dark modules on a light plate with a quiet zone of four modules all round, at whole
// pixels a module: many phone scanners fail on light-on-dark codes and on soft edges.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/canvas.h"

namespace nr {

struct QrMatrix {
    std::string text;            // what it holds
    int size = 0;                // modules a side, without the quiet zone; 0 when it could not be made
    int version = 0;             // 1..40
    int ecc = 0;                 // 0 low, 1 medium, 2 quartile, 3 high
    int mask = 0;
    std::vector<uint8_t> dark;   // size * size, row by row: 1 dark, 0 light

    bool ok() const { return size > 0; }
    bool at(int x, int y) const {
        return x >= 0 && y >= 0 && x < size && y < size && dark[size_t(y) * size_t(size) + size_t(x)] != 0;
    }
};

// Makes the code for `text` (UTF-8), at medium. False, leaving `out` empty, when it cannot be
// made (too long).
bool encodeQr(const std::string& text, QrMatrix* out);
// The same at another error correction level (0 low .. 3 high), for tests.
bool encodeQrAt(const std::string& text, int ecc, QrMatrix* out);

constexpr int kQrQuiet = 4;   // light modules round the code, as the standard asks

// The side of the drawn plate, quiet zone included, at `module` pixels a module.
float qrSide(const QrMatrix& m, float module);

// Draws the plate and the code with its top-left corner at (x, y), rounded to whole pixels: the
// plate as a fill, the dark modules as one stroke of row runs a module thick.
// The plate is a light tone of its own: none of the four control colours.
void drawQr(Canvas& c, const QrMatrix& m, float x, float y, float module);

// The plate's tone, and the modules'.
Color qrLight();
Color qrDark();

}  // namespace nr
