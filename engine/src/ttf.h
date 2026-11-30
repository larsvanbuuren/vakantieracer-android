// Kleine TrueType-lezer + rasterizer voor de menulettertypes (Impact/Arial uit Menu.exe).
// Ondersteunt: cmap formaat 4, loca/glyf (enkelvoudige en samengestelde glyphs), hmtx, kern
// niet. Maakt per pixelgrootte een atlas met Latin-1 (32..255) en anti-aliasing.
#pragma once
#include <cstdint>
#include <map>
#include <vector>

#include "assets.h"

class TtfFont {
public:
    bool load(const Bytes& ttf);
    struct Glyph { int x = 0, y = 0, w = 0, h = 0; float xoff = 0, yoff = 0, advance = 0; };
    struct Atlas {
        Image img;                       // wit met alfa = dekking
        std::map<int, Glyph> glyphs;     // per teken (Latin-1)
        float ascent = 0, lineHeight = 0;
    };
    // px = em-grootte in pixels (Windows: lettergrootte in pt × 96/72)
    Atlas build(float px, int atlasW = 512) const;

private:
    Bytes d_;
    uint32_t cmap_ = 0, loca_ = 0, glyf_ = 0, hmtx_ = 0, head_ = 0, hhea_ = 0;
    int unitsPerEm_ = 2048, numHMetrics_ = 0, locaLong_ = 0, ascender_ = 0, descender_ = 0, lineGap_ = 0;
    int glyphIndex(int codepoint) const;
    struct Pt { float x, y; bool on; };
    void outline(int glyph, std::vector<std::vector<Pt>>& contours, int depth = 0) const;
    int advance(int glyph) const;
};
