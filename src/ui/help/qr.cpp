// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/qr.h"

#include <cmath>
#include <exception>

#include "qrcodegen.hpp"

namespace nr {

bool encodeQr(const std::string& text, QrMatrix* out) { return encodeQrAt(text, 1, out); }

bool encodeQrAt(const std::string& text, int ecc, QrMatrix* out) {
    *out = QrMatrix();
    out->text = text;
    using Ecc = qrcodegen::QrCode::Ecc;
    const Ecc level = ecc <= 0 ? Ecc::LOW : (ecc == 1 ? Ecc::MEDIUM : (ecc == 2 ? Ecc::QUARTILE : Ecc::HIGH));
    try {
        const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.c_str(), level);
        const int n = qr.getSize();
        out->dark.assign(size_t(n) * size_t(n), 0);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) out->dark[size_t(y) * size_t(n) + size_t(x)] = qr.getModule(x, y) ? 1 : 0;
        out->size = n;
        out->version = qr.getVersion();
        out->ecc = int(qr.getErrorCorrectionLevel());
        out->mask = qr.getMask();
        return true;
    } catch (const std::exception&) {
        // Too long for any version: no code, and the card says the address in words.
        out->dark.clear();
        out->size = 0;
        return false;
    }
}

Color qrLight() { return rgb(0xE6E3EE); }
Color qrDark() { return rgb(0x0B0B0E); }

float qrSide(const QrMatrix& m, float module) {
    const float px = std::floor(module + 0.5f);
    return float(m.size + 2 * kQrQuiet) * px;
}

void drawQr(Canvas& c, const QrMatrix& m, float x, float y, float module) {
    if (!m.ok()) return;
    // Whole pixels: the canvas is the screen, pixel for pixel, so every edge is sharp.
    const float px = std::floor(module + 0.5f) < 1.f ? 1.f : std::floor(module + 0.5f);
    const float x0 = std::floor(x + 0.5f), y0 = std::floor(y + 0.5f);
    const float side = float(m.size + 2 * kQrQuiet) * px;
    c.fillRect(x0, y0, side, side, qrLight());
    // Each row's runs of dark modules as one segment, a module thick with square-cut ends, all in
    // one opaque stroke: the canvas sends that to the screen as one draw call, where a fill of
    // as many rectangles would cost two or three each. The edges still fall on whole pixels.
    const float ox = x0 + float(kQrQuiet) * px, oy = y0 + float(kQrQuiet) * px;
    c.beginPath();
    for (int row = 0; row < m.size; ++row) {
        const float yc = oy + (float(row) + 0.5f) * px;
        int col = 0;
        while (col < m.size) {
            if (!m.at(col, row)) {
                ++col;
                continue;
            }
            const int start = col;
            while (col < m.size && m.at(col, row)) ++col;
            c.moveTo(ox + float(start) * px, yc);
            c.lineTo(ox + float(col) * px, yc);
        }
    }
    c.stroke(qrDark(), px, Cap::Butt, Join::Miter);
}

}  // namespace nr
