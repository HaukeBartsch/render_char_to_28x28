// Text layout for renderText: lines of text and multi-line text blocks drawn into a DICOM pixel buffer.
//
// Everything that is placed on an image is described by the "placement" entries of the configuration file:
//
//   "kind": "lines" (default)  one or more lines at an anchor (the corners, the edge midpoints, "somewhere")
//     x, y            anchor as a fraction of the image size; negative values count from the right/bottom edge
//     align           "left" (default), "right", "center" or "auto" (right if x < 0), or a list to pick from
//     how-many        number of lines [min, max)
//     repeat-spacing  line advance = line height of the font * (1 + 0.5 * repeat-spacing)
//     lengths         number of characters of random text [min, max)
//     types           text types (see "types" below) to draw instead of random characters
//     transforms      list to pick from: "none", "rot90", "rot180", "rot270", "mirror" (default ["none"])
//     tilt            probability that a line is rotated by a small angle after the transform (default 0), angle in
//                     degrees from "tilt-angle" [min, max] (default [3, 30]) with a random sign; the ground truth box
//                     is the axis-aligned box of the rotated text, its "angle" field the angle (0: not tilted)
//     antialias       probability that the text is anti-aliased (default 1)
//     letter-spacing  extra space between characters as a fraction of the font size (em) [min, max]: negative values
//                     give tight, positive values wide text, e.g. [-0.1, 0.4] (default: --letter_spacing, else 0)
//     probability     probability that the placement is used at all (default 1)
//     colors          names of the color sets to choose from (default: all)
//     outline         probability that a line gets an outline (text in a contrasting border, like annotations on
//                     radiographs); "outline-width" [min, max] pixels (default [1, 2])
//     shadow          probability of a drop shadow (offset copy in a contrasting level, 1-3 pixels)
//     scatter         true: every line gets its own random position (x, y), alignment and transform, anywhere in
//                     the given ranges, and does not overlap text drawn before (default false: stacked lines)
//
//   "kind": "block"   rectangles filled with multi-line text: report pages, web pages and the panels of analysis
//                     software that were stored as screen captures, measurement boxes on images
//     x, y            top-left corner (negative: right/bottom edge of the block from the right/bottom image edge)
//     width, height   block size as a fraction of the image size
//     how-many        number of blocks [min, max)
//     layouts         list to pick from: "paragraph", "table", "list", "labels"
//     line-spacing    line advance as a multiple of the line height (default [1.0, 1.5])
//     padding         space inside the block as a multiple of the line height (default [0.3, 1.2])
//     sizes           font sizes for the block (default: the sizes of the font)
//     types           text types of paragraphs and lists; key-types / value-types for tables and labels
//     columns         number of table columns [min, max] (default [2, 4])
//     heading         probability of a heading in a larger font (heading-types, heading-scale)
//     border, rules   probability of a frame around the block, of lines between table rows
//     letter-spacing  as for lines, one value for the whole block
//
// "types" (logic.types) generate realistic text:
//     {"name": "Date", "generator": "[0-3][0-9]\\.[01][0-9]\\.(19|20)[0-9][0-9]"}   pattern (or a list of patterns)
//     {"name": "Unit", "choices": ["mm", "cm", "HU"]}                             fixed strings
//     {"name": "Report", "corpus": "/path/text.txt", "words": [5, 40]}              word sequences from a text file
//   Patterns: [a-z0-9] character classes, (a|b) alternatives, ? * + {n} {n,m} repetitions, <Type> another type,
//   \x a literal character.
//
// Ground truth: every drawn text segment (a line, a table cell) gives one bounding box of the pixels that changed.
// A background (block or line background) is only drawn where it does not cover text drawn before, so every box
// stays visible. Backgrounds, frames and rules are drawn into both images of the pair (without_text, with_text), the
// text only into with_text, so the pair differs only in the text.
//
// logic.size_rules: [{"max_side": 200, "sizes": [4, 5, 6]}, {"min_side": 1500, "sizes": [...]}, ...]: for images
// whose longer side is at most max_side and at least min_side (first matching rule), every font size is taken from
// this list instead (small images carry small text, large radiographs large text).
//
// logic.min_contrast (default 0): if the pen differs from the mean background under the text by less than this
// (fraction of the image range), the pen is moved to the other side of the background (no invisible text).
//
// Random numbers come from std::rand(), so the output is reproducible with --random_seed.
#pragma once

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <climits>
#include <cmath>
#include <codecvt>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "json.hpp"

namespace scene
{
using json = nlohmann::json;

// ---------- random helpers (std::rand, seeded by the caller) ----------
inline double urand() { return std::rand() / (RAND_MAX + 1.0); }
inline int irand(int n) { return n <= 1 ? 0 : std::rand() % n; }
// a [min, max] range from the config, or a single number
inline double urange(const json &j, const char *key, double def_lo, double def_hi)
{
  double lo = def_lo, hi = def_hi;
  if (j.contains(key))
  {
    const json &r = j[key];
    if (r.is_number())
      lo = hi = r.get<double>();
    else if (r.is_array() && r.size() >= 2)
      lo = r[0].get<double>(), hi = r[1].get<double>();
  }
  return lo + urand() * (hi - lo);
}
// integer in [min, max) like the original "how-many" and "lengths" (max is exclusive, min if max <= min)
inline int irange_excl(const json &j, const char *key, int def_lo, int def_hi)
{
  int lo = def_lo, hi = def_hi;
  if (j.contains(key) && j[key].is_array() && j[key].size() >= 2)
    lo = (int)j[key][0].get<double>(), hi = (int)j[key][1].get<double>();
  return hi > lo ? lo + irand(hi - lo) : lo;
}
inline int irange_incl(const json &j, const char *key, int def_lo, int def_hi)
{
  int lo = def_lo, hi = def_hi;
  if (j.contains(key) && j[key].is_array() && j[key].size() >= 2)
    lo = (int)j[key][0].get<double>(), hi = (int)j[key][1].get<double>();
  return hi > lo ? lo + irand(hi - lo + 1) : lo;
}
inline std::string pickString(const json &j, const char *key, const std::string &def)
{
  if (!j.contains(key))
    return def;
  const json &v = j[key];
  if (v.is_string())
    return v.get<std::string>();
  if (v.is_array() && !v.empty())
    return v[irand((int)v.size())].get<std::string>();
  return def;
}

inline std::u32string toU32(const std::string &s)
{
  std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> conv;
  try
  {
    return conv.from_bytes(s);
  }
  catch (...)
  {
    return std::u32string(s.begin(), s.end());
  }
}
inline std::string toUtf8(const std::u32string &s)
{
  std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> conv;
  return conv.to_bytes(s);
}

// ---------- pixel buffer ----------
// The DICOM pixel data of one frame; values are clamped to [lo, hi] (the range of the image before text is added).
struct Canvas
{
  enum Type
  {
    U8,
    I16,
    U16
  } type;
  void *data;
  int W, H;
  double lo, hi;
  double get(int i) const
  {
    switch (type)
    {
    case U8:
      return ((const uint8_t *)data)[i];
    case I16:
      return ((const int16_t *)data)[i];
    default:
      return ((const uint16_t *)data)[i];
    }
  }
  // returns true if the stored value changed
  bool set(int i, double v)
  {
    v = std::max(lo, std::min(hi, v));
    long r = std::lround(v);
    switch (type)
    {
    case U8:
    {
      uint8_t &p = ((uint8_t *)data)[i];
      uint8_t n = (uint8_t)std::max(0L, std::min(255L, r));
      bool c = p != n;
      p = n;
      return c;
    }
    case I16:
    {
      int16_t &p = ((int16_t *)data)[i];
      int16_t n = (int16_t)std::max(-32768L, std::min(32767L, r));
      bool c = p != n;
      p = n;
      return c;
    }
    default:
    {
      uint16_t &p = ((uint16_t *)data)[i];
      uint16_t n = (uint16_t)std::max(0L, std::min(65535L, r));
      bool c = p != n;
      p = n;
      return c;
    }
    }
  }
  double level(double f) const { return lo + f * (hi - lo); } // 0 = black, 1 = white
};

struct Rect
{
  int x1 = INT_MAX, y1 = INT_MAX, x2 = INT_MIN, y2 = INT_MIN; // inclusive
  bool empty() const { return x2 < x1 || y2 < y1; }
  void add(int x, int y)
  {
    x1 = std::min(x1, x), y1 = std::min(y1, y), x2 = std::max(x2, x), y2 = std::max(y2, y);
  }
  bool intersects(const Rect &o, int margin = 0) const
  {
    return !(empty() || o.empty() || o.x2 + margin < x1 || x2 + margin < o.x1 || o.y2 + margin < y1 ||
             y2 + margin < o.y1);
  }
};

// ---------- glyph rendering ----------
struct Bitmap
{
  int w = 0, h = 0;
  std::vector<uint8_t> a; // coverage 0..255
  uint8_t at(int x, int y) const { return a[(size_t)y * w + x]; }
};

inline Bitmap transformBitmap(const Bitmap &b, const std::string &t)
{
  if (t == "none" || t.empty())
    return b;
  Bitmap o;
  bool swap = (t == "rot90" || t == "rot270");
  o.w = swap ? b.h : b.w;
  o.h = swap ? b.w : b.h;
  o.a.assign((size_t)o.w * o.h, 0);
  for (int y = 0; y < b.h; y++)
    for (int x = 0; x < b.w; x++)
    {
      int nx = x, ny = y;
      if (t == "rot90") // clockwise: text reads from top to bottom
        nx = b.h - 1 - y, ny = x;
      else if (t == "rot270") // counter-clockwise: text reads from bottom to top
        nx = y, ny = b.w - 1 - x;
      else if (t == "rot180")
        nx = b.w - 1 - x, ny = b.h - 1 - y;
      else if (t == "mirror")
        nx = b.w - 1 - x;
      o.a[(size_t)ny * o.w + nx] = b.at(x, y);
    }
  return o;
}

// rotation by an arbitrary angle (degrees, positive: counter-clockwise on the screen) around the bitmap center, into
// a bitmap large enough for the rotated text; bilinear for anti-aliased text, nearest neighbor for binary text (stays
// binary)
inline Bitmap rotateBitmap(const Bitmap &b, double deg, bool antialias)
{
  if (std::fabs(deg) < 1e-6 || b.w == 0 || b.h == 0)
    return b;
  const double a = deg * 3.14159265358979323846 / 180.0, ca = std::cos(a), sa = std::sin(a);
  Bitmap o;
  o.w = (int)std::ceil(std::fabs(b.w * ca) + std::fabs(b.h * sa)) + 2;
  o.h = (int)std::ceil(std::fabs(b.w * sa) + std::fabs(b.h * ca)) + 2;
  o.a.assign((size_t)o.w * o.h, 0);
  const double cx = b.w / 2.0, cy = b.h / 2.0, ox = o.w / 2.0, oy = o.h / 2.0;
  auto px = [&](int x, int y) -> double { return (x < 0 || y < 0 || x >= b.w || y >= b.h) ? 0.0 : b.at(x, y); };
  for (int y = 0; y < o.h; y++)
    for (int x = 0; x < o.w; x++)
    {
      // inverse rotation of the pixel center (y points down)
      double dx = x + 0.5 - ox, dy = y + 0.5 - oy;
      double sx = ca * dx - sa * dy + cx - 0.5, sy = sa * dx + ca * dy + cy - 0.5;
      double v;
      if (antialias)
      {
        int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy);
        double fx = sx - x0, fy = sy - y0;
        v = (1 - fx) * (1 - fy) * px(x0, y0) + fx * (1 - fy) * px(x0 + 1, y0) + (1 - fx) * fy * px(x0, y0 + 1) +
            fx * fy * px(x0 + 1, y0 + 1);
      }
      else
        v = px((int)std::lround(sx), (int)std::lround(sy));
      o.a[(size_t)y * o.w + x] = (uint8_t)std::min(255.0, std::max(0.0, std::round(v)));
    }
  // crop to the ink
  int x1 = o.w, y1 = o.h, x2 = -1, y2 = -1;
  for (int y = 0; y < o.h; y++)
    for (int x = 0; x < o.w; x++)
      if (o.at(x, y))
        x1 = std::min(x1, x), y1 = std::min(y1, y), x2 = std::max(x2, x), y2 = std::max(y2, y);
  if (x2 < 0)
    return o;
  Bitmap c;
  c.w = x2 - x1 + 1, c.h = y2 - y1 + 1;
  c.a.assign((size_t)c.w * c.h, 0);
  for (int y = 0; y < c.h; y++)
    for (int x = 0; x < c.w; x++)
      c.a[(size_t)y * c.w + x] = o.at(x + x1, y + y1);
  return c;
}

class Fonts
{
public:
  Fonts()
  {
    if (FT_Init_FreeType(&lib) != 0)
    {
      fprintf(stderr, "Error: could not initialize freetype.\n");
      exit(-1);
    }
  }
  ~Fonts()
  {
    for (auto &f : faces)
      FT_Done_Face(f.second);
    FT_Done_FreeType(lib);
  }
  FT_Face get(const std::string &path, int index)
  {
    std::string key = path + "#" + std::to_string(index);
    auto it = faces.find(key);
    if (it != faces.end())
      return it->second;
    FT_Face f = nullptr;
    if (FT_New_Face(lib, path.c_str(), index, &f) != 0)
      f = nullptr;
    faces[key] = f;
    return f;
  }
  // Set the size: points at 96 dpi like earlier versions (size 12 -> 16 pixels per em). Fonts with fixed
  // sizes only (bitmap fonts) use the strike closest to that pixel size.
  static bool setSize(FT_Face face, double size_pt)
  {
    if (FT_IS_SCALABLE(face))
      return FT_Set_Char_Size(face, (FT_F26Dot6)std::lround(size_pt * 64), 0, 96, 96) == 0;
    if (face->num_fixed_sizes <= 0)
      return false;
    double want = size_pt * 96.0 / 72.0;
    int best = 0;
    for (int i = 1; i < face->num_fixed_sizes; i++)
      if (std::fabs(face->available_sizes[i].height - want) < std::fabs(face->available_sizes[best].height - want))
        best = i;
    return FT_Select_Size(face, best) == 0;
  }

  // pixel height of a bitmap font at size_pt (nearest strike), 0 for scalable fonts
  static double strikeHeight(FT_Face face, double size_pt)
  {
    if (!face || FT_IS_SCALABLE(face) || face->num_fixed_sizes <= 0)
      return 0;
    double want = size_pt * 96.0 / 72.0;
    int best = 0;
    for (int i = 1; i < face->num_fixed_sizes; i++)
      if (std::fabs(face->available_sizes[i].height - want) < std::fabs(face->available_sizes[best].height - want))
        best = i;
    return face->available_sizes[best].height;
  }

private:
  FT_Library lib;
  std::map<std::string, FT_Face> faces;
};

// Render one line horizontally. The bitmap spans the ascender to the descender of the font (plus ink outside of
// it), so lines of the same font share a baseline. Characters the font does not have are replaced by similar ASCII
// characters; "drawn" is the text as drawn. letter_spacing is extra space between characters as a fraction of the
// em (negative: tighter); every character still advances by at least one pixel.
inline long letterSpacing26_6(FT_Face face, double letter_spacing)
{
  return std::lround(letter_spacing * face->size->metrics.x_ppem * 64.0);
}

inline bool renderLine(FT_Face face, double size_pt, const std::u32string &text, bool antialias, Bitmap &out,
                       std::u32string &drawn, int *line_height = nullptr, double letter_spacing = 0.0)
{
  if (!face || !Fonts::setSize(face, size_pt))
    return false;
  struct G
  {
    int x, y, w, h;
    std::vector<uint8_t> px;
  };
  std::vector<G> glyphs;
  long pen = 0; // 26.6
  FT_UInt prev = 0;
  bool kern = FT_HAS_KERNING(face);
  long extra = letterSpacing26_6(face, letter_spacing), last_advance = 0;
  drawn.clear();
  static const char32_t fallback[] = U"aeioux";
  for (char32_t c : text)
  {
    FT_UInt gi = FT_Get_Char_Index(face, c);
    if (gi == 0 && c != U' ')
    {
      // æøåäöü and other characters missing in a font: draw a similar ASCII letter
      c = fallback[irand(6)];
      gi = FT_Get_Char_Index(face, c);
      if (gi == 0)
        continue;
    }
    if (!drawn.empty() && extra != 0)
      pen += std::max(extra, 64 - last_advance); // between characters only, never backwards
    drawn.push_back(c);
    if (kern && prev && gi)
    {
      FT_Vector d;
      FT_Get_Kerning(face, prev, gi, FT_KERNING_DEFAULT, &d);
      pen += d.x;
    }
    prev = gi;
    last_advance = 0;
    FT_Int32 flags = FT_LOAD_RENDER | (antialias ? FT_LOAD_TARGET_NORMAL : (FT_LOAD_TARGET_MONO | FT_LOAD_MONOCHROME));
    if (FT_Load_Glyph(face, gi, flags) != 0)
      continue;
    FT_GlyphSlot s = face->glyph;
    const FT_Bitmap &b = s->bitmap;
    G g;
    g.x = (int)(pen >> 6) + s->bitmap_left;
    g.y = -s->bitmap_top; // relative to the baseline, y down
    g.w = (int)b.width;
    g.h = (int)b.rows;
    g.px.assign((size_t)g.w * g.h, 0);
    for (int y = 0; y < g.h; y++)
      for (int x = 0; x < g.w; x++)
      {
        const unsigned char *row = b.buffer + (long)y * b.pitch;
        uint8_t v = 0;
        if (b.pixel_mode == FT_PIXEL_MODE_MONO)
          v = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
        else if (b.pixel_mode == FT_PIXEL_MODE_GRAY)
          v = row[x];
        g.px[(size_t)y * g.w + x] = v;
      }
    if (g.w > 0 && g.h > 0)
      glyphs.push_back(std::move(g));
    pen += s->advance.x;
    last_advance = s->advance.x;
  }
  if (glyphs.empty())
    return false;
  int asc = (int)(face->size->metrics.ascender >> 6), desc = (int)(-face->size->metrics.descender >> 6);
  if (line_height)
    *line_height = std::max(1, (int)(face->size->metrics.height >> 6));
  int x1 = 0, y1 = -asc, x2 = (int)(pen >> 6), y2 = desc;
  for (auto &g : glyphs)
    x1 = std::min(x1, g.x), y1 = std::min(y1, g.y), x2 = std::max(x2, g.x + g.w), y2 = std::max(y2, g.y + g.h);
  out.w = x2 - x1;
  out.h = y2 - y1;
  if (out.w <= 0 || out.h <= 0)
    return false;
  out.a.assign((size_t)out.w * out.h, 0);
  for (auto &g : glyphs)
    for (int y = 0; y < g.h; y++)
      for (int x = 0; x < g.w; x++)
      {
        uint8_t &d = out.a[(size_t)(g.y + y - y1) * out.w + (g.x + x - x1)];
        d = std::max(d, g.px[(size_t)y * g.w + x]);
      }
  return true;
}

// width of a text in pixels (advances and letter spacing only)
inline int measure(FT_Face face, double size_pt, const std::u32string &text, double letter_spacing = 0.0)
{
  if (!face || !Fonts::setSize(face, size_pt))
    return 0;
  long pen = 0, extra = letterSpacing26_6(face, letter_spacing), last_advance = 0;
  bool first = true;
  for (char32_t c : text)
  {
    FT_UInt gi = FT_Get_Char_Index(face, c);
    if (gi == 0)
      gi = FT_Get_Char_Index(face, U'e');
    if (!first && extra != 0)
      pen += std::max(extra, 64 - last_advance);
    first = false;
    last_advance = 0;
    if (FT_Load_Glyph(face, gi, FT_LOAD_DEFAULT) == 0)
      pen += last_advance = face->glyph->advance.x;
  }
  return (int)(pen >> 6);
}

// ---------- drawing ----------
// Draw a bitmap at (x0, y0) with a pen level (0..1 of the image range) and opacity. Returns the box of the pixels
// that changed (empty if nothing changed, e.g. outside of the image).
// The bitmap grown by r pixels in every direction (maximum filter), r pixels larger on each side: the outline of text.
inline Bitmap dilateBitmap(const Bitmap &b, int r)
{
  Bitmap o;
  o.w = b.w + 2 * r, o.h = b.h + 2 * r;
  o.a.assign((size_t)o.w * o.h, 0);
  for (int y = 0; y < b.h; y++)
    for (int x = 0; x < b.w; x++)
    {
      uint8_t v = b.at(x, y);
      if (!v)
        continue;
      for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
        {
          if (dx * dx + dy * dy > r * r + r)
            continue;
          uint8_t &t = o.a[(size_t)(y + r + dy) * o.w + (x + r + dx)];
          t = std::max(t, v);
        }
    }
  return o;
}

inline Rect drawBitmap(Canvas &c, const Bitmap &b, int x0, int y0, double level, double opacity)
{
  Rect r;
  double pen = c.level(level);
  for (int y = 0; y < b.h; y++)
  {
    int iy = y0 + y;
    if (iy < 0 || iy >= c.H)
      continue;
    for (int x = 0; x < b.w; x++)
    {
      int ix = x0 + x;
      if (ix < 0 || ix >= c.W)
        continue;
      uint8_t a = b.at(x, y);
      if (a == 0)
        continue;
      double al = a / 255.0 * opacity;
      size_t i = (size_t)iy * c.W + ix;
      if (c.set(i, c.get(i) * (1.0 - al) + pen * al))
        r.add(ix, iy);
    }
  }
  return r;
}

inline void fillRect(Canvas &c, Rect r, double level, double opacity)
{
  double v = c.level(level);
  for (int y = std::max(0, r.y1); y <= std::min(c.H - 1, r.y2); y++)
    for (int x = std::max(0, r.x1); x <= std::min(c.W - 1, r.x2); x++)
    {
      size_t i = (size_t)y * c.W + x;
      c.set(i, c.get(i) * (1.0 - opacity) + v * opacity);
    }
}

inline void strokeRect(Canvas &c, Rect r, double level)
{
  fillRect(c, {r.x1, r.y1, r.x2, r.y1}, level, 1.0);
  fillRect(c, {r.x1, r.y2, r.x2, r.y2}, level, 1.0);
  fillRect(c, {r.x1, r.y1, r.x1, r.y2}, level, 1.0);
  fillRect(c, {r.x2, r.y1, r.x2, r.y2}, level, 1.0);
}

// ---------- text generation ----------
class TextSource
{
public:
  void load(const json &types)
  {
    if (!types.is_array())
      return;
    for (const json &t : types)
      if (t.contains("name"))
        defs[t["name"].get<std::string>()] = t;
  }
  bool has(const std::string &name) const { return defs.count(name) > 0; }

  std::u32string generate(const std::string &name, int depth = 0)
  {
    auto it = defs.find(name);
    if (it == defs.end() || depth > 8)
      return U"";
    const json &d = it->second;
    if (d.contains("choices") && d["choices"].is_array() && !d["choices"].empty())
      return toU32(d["choices"][irand((int)d["choices"].size())].get<std::string>());
    if (d.contains("corpus"))
      return corpusWords(d["corpus"].get<std::string>(), irange_incl(d, "words", 3, 12));
    if (d.contains("generator"))
    {
      std::string p = pickString(d, "generator", "");
      std::u32string pat = toU32(p);
      size_t pos = 0;
      std::u32string out;
      genAlt(pat, pos, out, depth, true);
      return out;
    }
    return U"";
  }

  // a random type from a list of names; returns false if none of them is defined
  bool generateFrom(const json &names, std::u32string &out)
  {
    std::vector<std::string> ok;
    if (names.is_array())
      for (const json &n : names)
        if (n.is_string() && has(n.get<std::string>()))
          ok.push_back(n.get<std::string>());
    if (ok.empty())
      return false;
    for (int tries = 0; tries < 5; tries++)
    {
      out = generate(ok[irand((int)ok.size())]);
      if (!out.empty())
        return true;
    }
    return !out.empty();
  }

private:
  std::map<std::string, json> defs;
  struct Corpus
  {
    std::vector<std::string> words;
    std::map<std::string, std::vector<int>> next; // word -> indices of the following words
  };
  std::map<std::string, std::unique_ptr<Corpus>> corpora;

  Corpus *corpus(const std::string &path)
  {
    auto it = corpora.find(path);
    if (it != corpora.end())
      return it->second.get();
    auto c = std::make_unique<Corpus>();
    std::ifstream in(path);
    if (!in)
      fprintf(stderr, "Warning: corpus \"%s\" not found.\n", path.c_str());
    std::string w;
    while (in >> w)
      c->words.push_back(w);
    for (size_t i = 0; i + 1 < c->words.size(); i++)
      c->next[c->words[i]].push_back((int)i + 1);
    Corpus *p = c.get();
    corpora[path] = std::move(c);
    return p;
  }
  // a word sequence that follows the word pairs of the text (a first-order Markov chain)
  std::u32string corpusWords(const std::string &path, int n)
  {
    Corpus *c = corpus(path);
    if (!c || c->words.empty())
      return U"";
    std::string out;
    int i = irand((int)c->words.size());
    for (int k = 0; k < n; k++)
    {
      if (k)
        out += " ";
      out += c->words[i];
      auto it = c->next.find(c->words[i]);
      if (it == c->next.end() || it->second.empty() || urand() < 0.05)
        i = irand((int)c->words.size());
      else
        i = it->second[irand((int)it->second.size())];
    }
    return toU32(out);
  }

  // pattern := alt ; alt := seq ('|' seq)* ; seq := (atom quantifier?)*
  // Generation while parsing: every alternative is parsed, only the chosen one is emitted.
  void genAlt(const std::u32string &p, size_t &pos, std::u32string &out, int depth, bool emit)
  {
    // count the alternatives at this level first
    std::vector<size_t> starts{pos};
    {
      size_t q = pos;
      int level = 0;
      while (q < p.size())
      {
        char32_t c = p[q];
        if (c == U'\\')
        {
          q += 2;
          continue;
        }
        if (c == U'[')
        {
          while (q < p.size() && p[q] != U']')
            q += (p[q] == U'\\') ? 2 : 1;
          q++;
          continue;
        }
        if (c == U'(')
          level++;
        else if (c == U')')
        {
          if (level == 0)
            break;
          level--;
        }
        else if (c == U'|' && level == 0)
          starts.push_back(q + 1);
        q++;
      }
    }
    int choice = irand((int)starts.size());
    for (size_t k = 0; k < starts.size(); k++)
    {
      pos = starts[k];
      genSeq(p, pos, out, depth, emit && (int)k == choice);
    }
  }

  void genSeq(const std::u32string &p, size_t &pos, std::u32string &out, int depth, bool emit)
  {
    while (pos < p.size() && p[pos] != U'|' && p[pos] != U')')
    {
      size_t atom_start = pos;
      // find the end of the atom
      size_t atom_end = pos;
      char32_t c = p[pos];
      if (c == U'\\')
        atom_end = pos + 2;
      else if (c == U'[')
      {
        size_t q = pos + 1;
        while (q < p.size() && p[q] != U']')
          q += (p[q] == U'\\') ? 2 : 1;
        atom_end = q + 1;
      }
      else if (c == U'(')
      {
        int level = 0;
        size_t q = pos;
        for (; q < p.size(); q++)
        {
          if (p[q] == U'\\')
          {
            q++;
            continue;
          }
          if (p[q] == U'(')
            level++;
          else if (p[q] == U')' && --level == 0)
            break;
        }
        atom_end = q + 1;
      }
      else if (c == U'<')
      {
        size_t q = p.find(U'>', pos);
        atom_end = (q == std::u32string::npos) ? pos + 1 : q + 1;
      }
      else
        atom_end = pos + 1;
      atom_end = std::min(atom_end, p.size());
      // quantifier
      int qmin = 1, qmax = 1;
      size_t q = atom_end;
      if (q < p.size())
      {
        if (p[q] == U'?')
          qmin = 0, qmax = 1, q++;
        else if (p[q] == U'*')
          qmin = 0, qmax = 6, q++;
        else if (p[q] == U'+')
          qmin = 1, qmax = 8, q++;
        else if (p[q] == U'{')
        {
          size_t e = p.find(U'}', q);
          if (e != std::u32string::npos)
          {
            std::string inner = toUtf8(p.substr(q + 1, e - q - 1));
            size_t comma = inner.find(',');
            try
            {
              if (comma == std::string::npos)
                qmin = qmax = std::stoi(inner);
              else
                qmin = std::stoi(inner.substr(0, comma)), qmax = std::stoi(inner.substr(comma + 1));
            }
            catch (...)
            {
            }
            q = e + 1;
          }
        }
      }
      int reps = emit ? qmin + irand(qmax - qmin + 1) : 1;
      for (int r = 0; r < std::max(reps, 1); r++)
        genAtom(p, atom_start, atom_end, out, depth, emit && r < reps);
      pos = q;
    }
  }

  void genAtom(const std::u32string &p, size_t a, size_t e, std::u32string &out, int depth, bool emit)
  {
    char32_t c = p[a];
    if (c == U'\\')
    {
      if (emit && a + 1 < p.size())
        out.push_back(p[a + 1]);
    }
    else if (c == U'[')
    {
      std::u32string set;
      for (size_t i = a + 1; i + 1 < e; i++)
      {
        char32_t ch = p[i];
        if (ch == U'\\' && i + 2 < e)
          ch = p[++i];
        else if (i + 2 < e - 1 && p[i + 1] == U'-' && p[i + 2] != U']')
        {
          for (char32_t k = ch; k <= p[i + 2]; k++)
            set.push_back(k);
          i += 2;
          continue;
        }
        set.push_back(ch);
      }
      if (emit && !set.empty())
        out.push_back(set[irand((int)set.size())]);
    }
    else if (c == U'(')
    {
      size_t pos = a + 1;
      std::u32string tmp;
      genAlt(p, pos, tmp, depth, emit);
      if (emit)
        out += tmp;
    }
    else if (c == U'<' && p[e - 1] == U'>')
    {
      if (emit)
        out += generate(toUtf8(p.substr(a + 1, e - a - 2)), depth + 1);
    }
    else if (emit)
      out.push_back(c);
  }
};

// ---------- fonts and colors of the configuration ----------
struct FontChoice
{
  std::string path;
  int face = 0;
  double size = 12; // points at 96 dpi
  bool bold = false;
  double letter_spacing = 0; // extra space between characters, fraction of the em
};

struct FontSpec
{
  std::string path;
  std::vector<int> sizes, faces;
  bool bold = false;
};

struct ColorSet
{
  std::string name;
  double bg_size[4] = {0, 0, 0, 0}; // x min/max, y min/max extra pixels around a line
  double bg_level = 0, bg_opacity = 0;
  double pen_level = 1, vary = 0;
};

inline double luminance(const json &c)
{
  if (!c.is_array() || c.size() < 3)
    return 1.0;
  return (0.299 * c[0].get<double>() + 0.587 * c[1].get<double>() + 0.114 * c[2].get<double>()) / 255.0;
}

// ---------- the scene ----------
class Scene
{
public:
  Scene(const json &config, const std::vector<std::string> &font_paths, const std::vector<std::vector<int>> &font_sizes,
        const std::vector<std::vector<int>> &face_indexes, bool verbose)
      : verbose(verbose)
  {
    const json &logic = config.contains("logic") ? config["logic"] : json::object();
    font_selection = logic.value("font_selection", std::string("image"));
    min_contrast = logic.value("min_contrast", 0.0);
    if (logic.contains("size_rules") && logic["size_rules"].is_array())
      for (const json &r : logic["size_rules"])
        if ((r.contains("max_side") || r.contains("min_side")) && r.contains("sizes") && r["sizes"].is_array() &&
            !r["sizes"].empty())
          size_rules.push_back({r.value("min_side", 0), r.value("max_side", INT_MAX), r["sizes"].get<std::vector<double>>()});
    std::map<std::string, bool> bold;
    if (logic.contains("font") && logic["font"].is_array())
      for (const json &f : logic["font"])
        if (f.contains("name"))
          bold[f["name"].get<std::string>()] = f.value("bold", false);
    for (size_t i = 0; i < font_paths.size(); i++)
    {
      FontSpec s;
      s.path = font_paths[i];
      s.sizes = i < font_sizes.size() ? font_sizes[i] : std::vector<int>{12};
      s.faces = i < face_indexes.size() ? face_indexes[i] : std::vector<int>{0};
      if (s.sizes.empty())
        s.sizes = {12};
      if (s.faces.empty())
        s.faces = {0};
      s.bold = bold.count(s.path) ? bold[s.path] : false;
      fonts.push_back(s);
    }
    if (logic.contains("colors") && logic["colors"].is_array())
      for (const json &c : logic["colors"])
      {
        ColorSet s;
        s.name = c.value("name", std::string(""));
        if (c.contains("background_size") && c["background_size"].size() >= 4)
          for (int k = 0; k < 4; k++)
            s.bg_size[k] = c["background_size"][k].get<double>();
        if (c.contains("background_color") && c["background_color"].size() >= 4)
        {
          s.bg_level = luminance(c["background_color"]);
          s.bg_opacity = c["background_color"][3].get<double>();
        }
        s.pen_level = luminance(c.value("pen_color", json::array({255, 255, 255, 1})));
        s.vary = c.value("vary_percent", 0.0) / 100.0;
        colors.push_back(s);
      }
    if (colors.empty())
      colors.push_back(ColorSet{"white"});
    text.load(logic.value("types", json::array()));
    if (logic.contains("placement") && logic["placement"].is_object())
      for (auto it = logic["placement"].begin(); it != logic["placement"].end(); ++it)
        placements.push_back({it.key(), it.value()});
  }

  // default letter spacing range (fraction of the em) for placements without "letter-spacing" (--letter_spacing)
  void setLetterSpacing(double lo, double hi)
  {
    letter_spacing_lo = std::min(lo, hi);
    letter_spacing_hi = std::max(lo, hi);
  }

  // random text when a placement has no (known) types
  std::u32string (*randomText)(int len) = nullptr;
  std::u32string (*markovText)(int len) = nullptr;

  // Draw all placements into the canvas. image_font is the font chosen for the whole image
  // (font_selection "image"). Returns the bounding boxes (one per text segment).
  // c receives backgrounds and text, without (may be null) only the backgrounds.
  json draw(Canvas &c, Canvas *without, const FontChoice &image_font, bool twoclass, const std::string &source_name,
            const std::string &output_name)
  {
    canvas = &c;
    plain = without;
    this->image_font = image_font;
    size_override.clear();
    for (auto &r : size_rules)
      if (std::max(c.W, c.H) <= r.max_side && std::max(c.W, c.H) >= r.min_side)
      {
        size_override = r.sizes;
        break;
      }
    if (!size_override.empty())
      this->image_font.size = size_override[irand((int)size_override.size())];
    occupied.clear();
    boxes = json::array();
    this->twoclass = twoclass;
    this->source_name = source_name;
    this->output_name = output_name;
    for (auto &p : placements)
    {
      current_placement = p.first;
      const json &pl = p.second;
      if (urand() >= pl.value("probability", 1.0))
        continue;
      FontChoice placement_font = (font_selection == "image") ? this->image_font : randomFont(pl);
      if (pl.value("kind", std::string("lines")) == "block")
        drawBlocks(pl, placement_font);
      else
        drawLines(pl, placement_font);
    }
    return boxes;
  }

private:
  bool verbose;
  std::string font_selection;
  std::vector<FontSpec> fonts;
  std::vector<ColorSet> colors;
  std::vector<std::pair<std::string, json>> placements;
  TextSource text;
  Fonts ft;
  Canvas *canvas = nullptr; // with text
  Canvas *plain = nullptr;  // without text (backgrounds only)
  double min_contrast = 0;
  struct SizeRule
  {
    int min_side, max_side;
    std::vector<double> sizes;
  };
  std::vector<SizeRule> size_rules;
  std::vector<double> size_override; // sizes for the current image (size_rules)
  FontChoice image_font;
  std::vector<Rect> occupied; // boxes of drawn text
  json boxes;
  bool twoclass = false;
  std::string current_placement, source_name, output_name;
  double tilt_angle = 0.0; // angle of the line being drawn (degrees, 0: not tilted)
  double letter_spacing_lo = 0.0, letter_spacing_hi = 0.0;

  // letter spacing for a line or block; draws a random number only for a range, so seeds stay reproducible
  double pickLetterSpacing(const json &pl)
  {
    double lo = letter_spacing_lo, hi = letter_spacing_hi;
    if (pl.contains("letter-spacing"))
    {
      const json &r = pl["letter-spacing"];
      if (r.is_number())
        lo = hi = r.get<double>();
      else if (r.is_array() && r.size() >= 2)
        lo = r[0].get<double>(), hi = r[1].get<double>();
    }
    return hi > lo ? lo + urand() * (hi - lo) : lo;
  }

  FontChoice randomFont(const json &pl, int want_bold = -1)
  {
    std::vector<int> idx;
    for (size_t i = 0; i < fonts.size(); i++)
      if (want_bold < 0 || fonts[i].bold == (want_bold == 1))
        idx.push_back((int)i);
    if (idx.empty())
      for (size_t i = 0; i < fonts.size(); i++)
        idx.push_back((int)i);
    if (!size_override.empty())
    { // small image: bitmap fonts only if they have a strike close to the wanted size (most have one size only)
      for (int tries = 0; tries < 40; tries++)
      {
        FontChoice f = pickFont(fonts[idx[irand((int)idx.size())]], pl);
        double h = Fonts::strikeHeight(ft.get(f.path, f.face), f.size);
        if (h <= f.size * 96.0 / 72.0 * 1.25 + 1)
          return f;
      }
    }
    return pickFont(fonts[idx[irand((int)idx.size())]], pl);
  }

  FontChoice pickFont(const FontSpec &s, const json &pl)
  {
    FontChoice f;
    f.path = s.path;
    f.face = s.faces[irand((int)s.faces.size())];
    f.bold = s.bold;
    if (pl.contains("sizes") && pl["sizes"].is_array() && !pl["sizes"].empty())
      f.size = pl["sizes"][irand((int)pl["sizes"].size())].get<double>();
    else
      f.size = s.sizes[irand((int)s.sizes.size())];
    if (!size_override.empty())
      f.size = size_override[irand((int)size_override.size())];
    return f;
  }

  const ColorSet &randomColor(const json &pl)
  {
    std::vector<int> idx;
    if (pl.contains("colors") && pl["colors"].is_array())
      for (const json &n : pl["colors"])
        for (size_t i = 0; i < colors.size(); i++)
          if (n.is_string() && colors[i].name == n.get<std::string>())
            idx.push_back((int)i);
    if (idx.empty())
      for (size_t i = 0; i < colors.size(); i++)
        idx.push_back((int)i);
    return colors[idx[irand((int)idx.size())]];
  }

  void fillBoth(const Rect &r, double level, double opacity)
  {
    fillRect(*canvas, r, level, opacity);
    if (plain)
      fillRect(*plain, r, level, opacity);
  }
  void strokeBoth(const Rect &r, double level)
  {
    strokeRect(*canvas, r, level);
    if (plain)
      strokeRect(*plain, r, level);
  }
  // pen level with enough contrast to the mean background under the text drawn at (x0, y0)
  double contrastPen(double pen, const Bitmap &b, int x0, int y0) const
  {
    if (min_contrast <= 0)
      return pen;
    const Canvas &c = *canvas;
    double sum = 0;
    long n = 0;
    for (int y = 0; y < b.h; y++)
      for (int x = 0; x < b.w; x++)
      {
        int ix = x0 + x, iy = y0 + y;
        if (ix < 0 || iy < 0 || ix >= c.W || iy >= c.H || b.at(x, y) < 128)
          continue;
        sum += (c.get((size_t)iy * c.W + ix) - c.lo) / std::max(1e-9, c.hi - c.lo);
        n++;
      }
    if (n == 0)
      return pen;
    double bg = sum / n;
    if (std::fabs(pen - bg) >= min_contrast)
      return pen;
    double up = bg + min_contrast + urand() * 0.3, down = bg - min_contrast - urand() * 0.3;
    if (up <= 1.0 && (bg < 0.5 || down < 0.0))
      return std::min(1.0, up);
    return std::max(0.0, down);
  }

  // text with an optional outline or drop shadow (placement options "outline", "shadow") in the contrasting level;
  // the returned rectangle includes them (they belong to the text)
  Rect drawStyled(const json &pl, const Bitmap &bm, int x, int y, double pen)
  {
    Canvas &c = *canvas;
    Rect r;
    double other = pen >= 0.5 ? urand() * 0.15 : 1.0 - urand() * 0.15;
    if (urand() < pl.value("outline", 0.0))
    {
      int w = std::min(irange_incl(pl, "outline-width", 1, 2), std::max(1, std::min(bm.w, bm.h) / 10)); // thin on small text
      Rect o = drawBitmap(c, dilateBitmap(bm, w), x - w, y - w, other, 1.0);
      if (!o.empty())
        r.add(o.x1, o.y1), r.add(o.x2, o.y2);
    }
    else if (urand() < pl.value("shadow", 0.0))
    {
      int d = 1 + irand(3);
      Rect o = drawBitmap(c, bm, x + d, y + d, other, 1.0);
      if (!o.empty())
        r.add(o.x1, o.y1), r.add(o.x2, o.y2);
    }
    Rect t = drawBitmap(c, bm, x, y, pen, 1.0);
    if (!t.empty())
      r.add(t.x1, t.y1), r.add(t.x2, t.y2);
    return r;
  }

  static double penLevel(const ColorSet &cs)
  {
    double v = urand() * cs.vary;
    return cs.pen_level >= 0.5 ? cs.pen_level - v : cs.pen_level + v;
  }

  std::u32string lineText(const json &pl, const char *types_key = "types")
  {
    std::u32string t;
    if (pl.contains(types_key) && text.generateFrom(pl[types_key], t))
      return t;
    int len = irange_excl(pl, "lengths", 2, 20);
    if (markovText)
      t = markovText(len);
    else if (randomText)
      t = randomText(len);
    return t;
  }

  // record a drawn segment
  void addBox(const Rect &r, const std::u32string &drawn, const FontChoice &f, const std::string &kind,
              const std::string &transform, bool antialias, bool background, bool is_text)
  {
    if (r.empty() || r.x2 - r.x1 < 1 || r.y2 - r.y1 < 1)
      return;
    json b = json::object();
    b["name"] = is_text ? toUtf8(drawn) : std::string("");
    b["xmin"] = r.x1;
    b["ymin"] = r.y1;
    b["xmax"] = r.x2;
    b["ymax"] = r.y2;
    b["x"] = (int)(r.x1 + std::round((r.x2 - r.x1) / 2));
    b["y"] = (int)(r.y1 + std::round((r.y2 - r.y1) / 2));
    b["width"] = r.x2 - r.x1;
    b["height"] = r.y2 - r.y1;
    b["imagewidth"] = canvas->W;
    b["imageheight"] = canvas->H;
    b["class"] = is_text ? "text" : "background";
    b["filename_source"] = source_name;
    b["filename"] = output_name;
    b["draw_background_box"] = background;
    b["placement"] = current_placement;
    b["kind"] = kind;
    size_t slash = f.path.find_last_of('/');
    b["font"] = slash == std::string::npos ? f.path : f.path.substr(slash + 1);
    b["font_size"] = f.size;
    b["letter_spacing"] = f.letter_spacing;
    b["transform"] = transform;
    b["angle"] = kind == "line" ? tilt_angle : 0.0;
    b["antialias"] = antialias;
    boxes.push_back(b);
    occupied.push_back(r);
  }

  bool coversText(const Rect &r) const
  {
    for (const Rect &o : occupied)
      if (r.intersects(o, 1))
        return true;
    return false;
  }

  // ----- lines at an anchor -----
  void drawLines(const json &pl, const FontChoice &placement_font)
  {
    Canvas &c = *canvas;
    const ColorSet &cs = randomColor(pl);
    double vx = urange(pl, "x", 0.01, 0.02), vy = urange(pl, "y", 0.01, 0.02);
    bool neg_x = vx < 0, neg_y = vy < 0;
    int ax = neg_x ? c.W - (int)std::floor(c.W * -vx) : (int)std::floor(c.W * vx);
    int ay = neg_y ? c.H - (int)std::floor(c.H * -vy) : (int)std::floor(c.H * vy);
    int howmany = irange_excl(pl, "how-many", 0, 6);
    double rs = urange(pl, "repeat-spacing", 1.0, 2.0);
    std::string align = pickString(pl, "align", "left");
    if (align == "auto")
      align = neg_x ? "right" : "left";
    std::string transform = pickString(pl, "transforms", "none");
    bool vertical = (transform == "rot90" || transform == "rot270");
    bool antialias = urand() < pl.value("antialias", 1.0);
    int offset = 0; // along the stacking direction
    bool scatter = pl.value("scatter", false);
    int retries = 20;
    for (int k = 0; k < howmany; k++)
    {
      if (scatter)
      { // every line at its own random position
        vx = urange(pl, "x", 0.0, 0.9), vy = urange(pl, "y", 0.0, 0.9);
        neg_x = vx < 0, neg_y = vy < 0;
        ax = neg_x ? c.W - (int)std::floor(c.W * -vx) : (int)std::floor(c.W * vx);
        ay = neg_y ? c.H - (int)std::floor(c.H * -vy) : (int)std::floor(c.H * vy);
        align = pickString(pl, "align", "left");
        if (align == "auto")
          align = neg_x ? "right" : "left";
        transform = pickString(pl, "transforms", "none");
        vertical = (transform == "rot90" || transform == "rot270");
        offset = 0;
      }
      FontChoice f = (font_selection == "line") ? randomFont(pl) : placement_font;
      FT_Face face = ft.get(f.path, f.face);
      std::u32string t = lineText(pl), drawn;
      if (t.empty())
        continue;
      f.letter_spacing = pickLetterSpacing(pl);
      Bitmap bm;
      int line_h = 0;
      if (!renderLine(face, f.size, t, antialias, bm, drawn, &line_h, f.letter_spacing))
        continue;
      bm = transformBitmap(bm, transform);
      tilt_angle = 0.0;
      if (urand() < pl.value("tilt", 0.0))
      { // slanted text (lead markers and initials put on the detector at an angle, rotated annotations)
        tilt_angle = urange(pl, "tilt-angle", 3.0, 30.0) * (std::rand() % 2 ? 1.0 : -1.0);
        bm = rotateBitmap(bm, tilt_angle, antialias);
      }
      double advance = line_h * (1.0 + 0.5 * rs);
      int x, y;
      if (!vertical)
      {
        x = align == "right" ? ax - bm.w : align == "center" ? ax - bm.w / 2 : ax;
        y = neg_y ? ay - bm.h - offset : ay + offset;
      }
      else
      {
        // vertical text: "align" applies to the vertical direction (left = top), lines stack horizontally
        y = align == "right" ? ay - bm.h : align == "center" ? ay - bm.h / 2 : (neg_y ? ay - bm.h : ay);
        x = neg_x ? ax - bm.w - offset : ax + offset;
      }
      offset += (int)std::lround(advance);
      bool leave_without_text = twoclass && (std::rand() % 2 == 0);
      Rect ink;
      for (int yy = 0; yy < bm.h; yy++)
        for (int xx = 0; xx < bm.w; xx++)
          if (bm.at(xx, yy))
            ink.add(x + xx, y + yy);
      if (scatter && (coversText(ink) || ink.x1 < 0 || ink.y1 < 0 || ink.x2 >= c.W || ink.y2 >= c.H))
      { // overlaps text or leaves the image: try another position
        if (retries-- > 0)
          k--;
        continue;
      }
      if (coversText(ink))
        continue; // would be drawn over text of another placement
      bool background = cs.bg_opacity > 1e-6;
      if (background)
      {
        Rect bg = {(int)std::round(ink.x1 - (cs.bg_size[0] + urand() * (cs.bg_size[1] - cs.bg_size[0]))),
                   (int)std::round(ink.y1 - (cs.bg_size[2] + urand() * (cs.bg_size[3] - cs.bg_size[2]))),
                   (int)std::round(ink.x2 + (cs.bg_size[0] + urand() * (cs.bg_size[1] - cs.bg_size[0]))),
                   (int)std::round(ink.y2 + (cs.bg_size[2] + urand() * (cs.bg_size[3] - cs.bg_size[2])))};
        if (coversText(bg))
          continue; // the background would hide text drawn before
        fillBoth(bg, cs.bg_level, cs.bg_opacity);
      }
      if (leave_without_text)
      {
        Rect clipped = ink;
        clipped.x1 = std::max(0, clipped.x1), clipped.y1 = std::max(0, clipped.y1);
        clipped.x2 = std::min(c.W - 1, clipped.x2), clipped.y2 = std::min(c.H - 1, clipped.y2);
        addBox(clipped, drawn, f, "line", transform, antialias, background, false);
        continue;
      }
      Rect r = drawStyled(pl, bm, x, y, contrastPen(penLevel(cs), bm, x, y));
      addBox(r, drawn, f, "line", transform, antialias, background, true);
    }
  }

  // ----- blocks of multi-line text -----
  void drawBlocks(const json &pl, const FontChoice &placement_font)
  {
    Canvas &c = *canvas;
    int howmany = irange_excl(pl, "how-many", 1, 2);
    for (int b = 0; b < howmany; b++)
    {
      // find a position where the block does not cover text drawn before
      Rect block;
      bool found = false;
      for (int tries = 0; tries < 25 && !found; tries++)
      {
        int bw = std::max(8, (int)std::lround(c.W * urange(pl, "width", 0.2, 0.5)));
        int bh = std::max(8, (int)std::lround(c.H * urange(pl, "height", 0.1, 0.4)));
        double vx = urange(pl, "x", 0.0, 0.8), vy = urange(pl, "y", 0.0, 0.8);
        int x = vx < 0 ? c.W - (int)std::floor(c.W * -vx) - bw : (int)std::floor(c.W * vx);
        int y = vy < 0 ? c.H - (int)std::floor(c.H * -vy) - bh : (int)std::floor(c.H * vy);
        x = std::max(0, std::min(c.W - bw, x));
        y = std::max(0, std::min(c.H - bh, y));
        block = {x, y, x + bw - 1, y + bh - 1};
        found = !coversText(block);
      }
      if (!found)
        continue;
      FontChoice f = (font_selection == "image") ? placement_font : randomFont(pl);
      if (pl.contains("sizes") && font_selection == "image")
        f.size = pl["sizes"][irand((int)pl["sizes"].size())].get<double>();
      if (!size_override.empty())
        f.size = size_override[irand((int)size_override.size())];
      drawBlock(pl, block, f);
    }
  }

  void drawBlock(const json &pl, const Rect &block, FontChoice f)
  {
    Canvas &c = *canvas;
    const ColorSet &cs = randomColor(pl);
    bool antialias = urand() < pl.value("antialias", 1.0);
    std::string layout = pickString(pl, "layouts", "paragraph");
    bool background = cs.bg_opacity > 1e-6;
    if (background)
      fillBoth(block, cs.bg_level, cs.bg_opacity);
    if (urand() < pl.value("border", 0.0))
      strokeBoth(block, cs.pen_level * 0.6 + cs.bg_level * 0.4);
    // the block counts as occupied: later backgrounds must not cover its text
    FT_Face face = ft.get(f.path, f.face);
    if (!face || !Fonts::setSize(face, f.size))
      return;
    int line_h = std::max(1, (int)(face->size->metrics.height >> 6));
    f.letter_spacing = pickLetterSpacing(pl);
    double spacing = urange(pl, "line-spacing", 1.0, 1.5);
    int pad = (int)std::lround(line_h * urange(pl, "padding", 0.3, 1.2));
    int x0 = block.x1 + pad, x1 = block.x2 - pad;
    int y = block.y1 + pad;
    int ybottom = block.y2 - pad;
    double pen = penLevel(cs);
    std::string kind = "block_" + layout;

    auto put = [&](const FontChoice &font, const std::u32string &t, int x, int ytop, int maxw, const std::string &k,
                   bool right_align = false) -> int
    {
      FT_Face fc = ft.get(font.path, font.face);
      std::u32string s = t, drawn;
      Bitmap bm;
      int lh = 0;
      // shorten until it fits
      while (!s.empty())
      {
        if (!renderLine(fc, font.size, s, antialias, bm, drawn, &lh, font.letter_spacing))
          return 0;
        if (bm.w <= maxw)
          break;
        size_t cut = s.find_last_of(U' ');
        if (cut != std::u32string::npos && cut > 0 && s.size() > 8)
          s = s.substr(0, cut);
        else
          s.pop_back();
        while (!s.empty() && s.back() == U' ')
          s.pop_back();
      }
      if (s.empty() || bm.w > maxw || ytop + bm.h > ybottom + 1)
        return 0;
      int xx = right_align ? x + maxw - bm.w : x;
      bool leave = twoclass && (std::rand() % 2 == 0);
      if (leave)
        return bm.h;
      Rect r = drawBitmap(c, bm, xx, ytop, contrastPen(pen, bm, xx, ytop), 1.0);
      addBox(r, drawn, font, k, "none", antialias, background, true);
      return bm.h;
    };

    // optional heading in a larger (bold) font
    if (urand() < pl.value("heading", 0.0))
    {
      FontChoice hf = (urand() < 0.6) ? randomFont(pl, 1) : f;
      hf.letter_spacing = f.letter_spacing;
      hf.size = f.size * urange(pl, "heading-scale", 1.2, 1.8);
      std::u32string t = lineText(pl, "heading-types");
      if (!t.empty())
      {
        int h = put(hf, t, x0, y, x1 - x0, "block_heading");
        if (h > 0)
          y += (int)std::lround(h * urange(pl, "line-spacing", 1.2, 1.6) + line_h * 0.3);
      }
    }
    int advance = std::max(1, (int)std::lround(line_h * spacing));

    if (layout == "paragraph" || layout == "list")
    {
      std::u32string bullet = layout == "list" ? (urand() < 0.5 ? U"• " : U"- ") : U"";
      bool numbered = layout == "list" && urand() < 0.3;
      int item = 1;
      std::u32string pending; // words of the paragraph not drawn yet
      while (y + line_h <= ybottom + 1)
      {
        if (pending.empty())
        {
          pending = lineText(pl);
          if (pending.empty())
            break;
          if (layout == "list")
            pending = (numbered ? toU32(std::to_string(item++) + ". ") : bullet) + pending;
          else if (y > block.y1 + pad && urand() < 0.2)
            y += advance / 2; // paragraph gap
        }
        // as many words as fit on the line
        std::u32string line;
        size_t pos = 0;
        while (pos < pending.size())
        {
          size_t next = pending.find(U' ', pos + 1);
          std::u32string candidate = pending.substr(0, next == std::u32string::npos ? pending.size() : next);
          if (measure(face, f.size, candidate, f.letter_spacing) > x1 - x0 && !line.empty())
            break;
          line = candidate;
          pos = candidate.size();
        }
        pending = pos < pending.size() ? pending.substr(pos) : U"";
        while (!pending.empty() && pending.front() == U' ')
          pending.erase(pending.begin());
        if (layout == "list" && !pending.empty() && urand() < 0.7)
          pending.clear(); // list items are mostly one line
        put(f, line, x0, y, x1 - x0, kind);
        y += advance;
      }
    }
    else // "table" and "labels": columns of key / value cells
    {
      int ncols = layout == "labels" ? 2 : irange_incl(pl, "columns", 2, 4);
      int width = x1 - x0;
      std::vector<int> cx, cw;
      double first = layout == "labels" ? urange(pl, "key-width", 0.3, 0.5) : 1.0 / ncols;
      int gap = std::max(4, line_h / 2);
      for (int k = 0; k < ncols; k++)
      {
        double share = (layout == "labels") ? (k == 0 ? first : 1.0 - first) : 1.0 / ncols;
        int start = k == 0 ? x0 : cx.back() + cw.back() + gap;
        cx.push_back(start);
        cw.push_back(std::max(4, (int)(width * share) - gap));
      }
      bool rules = urand() < pl.value("rules", 0.0);
      std::vector<bool> right(ncols, false);
      for (int k = 1; k < ncols; k++)
        right[k] = urand() < 0.3;
      bool header = layout == "table" && urand() < 0.6;
      while (y + line_h <= ybottom + 1)
      {
        int h = 0;
        for (int k = 0; k < ncols; k++)
        {
          const char *key = (k == 0 || header) ? "key-types" : "value-types";
          std::u32string t = lineText(pl, key);
          if (t.empty() || (urand() < 0.1 && k > 0))
            continue; // empty cells exist
          h = std::max(h, put(f, t, cx[k], y, cw[k], kind, right[k]));
        }
        header = false;
        y += advance;
        if (rules && y - advance / 4 < ybottom)
        {
          Rect rule = {x0, y - std::max(1, (advance - line_h) / 2) - 1, x1, y - std::max(1, (advance - line_h) / 2) - 1};
          if (!coversText(rule))
            fillBoth(rule, cs.pen_level * 0.5 + cs.bg_level * 0.5, 1.0);
        }
      }
    }
  }
};

} // namespace scene
