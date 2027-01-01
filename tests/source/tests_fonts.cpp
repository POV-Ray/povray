//******************************************************************************
///
/// @file tests/source/tests_fonts.cpp
///
/// Tests for the TrueType fonts of text objects.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2017 Persistence of Vision Raytracer Pty. Ltd.
///
/// POV-Ray is free software: you can redistribute it and/or modify
/// it under the terms of the GNU Affero General Public License as
/// published by the Free Software Foundation, either version 3 of the
/// License, or (at your option) any later version.
///
/// POV-Ray is distributed in the hope that it will be useful,
/// but WITHOUT ANY WARRANTY; without even the implied warranty of
/// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
/// GNU Affero General Public License for more details.
///
/// You should have received a copy of the GNU Affero General Public License
/// along with this program.  If not, see <http://www.gnu.org/licenses/>.
///
/// ----------------------------------------------------------------------------
///
/// POV-Ray is based on the popular DKB raytracer version 2.12.
/// DKBTrace was originally written by David K. Buck.
/// DKBTrace Ver 2.0-2.12 were written by David K. Buck & Aaron A. Collins.
///
/// @endparblock
///
//******************************************************************************

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"
#include "base/types.h"

#include "core/coretypes.h"
#include "core/math/matrix.h"
#include "core/render/ray.h"
#include "core/scene/object.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"
#include "core/shape/csg.h"
#include "core/shape/truetype.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

//******************************************************************************
// Making fonts
//
// The fonts are made here from Apple's "TrueType Reference Manual". Their shapes are rectangles on a coarse grid, whose
// cells are 10 font units wide and high; a letter "em" has 10 cells.
//******************************************************************************

typedef std::string Bytes;

const int kCell = 10;
const int kUnitsPerEm = 100;

Bytes Byte(int v) { return Bytes(1, char(v & 0xFF)); }
Bytes Be16(int v) { return Byte(v >> 8) + Byte(v); }
Bytes Be32(unsigned v) { return Be16(int(v >> 16)) + Be16(int(v & 0xFFFF)); }

/// A filled rectangle, from the lower left to the upper right corner, in cells.
struct Box { int x0, y0, x1, y1; };

/// A point of an outline, in font units. It lies on the outline, or it shapes the curve between its neighbours.
struct Point { int x, y; bool on; };
typedef std::vector<Point> Outline;

/// A part of a glyph that is made up of others.
struct Part
{
    int glyph;
    int dx, dy;         ///< its offset, in cells
    int flags;
    double matrix[4];   ///< with kScale, kTwoScales or kMatrix: where the x axis goes, then where the y axis goes
};

const int kWords       = 0x0001;    ///< offsets are given in 16 bits, not 8
const int kOffsets     = 0x0002;    ///< the two numbers are offsets, not numbers of points
const int kScale       = 0x0008;    ///< one number scales the part
const int kMore        = 0x0020;
const int kTwoScales   = 0x0040;    ///< one number for its width and one for its height
const int kMatrix      = 0x0080;    ///< a matrix of four numbers
const int kUseMetrics  = 0x0200;    ///< the whole glyph has the width of this part

struct Glyph
{
    std::vector<Box> boxes;
    std::vector<Part> parts;
    std::vector<Outline> outlines;  ///< reaching from cell to cell, as boxes do
    std::vector<int> ends;          ///< what the font says which points are the last ones of the outlines, if that is not true
    int advance;        ///< from the start of this glyph to that of the next one, in cells
    bool curves;        ///< whether the sides of the boxes are given as curves; they are straight all the same
    int hidden;         ///< how many cells on the left are only reached by points that shape a curve, which the font leaves out of its left edge

    Glyph(int a) : advance(a), curves(false), hidden(0) {}                     ///< nothing to be seen, just a gap
    Glyph(int a, const std::vector<Box>& b, bool c = false) : boxes(b), advance(a), curves(c), hidden(0) {}
    Glyph(int a, const std::vector<Part>& p) : parts(p), advance(a), curves(false), hidden(0) {}
    Glyph(int a, const std::vector<Outline>& o, int h = 0) : outlines(o), advance(a), curves(false), hidden(h) {}
};

/// One of a font's tables from characters to glyphs.
struct Encoding
{
    int platform, specific, format;
    std::map<int, int> glyphs;
};

struct Pair { int left, right, value; };                            ///< kerning, in cells

struct Font
{
    std::vector<Glyph> glyphs;
    std::vector<Encoding> encodings;
    std::vector<Pair> kerning;
    std::vector<Pair> verticalKerning;                              ///< for text that runs downwards, in a list of its own
    bool verticalFirst;
    bool longLocations;
    bool lastLocation;                                              ///< whether the table of locations says where the last glyph ends
    int widths;                                                     ///< how many glyphs have a width of their own; 0 for all
    int unitsPerEm;                                                 ///< what the file says about it; the numbers in it stay the same

    Font() : longLocations(false), lastLocation(true), widths(0), unitsPerEm(kUnitsPerEm), verticalFirst(false) {}

    /// The rectangle that a glyph fills. Parts of parts count to a certain depth only, as there may be no end of them.
    Box Extent(int n, int depth = 0) const
    {
        Box result = { 1000, 1000, -1000, -1000 };
        for (const Box& b : glyphs[n].boxes)
            Add(result, b, 0, 0);
        for (const Outline& o : glyphs[n].outlines)
            for (const Point& p : o)
                Add(result, { p.x / kCell, p.y / kCell, p.x / kCell, p.y / kCell }, 0, 0);
        for (const Part& p : glyphs[n].parts)
            if ((size_t(p.glyph) < glyphs.size()) && (depth < 5))
            {
                Box b = Extent(p.glyph, depth + 1);
                if (b.x0 <= b.x1)
                    Add(result, (p.flags & (kScale | kTwoScales | kMatrix)) ? Moved(b, p.matrix) : b, p.dx, p.dy);
            }
        return result;
    }

    Bytes Make() const
    {
        Bytes outlines, locations, metrics;
        const int withWidth = (widths == 0) ? int(glyphs.size()) : widths;

        for (int n = 0; n < int(glyphs.size()); ++n)
        {
            locations += Location(outlines.size());
            Bytes data = GlyphData(n);
            while (data.size() % 4 != 0)
                data += Byte(0);
            outlines += data;
            const Box extent = Extent(n);
            if (n < withWidth)
                metrics += Be16(glyphs[n].advance * kCell);
            metrics += Be16((extent.x0 <= extent.x1) ? (extent.x0 + glyphs[n].hidden) * kCell : 0);
        }
        if (lastLocation)
            locations += Location(outlines.size()); // one more than there are glyphs

        std::vector<std::pair<Bytes, Bytes>> tables = {
            { "cmap", Characters() },
            { "glyf", outlines },
            { "head", Be32(0x10000) + Be32(0x10000) + Be32(0) + Be32(0x5F0F3CF5) + Be16(0) + Be16(unitsPerEm) + Bytes(16, char(0)) +
                      Bytes(8, char(0)) + Be16(0) + Be16(8) + Be16(2) + Be16(longLocations ? 1 : 0) + Be16(0) },
            { "hhea", Be32(0x10000) + Bytes(30, char(0)) + Be16(withWidth) },
            { "hmtx", metrics },
            { "loca", locations },
            { "maxp", Be32(0x10000) + Be16(int(glyphs.size())) + Bytes(26, char(0)) },
        };
        if (!kerning.empty() || !verticalKerning.empty())
        {
            Bytes lists;
            int count = 0;
            for (bool vertical : { verticalFirst, !verticalFirst })
            {
                const std::vector<Pair>& pairs = vertical ? verticalKerning : kerning;
                if (pairs.empty())
                    continue;
                ++count;
                lists += Be16(0) + Be16(int(14 + 6 * pairs.size())) + Be16(vertical ? 0 : 1) + Be16(int(pairs.size())) + Bytes(6, char(0));
                for (const Pair& p : pairs)
                    lists += Be16(p.left) + Be16(p.right) + Be16(p.value * kCell);
            }
            // At the end, so that the test CutShort can cut it while the others are whole.
            tables.push_back({ "kern", Be16(0) + Be16(count) + lists });
        }

        Bytes directory = Be32(0x10000) + Be16(int(tables.size())) + Bytes(6, char(0)), data;
        for (const std::pair<Bytes, Bytes>& t : tables)
        {
            directory += t.first + Be32(0) + Be32(unsigned(12 + 16 * tables.size() + data.size())) + Be32(unsigned(t.second.size()));
            data += t.second;
            while (data.size() % 4 != 0)
                data += Byte(0);
        }
        return directory + data;
    }

private:

    static void Add(Box& to, const Box& b, int dx, int dy)
    {
        to.x0 = std::min(to.x0, b.x0 + dx);
        to.y0 = std::min(to.y0, b.y0 + dy);
        to.x1 = std::max(to.x1, b.x1 + dx);
        to.y1 = std::max(to.y1, b.y1 + dy);
    }

    static Box Moved(const Box& b, const double (&m)[4])
    {
        const int x0 = int(m[0] * b.x0 + m[2] * b.y0), x1 = int(m[0] * b.x1 + m[2] * b.y1);
        const int y0 = int(m[1] * b.x0 + m[3] * b.y0), y1 = int(m[1] * b.x1 + m[3] * b.y1);
        return { std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1) };
    }

    static Bytes Fraction(double v) { return Be16(int(v * 0x4000)); }

    Bytes Location(size_t position) const
    {
        return longLocations ? Be32(unsigned(position)) : Be16(int(position / 2));
    }

    Bytes GlyphData(int n) const
    {
        const Glyph& glyph = glyphs[n];
        if (glyph.boxes.empty() && glyph.outlines.empty() && glyph.parts.empty())
            return Bytes();

        std::vector<Outline> outlines = glyph.outlines;
        for (const Box& b : glyph.boxes)
        {
            const Point corners[] = { { b.x0 * kCell, b.y0 * kCell, true }, { b.x0 * kCell, b.y1 * kCell, true }, { b.x1 * kCell, b.y1 * kCell, true }, { b.x1 * kCell, b.y0 * kCell, true } };
            Outline box;
            for (int i = 0; i < 4; ++i)
            {
                box.push_back(corners[i]);
                if (glyph.curves)                                   // the middle of the side
                    box.push_back({ (corners[i].x + corners[(i + 1) % 4].x) / 2, (corners[i].y + corners[(i + 1) % 4].y) / 2, false });
            }
            outlines.push_back(box);
        }

        Box e = Extent(n);
        if (e.x0 > e.x1)
            e = { 0, 0, 0, 0 };                                     // nothing in it, or only at a depth that is not counted
        Bytes result = Be16(glyph.parts.empty() ? int(outlines.size()) : -1) +
                       Be16((e.x0 + glyph.hidden) * kCell) + Be16(e.y0 * kCell) + Be16(e.x1 * kCell) + Be16(e.y1 * kCell);
        for (size_t i = 0; i < glyph.parts.size(); ++i)
        {
            const Part& p = glyph.parts[i];
            result += Be16(p.flags | ((i + 1 < glyph.parts.size()) ? kMore : 0)) + Be16(p.glyph);
            result += (p.flags & kWords) ? Be16(p.dx * kCell) + Be16(p.dy * kCell) : Byte(p.dx * kCell) + Byte(p.dy * kCell);
            if (p.flags & kScale)
                result += Fraction(p.matrix[0]);
            if (p.flags & kTwoScales)
                result += Fraction(p.matrix[0]) + Fraction(p.matrix[3]);
            if (p.flags & kMatrix)
                for (double number : p.matrix)
                    result += Fraction(number);
        }
        if (!glyph.parts.empty())
            return result;

        Bytes flags, xs, ys;
        int x = 0, y = 0;
        for (size_t i = 0; i < outlines.size(); ++i)
        {
            for (const Point& p : outlines[i])
            {
                flags += Byte(p.on ? 1 : 0);
                xs += Be16(p.x - x);
                ys += Be16(p.y - y);
                x = p.x;
                y = p.y;
            }
            result += Be16(glyph.ends.empty() ? int(flags.size() - 1) : glyph.ends[i]);     // the last point of each outline
        }
        return result + Be16(0) + flags + xs + ys;                  // no instructions
    }

    Bytes Characters() const
    {
        Bytes directory = Be16(0) + Be16(int(encodings.size())), data;
        for (const Encoding& e : encodings)
        {
            directory += Be16(e.platform) + Be16(e.specific) + Be32(unsigned(4 + 8 * encodings.size() + data.size()));
            Bytes table;
            if (e.format == 0)          // one byte for each of 256 characters
            {
                Bytes map(256, char(0));
                for (const std::pair<const int, int>& c : e.glyphs)
                    map[c.first] = char(c.second);
                table = Be16(0) + Be16(262) + Be16(0) + map;
            }
            else if (e.format == 4)     // ranges of characters: here one for each, and one that ends the list
            {
                Bytes ends, starts, deltas, offsets;
                for (const std::pair<const int, int>& c : e.glyphs)
                {
                    ends += Be16(c.first);
                    starts += Be16(c.first);
                    deltas += Be16(c.second - c.first);
                    offsets += Be16(0);
                }
                const int count = int(e.glyphs.size() + 1);
                table = e.glyphs.empty() ? Be16(4) + Be16(16) + Bytes(12, char(0)) :
                        Be16(4) + Be16(16 + 8 * count) + Be16(0) + Be16(2 * count) + Bytes(6, char(0)) + ends + Be16(0xFFFF) + Be16(0) +
                        starts + Be16(0xFFFF) + deltas + Be16(1) + offsets + Be16(0);
            }
            else                        // format 6: all characters of one range
            {
                const int first = e.glyphs.begin()->first, count = e.glyphs.rbegin()->first - first + 1;
                table = Be16(6) + Be16(10 + 2 * count) + Be16(0) + Be16(first) + Be16(count);
                for (int c = first; c < first + count; ++c)
                    table += Be16(e.glyphs.count(c) ? e.glyphs.find(c)->second : 0);
            }
            while (table.size() % 4 != 0)
                table += Byte(0);
            data += table;
        }
        return directory + data;
    }
};

//******************************************************************************
// Drawing with them
//******************************************************************************

typedef std::vector<int> Characters;

Characters Text(const char *text) { return Characters(text, text + std::string(text).size()); }

struct ObjectDeleter
{
    void operator()(ObjectBase *object) const { Destroy_Object(object); }
};

const double kDepth = 1.0;

/// A file in memory that says whether it is still open.
struct CountedStream : public pov_base::IMemStream
{
    int& open;

    CountedStream(const unsigned char *data, size_t size, int& count) : pov_base::IMemStream(data, size, "test"), open(count) { ++open; }
    virtual ~CountedStream() override { --open; }
};

/// A text object, together with what must be there as long as it is.
struct TextObject
{
    std::unique_ptr<unsigned char[]> data;
    std::unique_ptr<TrueTypeFont> font;
    std::unique_ptr<ObjectBase, ObjectDeleter> object;              ///< one child for each letter; empty if the font is refused

    explicit TextObject(const Bytes& file, const Characters& text, bool ascii = false, double gap = 0.0) :
        // An own block of exactly this size, so that a memory checker notices any access past the end of the file.
        data(new unsigned char[file.size()])
    {
        std::copy(file.begin(), file.end(), data.get());
        std::vector<UCS2> characters(text.begin(), text.end());
        characters.push_back(0);
        std::unique_ptr<ObjectBase, ObjectDeleter> letters(new CSGUnion());
        try
        {
            font.reset(new TrueTypeFont(UCS2String(), new pov_base::IMemStream(data.get(), file.size(), "test"),
                                        ascii ? kStringEncoding_ASCII : kStringEncoding_UTF8));
            TrueType::ProcessNewTTF(dynamic_cast<CSG *>(letters.get()), font.get(), characters.data(), kDepth, Vector3d(gap, 0.0, 0.0));
            object = std::move(letters);
        }
        catch (const pov_base::Exception&) {}
    }

    const std::vector<ObjectPtr>& Letters() const { return dynamic_cast<CSG&>(*object).children; }
};

/// Makes a text object and draws it: its rows of cells from the top, separated by `|`, `#` where there is something. Empty
/// rows at the top and empty cells at the end of a row are left out. If the font is refused, the result is `error`.
std::string Draw(const Bytes& file, const Characters& text, bool ascii = false, double gap = 0.0)
{
    const TextObject made(file, text, ascii, gap);
    if (made.object == nullptr)
        return "error";

    std::string result;
    for (int y = 12; y >= -4; --y)
    {
        std::string row;
        for (int x = -10; x < 60; ++x)
        {
            const Vector3d point((x + 0.5) * kCell / kUnitsPerEm, (y + 0.5) * kCell / kUnitsPerEm, kDepth / 2);
            bool inside = false;
            for (ObjectPtr letter : made.Letters())
                inside = inside || letter->Inside(point, nullptr);
            BOOST_CHECK_MESSAGE(!inside || (x >= 0), "a part of the text is left of its start");
            if (x >= 0)
                row += inside ? '#' : '.';
        }
        row.resize(row.find_last_not_of('.') + 1);
        if (!row.empty() || !result.empty())
            result += row + "|";
    }
    while (!result.empty() && (result.back() == '|'))
        result.pop_back();
    return result;
}

/// How far along a ray the surfaces of the letters are, nearest first.
std::vector<double> Surfaces(const TextObject& text, const Vector3d& origin, const Vector3d& direction)
{
    static std::shared_ptr<SceneData> scene;
    static std::unique_ptr<TraceThreadData> thread;
    if (thread == nullptr)
    {
        scene.reset(new SceneData());
        scene->numberOfWaves = 0; // setting up the sources of the waves pattern would need the noise tables
        thread.reset(new TraceThreadData(scene, 0));
    }
    TraceTicket ticket(5, 0.0);
    const Ray ray(ticket, origin, direction);
    std::vector<double> result;
    for (ObjectPtr letter : text.Letters())
    {
        IStack found(thread->stackPool);
        letter->All_Intersections(ray, found, thread.get());
        for (; found->size() > 0; found->pop())
            result.push_back(found->top().Depth);
    }
    std::sort(result.begin(), result.end());
    return result;
}

/// Checks that two letters of a font have the same shape: by drawing them, and by rays through their side walls, level, upright and
/// slanted, some of which go through the front as well. The return value says how many surfaces the rays met.
/// @param  area    The rectangle that both of them fill.
int CheckSameShape(const Bytes& file, const char *expected, const char *found, const Box& area)
{
    const std::string e = expected, f = found;
    BOOST_CHECK_EQUAL(Draw(file, Text((f + e + f).c_str())), Draw(file, Text((e + e + e).c_str())));

    int seen = 0;
    const TextObject one(file, Text(expected)), other(file, Text(found));
    for (const Vector3d& direction : { Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 1.0, 0.0), Vector3d(0.6, 0.8, 0.0), Vector3d(-0.8, 0.6, 0.0), Vector3d(0.48, 0.64, 0.6), Vector3d(0.64, -0.6, 0.48) })
        for (int i = 0; i < 12; ++i)
        {
            // The letter begins where the text does.
            const double x = (area.x1 - area.x0) * (0.013 + 0.0817 * i), y = area.y0 + (area.y1 - area.y0) * (0.07 + 0.0793 * i);
            const Vector3d start = Vector3d(x * kCell / kUnitsPerEm, y * kCell / kUnitsPerEm, 0.41) - direction * 3.0;
            const std::vector<double> right = Surfaces(one, start, direction), depths = Surfaces(other, start, direction);
            seen += int(right.size());
            bool same = (depths.size() == right.size());
            for (size_t n = 0; same && (n < right.size()); ++n)
                same = std::fabs(depths[n] - right[n]) < 1e-9;
            std::string all;
            for (double depth : depths)
                all += " " + std::to_string(depth);
            all += ", not at";
            for (double depth : right)
                all += " " + std::to_string(depth);
            BOOST_CHECK_MESSAGE(same, "ray " << i << " along " << direction.x() << ", " << direction.y() << ", " << direction.z() << " meets surfaces at" << all);
        }
    return seen;
}

//******************************************************************************
// The font most tests use
//******************************************************************************

enum { kMissing, kSpace, kTab, kStem, kBar, kGrave, kStemGrave, kLast };    ///< the glyphs of @ref Letters

/// All letters are two rows high, so that a text of a few of them is easy to read:
///
///     missing: ###   I: #   _:       a grave accent: #    the last one: #.#
///              #.#      #      ###                   .#                 .#.
///
/// Each but the accent has one empty cell on its left, and the widths differ. The accented letter is the `I` with the accent
/// above it, which begins two cells further left than the stem.
Font Letters()
{
    Font font;
    font.glyphs = {
        Glyph(5, std::vector<Box>{ { 1, 1, 4, 2 }, { 1, 0, 2, 1 }, { 3, 0, 4, 1 } }),
        Glyph(3),
        Glyph(6),
        Glyph(3, std::vector<Box>{ { 1, 0, 2, 2 } }),
        Glyph(5, std::vector<Box>{ { 1, 0, 4, 1 } }),
        Glyph(3, std::vector<Box>{ { 0, 1, 1, 2 }, { 1, 0, 2, 1 } }),
        Glyph(3, std::vector<Part>{ { kStem, 0, 0, kOffsets }, { kGrave, -1, 3, kOffsets } }),
        Glyph(5, std::vector<Box>{ { 1, 1, 2, 2 }, { 3, 1, 4, 2 }, { 2, 0, 3, 1 } }),
    };
    font.encodings = { { 3, 1, 4, { { 9, kTab }, { ' ', kSpace }, { 'I', kStem }, { '_', kBar }, { '`', kGrave }, { 'v', kLast }, { 0xA0, kSpace }, { 0xCC, kStemGrave } } } };
    return font;
}

struct TextCase
{
    const char *name;
    Characters text;
    const char *expected;
};

void CheckAll(const Bytes& font, const std::vector<TextCase>& cases, bool ascii = false)
{
    for (const TextCase& c : cases)
        BOOST_TEST_CONTEXT(c.name)
            BOOST_CHECK_EQUAL(Draw(font, c.text, ascii), c.expected);
}

}

BOOST_AUTO_TEST_SUITE( Fonts )

    // Expected values follow Apple's "TrueType Reference Manual": a letter is drawn at its own place relative to a
    // starting point, which then moves on by the letter's width. A text object leaves out the empty space on the left of its first
    // letter. Where changes.txt describes the behaviour as well, the test says so.

    BOOST_AUTO_TEST_CASE( EveryLetter )
    {
        for (bool longLocations : { false, true })
        {
            Font font = Letters();
            font.longLocations = longLocations;
            BOOST_TEST_CONTEXT((longLocations ? "long" : "short") << " locations")
                CheckAll(font.Make(), {
                    { "a single letter",        Text("I"), "#|#" },
                    { "another one",            Text("_"), "###" },
                    { "the last one of the font", Text("v"), "#.#|.#" },
                    { "all in a row",           Text("I_v"), "#.......#.#|#..###...#" },
                    { "the same one again",     Text("III"), "#..#..#|#..#..#" },
                    { "no text",                Text(""), "" },
                });
        }
    }

    BOOST_AUTO_TEST_CASE( FewGlyphs )
    {
        // every glyph of a small font, the last one included, whether or not it is the only one
        for (bool longLocations : { false, true })
            for (int count = 2; count <= 5; ++count)
            {
                Font font;
                font.longLocations = longLocations;
                font.glyphs.push_back(Glyph(4, std::vector<Box>{ { 1, 0, 3, 1 } }));
                font.encodings = { { 3, 1, 4, {} } };
                for (int n = 1; n < count; ++n)
                {
                    font.glyphs.push_back(Glyph(3, std::vector<Box>{ { 1, 0, 2, n } }));
                    font.encodings[0].glyphs['A' + n - 1] = n;
                }
                const Bytes file = font.Make();
                for (int n = 1; n < count; ++n)
                {
                    std::string expected = "#";
                    for (int i = 1; i < n; ++i)
                        expected += "|#";
                    BOOST_TEST_CONTEXT("glyph " << n << " of a font with " << count << (longLocations ? ", long locations" : ""))
                        BOOST_CHECK_EQUAL(Draw(file, { 'A' + n - 1 }), expected);
                }
            }
    }

    BOOST_AUTO_TEST_CASE( EmptyLetters )
    {
        // changes.txt: "A tab, or any other character without an outline, no longer shows as another character or stops the scene with an error."
        // It has a width all the same.
        CheckAll(Letters().Make(), {
            { "a space",                    Text("I I"), "#.....#|#.....#" },
            { "a tab",                      Text("I\tI"), "#........#|#........#" },
            { "a space that is not to be broken", { 'I', 0xA0, 'I' }, "#.....#|#.....#" },
            { "two in a row",               Text("I\t I"), "#...........#|#...........#" },
            { "a space first",              Text(" I"), "....#|....#" },
            { "a tab first",                Text("\tI"), ".......#|.......#" },
            { "a tab last",                 Text("I\t"), "#|#" },
            { "nothing but a tab",          Text("\t"), "" },
            { "a space after a tab",        Text("\t I"), "..........#|..........#" },
        });
    }

    BOOST_AUTO_TEST_CASE( EmptyLastGlyph )
    {
        // the list of locations has one entry more than there are glyphs, so the last glyph can be empty, too
        for (bool longLocations : { false, true })
        {
            Font font;
            font.longLocations = longLocations;
            font.glyphs = { Glyph(4, std::vector<Box>{ { 1, 0, 3, 1 } }), Glyph(3, std::vector<Box>{ { 1, 0, 2, 2 } }), Glyph(5) };
            font.encodings = { { 3, 1, 4, { { 9, 2 }, { 'I', 1 } } } };
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I\tI")), "#.......#|#.......#");
        }
    }

    BOOST_AUTO_TEST_CASE( LastLocationMissing )
    {
        // The fix's rule: a font whose table lacks the last entry can still be read, and its last glyph has an outline.
        for (bool longLocations : { false, true })
        {
            Font font = Letters();
            font.longLocations = longLocations;
            font.lastLocation = false;
            CheckAll(font.Make(), {
                { "the last letter",        Text("v"), "#.#|.#" },
                { "others",                 Text("I\t_"), "#|#........###" },
            });
        }
    }

    BOOST_AUTO_TEST_CASE( EmptyParts )
    {
        // a letter that is made up of others, one of which has no outline; its own outline is next to that one's place in the font
        const Part stem = { 1, 0, 0, kOffsets }, empty = { 2, 0, 0, kOffsets }, moved = { 1, 2, 0, kOffsets };
        struct { const char *name; std::vector<Part> parts; const char *expected; } table[] = {
            { "the empty one last",         { stem, empty }, "#|#" },
            { "the empty one first",        { empty, stem }, "#|#" },
            { "in the middle",              { stem, empty, moved }, "#.#|#.#" },
            { "nothing else",               { empty }, "" },
        };
        for (const auto& row : table)
            for (bool longLocations : { false, true })
            {
                Font font;
                font.longLocations = longLocations;
                font.glyphs = { Glyph(4, std::vector<Box>{ { 1, 0, 3, 1 } }), Glyph(3, std::vector<Box>{ { 1, 0, 2, 2 } }), Glyph(3), Glyph(3, row.parts) };
                font.encodings = { { 3, 1, 4, { { 'I', 1 }, { 'a', 3 } } } };
                BOOST_TEST_CONTEXT(row.name)
                {
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("a")), row.expected);
                    // a part can itself be made up of others
                    font.glyphs.push_back(Glyph(3, std::vector<Part>{ { 3, 0, 0, kOffsets }, { 2, 0, 0, kOffsets } }));
                    font.encodings[0].glyphs['b'] = 4;
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("b")), row.expected);
                }
            }
    }

    BOOST_AUTO_TEST_CASE( LeftEdge )
    {
        // A letter whose left side is a flat curve from (2, 0) to (2, 2). The point between them that shapes it is further left than the curve ever
        // gets, and the font does not count it, neither in the letter's left edge nor in its left side bearing.
        const Outline bulge = { { 20, 0, true }, { 11, 10, false }, { 20, 20, true }, { 40, 20, true }, { 40, 0, true } };
        Font font = Letters();
        font.glyphs.push_back(Glyph(5, std::vector<Outline>{ bulge }, 1));
        font.glyphs.push_back(Glyph(5, std::vector<Part>{ { kLast + 1, 0, 0, kOffsets } }));
        font.glyphs.back().hidden = 1;
        font.encodings[0].glyphs['B'] = kLast + 1;
        font.encodings[0].glyphs['b'] = kLast + 2;
        for (const char *letter : { "B", "b" })
            BOOST_TEST_CONTEXT((letter == std::string("B") ? "a letter with an outline" : "a letter made up of others"))
            {
                const std::string l = letter;
                CheckAll(font.Make(), {
                    { "alone",                  Text(letter), "##|##" },
                    { "behind another",         Text(("I" + l).c_str()), "#...##|#...##" },
                    { "in front of another",    Text((l + "I").c_str()), "##..#|##..#" },
                    { "twice",                  Text((l + l).c_str()), "##...##|##...##" },
                });
            }
    }

    BOOST_AUTO_TEST_CASE( MissingCharacters )
    {
        // glyph 0 stands for every character that a font does not have
        // changes.txt: "A `text` object with a character above U+00FF that the font does not have no longer gives a wrong glyph ..."
        const char *missing = "###|#.#";
        for (int format : { 0, 4, 6 })
        {
            Font font = Letters();
            font.encodings[0] = { format == 0 ? 1 : 3, format == 0 ? 0 : 1, format, { { 'I', kStem }, { '_', kBar } } };
            const Bytes file = font.Make();
            BOOST_TEST_CONTEXT("format " << format)
                for (bool ascii : { false, true })
                {
                    CheckAll(file, {
                        { "in the font",            Text("I"), "#|#" },
                        { "another one",            Text("_"), "###" },
                        { "between the two",        Text("Q"), missing },
                        { "before the first",       Text("!"), missing },
                        { "behind the last",        Text("z"), missing },
                        { "the last one of 256",    { 0xFF }, missing },
                        { "the first one after 256", { 0x100 }, missing },
                        { "Greek",                  { 0x3B1 }, missing },
                        { "a dash",                 { 0x2014 }, missing },
                        { "a high one",             { 0xFFFD }, missing },
                        { "between others",         { 'I', 0x3B1, 'I' }, "#..###..#|#..#.#..#" },
                    }, ascii);
                }
        }
    }

    BOOST_AUTO_TEST_CASE( LastOf256 )
    {
        // character 255 is the last one in a table of 256
        Font font = Letters();
        font.encodings = { { 1, 0, 0, { { 0, kLast }, { 'I', kStem }, { 0xFF, kBar } } } };
        BOOST_CHECK_EQUAL(Draw(font.Make(), { 0xFF }, true), "###");
    }

    BOOST_AUTO_TEST_CASE( WrongGlyphNumbers )
    {
        // The fixes' rule: a number of a glyph that the font does not have counts as "not in the font".
        for (int format : { 0, 4, 6 })
            for (int number : { int(kLast) + 1, 100, 255 })
            {
                Font font = Letters();
                font.encodings[0] = { format == 0 ? 1 : 3, format == 0 ? 0 : 1, format, { { 'I', kStem }, { 'x', number } } };
                BOOST_TEST_CONTEXT("format " << format << ", glyph " << number)
                {
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("x")), "###|#.#");
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I")), "#|#");
                }
            }

        // a letter that is made up of others needs all of them
        Font font = Letters();
        font.glyphs[kStemGrave].parts[1].glyph = kLast + 1;
        BOOST_CHECK_EQUAL(Draw(font.Make(), { 0xCC }), "error");
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I")), "#|#");
    }

    BOOST_AUTO_TEST_CASE( SeveralEncodings )
    {
        // The manual, "charset": with `ascii` the Macintosh table is the first choice, otherwise the Unicode ones are.
        Font font = Letters();
        const Encoding macintosh = { 1, 0, 0, { { 'I', kStem } } };
        const Encoding unicode = { 0, 3, 4, { { 'I', kBar } } };
        const Encoding microsoft = { 3, 1, 4, { { 'I', kLast } } };

        font.encodings = { macintosh, microsoft };
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I"), true), "#|#");
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I"), false), "#.#|.#");
        font.encodings = { unicode, macintosh, microsoft };
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I"), true), "#|#");
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I"), false), "###");

        // If the first choice does not have the character, the others are asked. All agree on the characters below 128. Above that, the number means
        // another character in the Macintosh table, so only the Unicode ones are asked, unless there is no other.
        const Encoding few = { 1, 0, 6, { { '1', kStem }, { 0xCC, kLast } } }, more = { 3, 1, 4, { { 'I', kBar }, { 0xCB, kStemGrave } } }, symbols = { 3, 0, 4, { { 0xF000 + 'v', kGrave }, { 0xF0CA, kGrave } } };
        for (const std::vector<Encoding>& all : { std::vector<Encoding>{ few, more, symbols }, std::vector<Encoding>{ more, symbols, few }, std::vector<Encoding>{ symbols, more, few } })
            for (bool ascii : { false, true })
            {
                font.encodings = all;
                CheckAll(font.Make(), {
                    { "in one table",           Text("1"), "#|#" },
                    { "in another one",         Text("I"), "###" },
                    { "in the last one",        Text("v"), "#|.#" },
                    { "one from each, twice",   Text("1Iv1I"), "#......#...#|#..###..#..#..###" },
                    { "nowhere",                Text("Q"), "###|#.#" },
                    { "above 127, in a Unicode table", { 0xCB }, "#|.#||..#|..#" },
                }, ascii);
            }
        font.encodings = { more, few };
        BOOST_CHECK_EQUAL(Draw(font.Make(), { 0xCC }), "###|#.#");
        font.encodings = { few };
        BOOST_CHECK_EQUAL(Draw(font.Make(), { 0xCC }), "#.#|.#");

        // a table without any entries, as in a damaged font, has nothing for any character
        font.encodings = { { 3, 1, 4, { } } };
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("III")), "###..###..###|#.#..#.#..#.#");

        // fonts of symbols have theirs from U+F000 up
        font.encodings = { { 3, 0, 4, { { 0xF000 + 'I', kLast } } } };
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I"), true), "#.#|.#");
    }

    BOOST_AUTO_TEST_CASE( SameGlyphTwice )
    {
        // two characters can share a glyph, and one that is not in the font must not change what the others look like
        Font font = Letters();
        font.encodings[0].glyphs[0x399] = kStem; // a Greek letter that looks like the Latin one
        CheckAll(font.Make(), {
            { "both",                       { 'I', 0x399, 'I' }, "#..#..#|#..#..#" },
            { "a missing one, twice",       { 'Q', 'I', 'Z' }, "###..#..###|#.#..#..#.#" },
        });
    }

    BOOST_AUTO_TEST_CASE( Accents )
    {
        // changes.txt: "Accents of letters in `text` objects are now in the right place in many fonts where they were shifted and cut off"
        // The offsets of the parts of a letter are signed, as single bytes as well as in 16 bits.
        for (int size : { 0, int(kWords) })
            for (int dx : { -4, -2, -1, 0, 1, 3 })
                for (int dy : { -3, -2, 0, 3, 5 })
                {
                    // the letter is a stem at x = 4, so that nothing gets left of the start
                    Font font;
                    font.glyphs = {
                        Glyph(4),
                        Glyph(6, std::vector<Box>{ { 4, 0, 5, 2 } }),
                        Glyph(3, std::vector<Box>{ { 5, 0, 7, 1 } }),
                        Glyph(6, std::vector<Part>{ { 1, 0, 0, kOffsets | size }, { 2, dx, dy, kOffsets | size } }),
                        Glyph(6, std::vector<Part>{ { 2, dx, dy, kOffsets | size }, { 1, 0, 0, kOffsets | size } }),
                        Glyph(6, std::vector<Box>{ { 4, 0, 5, 2 }, { 5 + dx, dy, 7 + dx, dy + 1 } }),
                        Glyph(1),
                    };
                    font.encodings = { { 3, 1, 4, { { 'a', 3 }, { 'b', 4 }, { 'c', 5 } } } };
                    const Bytes file = font.Make();
                    // The same shape once in one piece, and so with one box for each part. Where the two overlap, being in both counts
                    // as outside for all three.
                    const std::string expected = Draw(file, Text("c"));
                    BOOST_TEST_CONTEXT("offset " << dx << ", " << dy << (size ? " in 16 bits" : " in single bytes"))
                    {
                        BOOST_CHECK_EQUAL(Draw(file, Text("a")), expected);
                        BOOST_CHECK_EQUAL(Draw(file, Text("b")), expected);
                    }
                }

        // and once as a picture
        CheckAll(Letters().Make(), {
            { "a letter with a grave accent", { 0xCC }, "#|.#||..#|..#" },
            { "the letter and the accent alone", Text("I`"), "#.#|#..#" },
        });
    }

    BOOST_AUTO_TEST_CASE( TurnedParts )
    {
        // changes.txt: "Some characters in `text` objects, such as arrows and hands in the Wingdings fonts, were turned the wrong way"
        // The parts are an L, and one of twice its size. Only the quarter turns went wrong.
        const int large = 3;
        struct { const char *name; std::vector<Part> parts; const char *expected; } table[] = {
            { "not turned",                  { { 1, 0, 0, kOffsets, {} } },                             "#|#|##" },
            { "a matrix that does nothing",  { { 1, 0, 0, kOffsets | kMatrix, { 1, 0, 0, 1 } } },       "#|#|##" },
            { "half a turn",                 { { 1, 2, 3, kOffsets | kMatrix, { -1, 0, 0, -1 } } },     "##|.#|.#" },
            { "mirrored",                    { { 1, 2, 0, kOffsets | kMatrix, { -1, 0, 0, 1 } } },      ".#|.#|##" },
            { "x and y exchanged",           { { 1, 0, 0, kOffsets | kMatrix, { 0, 1, 1, 0 } } },       "#|###" },
            { "a quarter turn to the left",  { { 1, 3, 0, kOffsets | kMatrix, { 0, 1, -1, 0 } } },      "..#|###" },
            { "a quarter turn to the right", { { 1, 0, 2, kOffsets | kMatrix, { 0, -1, 1, 0 } } },      "###|#" },
            { "turned and scaled",           { { large, 3, 0, kOffsets | kMatrix, { 0, 0.5, -0.5, 0 } } }, "..#|###" },
            { "half as large",               { { large, 0, 0, kOffsets | kScale, { 0.5, 0, 0, 0.5 } } }, "#|#|##" },
            { "half as high",                { { large, 0, 0, kOffsets | kTwoScales, { 1, 0, 0, 0.5 } } }, "##|##|####" },
            { "half as wide",                { { large, 0, 0, kOffsets | kTwoScales, { 0.5, 0, 0, 1 } } }, "#|#|#|#|##|##" },
            // The offset is not scaled along with the part, unless the font asks for it.
            { "scaled, with an offset",      { { 1, 0, 0, kOffsets, {} }, { large, 3, 2, kOffsets | kScale, { 0.5, 0, 0, 0.5 } } }, "...#|...#|#..##|#|##" },
            { "turned, with an offset",      { { 1, 0, 0, kOffsets, {} }, { 1, 6, 2, kOffsets | kMatrix, { 0, 1, -1, 0 } } }, ".....#|#..###|#|##" },
        };
        for (const auto& row : table)
        {
            Font font;
            font.glyphs = { Glyph(4), Glyph(4, std::vector<Box>{ { 0, 0, 1, 3 }, { 1, 0, 2, 1 } }), Glyph(4, row.parts),
                            Glyph(8, std::vector<Box>{ { 0, 0, 2, 6 }, { 2, 0, 4, 2 } }), Glyph(1) };
            font.encodings = { { 3, 1, 4, { { 'L', 1 }, { 'a', 2 } } } };
            BOOST_TEST_CONTEXT(row.name)
                BOOST_CHECK_EQUAL(Draw(font.Make(), Text("a")), row.expected);
        }
    }

    BOOST_AUTO_TEST_CASE( StraightCurves )
    {
        // A curve is given by its two ends and a point between them that shapes it. If that point is halfway between the ends in height, or
        // in width, the curve is an even slope there. Here it is halfway in both, so each letter must be the same as one with plain corners.
        int seen = 0;
        for (int bottom : { -3, 0, 1, 2, 3, 5 })
            for (int height : { 1, 2, 3, 4, 6 })
                for (int width : { 1, 2, 3 })
                {
                    const std::vector<Box> boxes = { { 1, bottom, 1 + width, bottom + height }, { 2 + width, bottom, 3 + width, bottom + 1 } };
                    Font font;
                    font.glyphs = { Glyph(4), Glyph(8, boxes), Glyph(8, boxes, true), Glyph(1) };
                    font.encodings = { { 3, 1, 4, { { 'c', 1 }, { 'o', 2 } } } };
                    const Bytes file = font.Make();
                    BOOST_TEST_CONTEXT(width << " wide, " << height << " high, from " << bottom)
                        seen += CheckSameShape(file, "c", "o", { 1, bottom, 3 + width, bottom + height });
                }
        BOOST_CHECK_GT(seen, 10000);
    }

    BOOST_AUTO_TEST_CASE( StartOfAnOutline )
    {
        // An outline is closed, so it doesn't matter with which of its points it starts, or whether that one lies on it. Between two points
        // that only shape a curve there is one on the outline, halfway, which the font need not give.
        const Outline full = { { 10, 30, true }, { 10, 60, false }, { 40, 60, true }, { 70, 60, false }, { 70, 30, true }, { 70, 0, false }, { 40, 0, true }, { 10, 0, false } };
        const Outline brief = { { 10, 60, false }, { 70, 60, false }, { 70, 0, false }, { 10, 0, false } };
        const Outline drop = { { 10, 0, true }, { 10, 60, false }, { 70, 60, false }, { 70, 0, true } };
        const Outline dropInFull = { { 10, 0, true }, { 10, 60, false }, { 40, 60, true }, { 70, 60, false }, { 70, 0, true } };
        const struct { const char *name; Outline same, reference; } shapes[] = {
            { "every second point on the outline", full, full }, { "no point on the outline", brief, full }, { "two points on the outline", drop, dropInFull } };
        for (const auto& shape : shapes)
            for (size_t first = 0; first < shape.same.size(); ++first)
            {
                Outline turned = shape.same;
                std::rotate(turned.begin(), turned.begin() + first, turned.end());
                Font font;
                font.glyphs = { Glyph(4), Glyph(8, std::vector<Outline>{ shape.reference }), Glyph(8, std::vector<Outline>{ turned }), Glyph(1) };
                font.encodings = { { 3, 1, 4, { { 'c', 1 }, { 'o', 2 } } } };
                const Bytes file = font.Make();
                BOOST_TEST_CONTEXT(shape.name << ", starting with point " << first)
                {
                    BOOST_CHECK_GT(CheckSameShape(file, "c", "o", { 1, 0, 7, 6 }), 100);
                    if (&shape != &shapes[2])
                        BOOST_CHECK_EQUAL(Draw(file, Text("o")), ".####|######|######|######|######|.####");
                }
            }
    }

    BOOST_AUTO_TEST_CASE( JointsOfOutlines )
    {
        // Where a line goes through the very point at which two pieces of an outline meet, it must be counted for one of them. So what is found
        // there must be what is found a little to one side of it, or to the other.
        unsigned random = 1;
        const auto number = [&random](int below) { random = random * 1103515245u + 12345u; return int((random >> 16) % unsigned(below)); };
        int points = 0, rays = 0, wrongPoints = 0, wrongRays = 0;
        for (int shape = 0; shape < 150; ++shape)
        {
            Outline outline = { { 0, 0, true } };
            while (outline.size() < 9)
                outline.push_back({ number(80), number(80), number(3) == 0 });
            Font font;
            font.glyphs = { Glyph(4), Glyph(8, std::vector<Outline>{ outline }), Glyph(1) };
            font.encodings = { { 3, 1, 4, { { 'c', 1 } } } };
            const TextObject text(font.Make(), Text("c"));
            BOOST_REQUIRE(text.object != nullptr);
            const auto inside = [&text](double x, double y) { return text.Letters()[0]->Inside(Vector3d(x, y, kDepth / 2), nullptr); };

            for (size_t i = 0; i < outline.size(); ++i)
            {
                const Point& p = outline[i], & q = outline[(i + 1) % outline.size()];
                if (!p.on && q.on)
                    continue;
                const bool halfway = !p.on;     // the point in the middle, which the font need not give
                const double jointX = halfway ? 0.5 * (double(p.x) / kUnitsPerEm + double(q.x) / kUnitsPerEm) : double(p.x) / kUnitsPerEm;
                const double jointY = halfway ? 0.5 * (double(p.y) / kUnitsPerEm + double(q.y) / kUnitsPerEm) : double(p.y) / kUnitsPerEm;
                for (int x = -3; x < 20; ++x)
                {
                    const double at = 0.0417 * x + 0.00131;
                    const bool found = inside(at, jointY);
                    ++points;
                    wrongPoints += (found != inside(at, jointY - 1e-7)) && (found != inside(at, jointY + 1e-7));
                }
                for (int turn = 0; turn < 12; ++turn)
                {
                    const Vector3d direction = (turn == 0) ? Vector3d(1.0, 0.0, 0.0) : (turn == 1) ? Vector3d(0.0, 1.0, 0.0) : Vector3d(std::cos(0.5 * turn), std::sin(0.5 * turn), 0.0);
                    const Vector3d start = Vector3d(jointX, jointY, kDepth / 2) - direction * 2.0, aside(-1e-7 * direction.y(), 1e-7 * direction.x(), 0.0);
                    // (along the tangent of a curve, a ray can meet it three times at nearly the same place, and once next to it)
                    const auto among = [](const std::vector<double>& a, const std::vector<double>& b) {
                        return std::all_of(a.begin(), a.end(), [&b](double x) { return std::any_of(b.begin(), b.end(), [x](double y) { return std::fabs(x - y) < 2e-3; }); }); };
                    const auto same = [&](const Vector3d& other) {
                        const std::vector<double> a = Surfaces(text, start, direction), b = Surfaces(text, other, direction);
                        return (a.size() % 2 == 0) && (b.size() % 2 == 0) && among(a, b) && among(b, a); };
                    ++rays;
                    wrongRays += !same(start - aside) && !same(start + aside);
                }
            }
        }
        BOOST_CHECK_GT(points, 20000);
        BOOST_CHECK_GT(rays, 10000);
        BOOST_CHECK_EQUAL(wrongPoints, 0);
        BOOST_CHECK_EQUAL(wrongRays, 0);
    }

    BOOST_AUTO_TEST_CASE( LargeAndSmallLetters )
    {
        // The size of a letter must not matter for what a ray meets of it.
        const Outline round = { { 0, 30, true }, { 0, 60, false }, { 30, 60, true }, { 60, 60, true }, { 60, 0, true }, { 30, 0, true }, { 0, 0, false } };
        Font font;
        font.glyphs = { Glyph(4), Glyph(8, std::vector<Outline>{ round }), Glyph(1) };
        font.encodings = { { 3, 1, 4, { { 'c', 1 } } } };
        const Bytes file = font.Make();
        const TextObject usual(file, Text("c"));
        for (double size : { 1e-4, 1e-2, 1e2, 1e3, 1e4, 1e5, 1e6 })
        {
            const TextObject scaled(file, Text("c"));
            TRANSFORM transform;
            Compute_Scaling_Transform(&transform, Vector3d(size, size, size));
            Transform_Object(scaled.object.get(), &transform);
            int seen = 0, wrong = 0;
            for (int i = 0; i < 200; ++i)
            {
                const Vector3d direction(std::cos(0.37 * i), std::sin(0.37 * i), 0.1 * (i % 5)), start = Vector3d(0.31 + 0.001 * i, 0.29, 0.21) - direction * 3.0;
                // The ray is as long as the letter is large, so that the depths are the same.
                const std::vector<double> expected = Surfaces(usual, start, direction), found = Surfaces(scaled, start * size, direction * size);
                bool same = (found.size() == expected.size());
                for (size_t n = 0; same && (n < found.size()); ++n)
                    same = std::fabs(found[n] - expected[n]) < 1e-6;
                wrong += !same;
                // The same with a ray of the usual kind, which has the length 1.
                const std::vector<double> usualRay = Surfaces(scaled, start * size, direction);
                wrong += (usualRay.size() != expected.size());
                seen += int(expected.size());
            }
            BOOST_CHECK_GT(seen, 300);
            BOOST_CHECK_MESSAGE(wrong == 0, wrong << " of 400 rays at the size " << size);
        }
    }

    BOOST_AUTO_TEST_CASE( OverlappingOutlines )
    {
        // In a TrueType font, a point is inside a letter if the outlines go round it a number of times other than zero, with those in the
        // other direction counted as negative. So parts that overlap are filled, and an outline makes a hole only if it goes the other way.
        const auto box = [](int x0, int y0, int x1, int y1) {
            return Outline{ { x0 * kCell, y0 * kCell, true }, { x0 * kCell, y1 * kCell, true }, { x1 * kCell, y1 * kCell, true }, { x1 * kCell, y0 * kCell, true } }; };
        const auto backwards = [](Outline o) { std::reverse(o.begin(), o.end()); return o; };
        const auto corners = [](const std::vector<std::pair<int, int>>& cells) {
            Outline o;
            for (const std::pair<int, int>& c : cells)
                o.push_back({ c.first * kCell, c.second * kCell, true });
            return o; };

        const Outline plus = corners({ { 0, 1 }, { 0, 2 }, { 1, 2 }, { 1, 3 }, { 2, 3 }, { 2, 2 }, { 3, 2 }, { 3, 1 }, { 2, 1 }, { 2, 0 }, { 1, 0 }, { 1, 1 } });
        const Outline letterE = corners({ { 0, 0 }, { 0, 5 }, { 3, 5 }, { 3, 4 }, { 1, 4 }, { 1, 3 }, { 3, 3 }, { 3, 2 }, { 1, 2 }, { 1, 1 }, { 3, 1 }, { 3, 0 } });
        const Outline round = { { 10, 30, true }, { 10, 60, false }, { 40, 60, true }, { 70, 60, false }, { 70, 30, true }, { 70, 0, false }, { 40, 0, true }, { 10, 0, false } };
        const Outline halfRound = { { 10, 30, true }, { 10, 60, false }, { 40, 60, true }, { 70, 60, true }, { 70, 0, true }, { 40, 0, true }, { 10, 0, false } };
        const struct { const char *name; std::vector<Outline> parts, reference; Box area; const char *expected; } table[] = {
            { "a plus of two strokes",          { box(0, 1, 3, 2), box(1, 0, 2, 3) }, { plus }, { 0, 0, 3, 3 }, ".#|###|.#" },
            { "both strokes the other way",     { backwards(box(0, 1, 3, 2)), backwards(box(1, 0, 2, 3)) }, { plus }, { 0, 0, 3, 3 }, ".#|###|.#" },
            { "an E of four strokes",           { box(0, 0, 1, 5), box(0, 4, 3, 5), box(0, 2, 3, 3), box(0, 0, 3, 1) }, { letterE }, { 0, 0, 3, 5 }, "###|#|###|#|###" },
            { "three strokes at one place",     { box(0, 1, 3, 2), box(1, 0, 2, 3), box(1, 1, 3, 2) }, { plus }, { 0, 0, 3, 3 }, ".#|###|.#" },
            { "one within the other",           { box(0, 0, 3, 3), box(1, 1, 2, 2) }, { box(0, 0, 3, 3) }, { 0, 0, 3, 3 }, "###|###|###" },
            { "the same one twice",             { box(0, 0, 3, 3), box(0, 0, 3, 3) }, { box(0, 0, 3, 3) }, { 0, 0, 3, 3 }, "###|###|###" },
            { "one that crosses itself",        { corners({ { 0, 0 }, { 0, 2 }, { 2, 2 }, { 2, 1 }, { 1, 1 }, { 1, 3 }, { 3, 3 }, { 3, 0 } }) },
                                                { corners({ { 0, 0 }, { 0, 2 }, { 1, 2 }, { 1, 3 }, { 3, 3 }, { 3, 0 } }) }, { 0, 0, 3, 3 }, ".##|###|###" },
            { "a stroke within a round one",    { round, box(2, 2, 6, 4) }, { round }, { 1, 0, 7, 6 }, ".####|######|######|######|######|.####" },
            { "a round one and a stroke",       { round, box(4, 0, 7, 6) }, { halfRound }, { 1, 0, 7, 6 }, ".#####|######|######|######|######|.#####" },
            { "two round ones at one place",    { round, round }, { round }, { 1, 0, 7, 6 }, ".####|######|######|######|######|.####" },
            { "two that touch",                 { box(0, 0, 2, 3), box(2, 0, 3, 3) }, { box(0, 0, 3, 3) }, { 0, 0, 3, 3 }, "###|###|###" },
            { "two that touch, the other way",  { backwards(box(2, 0, 3, 3)), backwards(box(0, 0, 2, 3)) }, { box(0, 0, 3, 3) }, { 0, 0, 3, 3 }, "###|###|###" },
            { "two that touch on a slope",      { corners({ { 0, 0 }, { 0, 3 }, { 3, 3 } }), corners({ { 0, 0 }, { 3, 3 }, { 3, 0 } }) }, { box(0, 0, 3, 3) }, { 0, 0, 3, 3 }, "###|###|###" },
            // these were right before
            { "a hole",                         { box(0, 0, 3, 3), backwards(box(1, 1, 2, 2)) }, { box(0, 0, 3, 3), backwards(box(1, 1, 2, 2)) }, { 0, 0, 3, 3 }, "###|#.#|###" },
            { "a hole, the other way",          { backwards(box(0, 0, 3, 3)), box(1, 1, 2, 2) }, { box(0, 0, 3, 3), backwards(box(1, 1, 2, 2)) }, { 0, 0, 3, 3 }, "###|#.#|###" },
            { "something in a hole",            { box(0, 0, 5, 5), backwards(box(1, 1, 4, 4)), box(2, 2, 3, 3) }, { box(0, 0, 5, 5), backwards(box(1, 1, 4, 4)), box(2, 2, 3, 3) }, { 0, 0, 5, 5 },
                                                "#####|#...#|#.#.#|#...#|#####" },
            { "apart",                          { box(0, 0, 1, 3), box(2, 0, 3, 3) }, { box(0, 0, 1, 3), box(2, 0, 3, 3) }, { 0, 0, 3, 3 }, "#.#|#.#|#.#" },
        };
        for (const auto& row : table)
        {
            Font font;
            font.glyphs = { Glyph(4), Glyph(8, row.reference), Glyph(8, row.parts), Glyph(1) };
            font.encodings = { { 3, 1, 4, { { 'c', 1 }, { 'o', 2 } } } };
            const Bytes file = font.Make();
            BOOST_TEST_CONTEXT(row.name)
            {
                BOOST_CHECK_EQUAL(Draw(file, Text("o")), row.expected);
                BOOST_CHECK_GT(CheckSameShape(file, "c", "o", row.area), 100);
            }
        }

        // The same with parts from other letters, as in an A with a ring that reaches into it.
        Font font;
        font.glyphs = { Glyph(4), Glyph(8, std::vector<Outline>{ plus }), Glyph(8, std::vector<Box>{ { 0, 0, 1, 3 } }), Glyph(8, std::vector<Box>{ { 0, 0, 3, 1 } }),
                        Glyph(8, std::vector<Part>{ { 2, 1, 0, kOffsets, {} }, { 3, 0, 1, kOffsets, {} } }), Glyph(1) };
        font.encodings = { { 3, 1, 4, { { 'c', 1 }, { 'o', 4 } } } };
        CheckSameShape(font.Make(), "c", "o", { 0, 0, 3, 3 });
    }

    BOOST_AUTO_TEST_CASE( AccentsAndSpacing )
    {
        // changes.txt: "such letters are spaced evenly"
        // What a letter is made of must not matter for its place. Each accented letter is drawn between two stems, and then
        // the same shape in one piece.
        for (int left : { 0, 1, 2, 4 })         // empty cells on the left of the letter
            for (int accentLeft : { -1, 0, 1, 3 })
                for (int flags : { 0, int(kUseMetrics) })
                {
                    if (left + accentLeft < 0)
                        continue;
                    Font font;
                    font.glyphs = {
                        Glyph(4),
                        Glyph(3, std::vector<Box>{ { 1, 0, 2, 2 } }),
                        Glyph(8, std::vector<Box>{ { left, 0, left + 2, 1 } }),
                        Glyph(4, std::vector<Box>{ { 0, 0, 1, 1 } }),
                        Glyph(8, std::vector<Part>{ { 2, 0, 0, kOffsets | flags }, { 3, left + accentLeft, 3, kOffsets } }),
                        Glyph(8, std::vector<Box>{ { left, 0, left + 2, 1 }, { left + accentLeft, 3, left + accentLeft + 1, 4 } }),
                        Glyph(1),
                    };
                    font.encodings = { { 3, 1, 4, { { 'I', 1 }, { 'a', 4 }, { 'c', 5 } } } };
                    const Bytes file = font.Make();
                    BOOST_TEST_CONTEXT("letter at " << left << ", accent " << accentLeft << (flags ? ", with the letter's width" : ""))
                    {
                        BOOST_CHECK_EQUAL(Draw(file, Text("IaI")), Draw(file, Text("IcI")));
                        BOOST_CHECK_EQUAL(Draw(file, Text("aI")), Draw(file, Text("cI")));
                        BOOST_CHECK_EQUAL(Draw(file, Text("aaI")), Draw(file, Text("ccI")));
                    }
                }

        CheckAll(Letters().Make(), {
            // the stems stand as evenly as in "III"
            { "between two letters",        { 'I', 0xCC, 'I' }, ".#|..#||#..#..#|#..#..#" },
            { "as the first letter",        { 0xCC, 'I' }, "#|.#||..#..#|..#..#" },
            { "twice",                      { 0xCC, 0xCC }, "#..#|.#..#||..#..#|..#..#" },
        });
    }

    BOOST_AUTO_TEST_CASE( Widths )
    {
        // a font can give a width for the first glyphs only; that of the last one of these then holds for all others
        Font font = Letters();
        for (Glyph& g : font.glyphs)
            g.advance = 6;
        const Bytes all = font.Make();
        for (int widths : { 1, 2, int(kLast) })
        {
            font.widths = widths;
            BOOST_CHECK_EQUAL(Draw(font.Make(), { 'I', '_', 0xCC, 9, 'I', 'v' }), Draw(all, { 'I', '_', 0xCC, 9, 'I', 'v' }));
        }
        BOOST_CHECK_EQUAL(Draw(all, Text("I_v")), "#...........#.#|#.....###....#");

        // more widths than there are glyphs: the surplus means nothing
        for (int widths : { int(kLast) + 1, int(kLast) + 2, int(kLast) + 5, 1000, 65535 })
        {
            font.widths = widths;
            BOOST_CHECK_EQUAL(Draw(font.Make(), { 'I', '_', 0xCC, 9, 'I', 'v' }), Draw(all, { 'I', '_', 0xCC, 9, 'I', 'v' }));
        }
    }

    BOOST_AUTO_TEST_CASE( Kerning )
    {
        Font font = Letters();
        font.kerning = { { kStem, kBar, -1 }, { kBar, kLast, 2 }, { kBar, kStemGrave, 1 } };
        CheckAll(font.Make(), {
            { "closer",                     Text("I_I"), "#......#|#.###..#" },
            { "farther apart",              Text("_v"), ".......#.#|###.....#" },
            { "a letter with an accent",    { '_', 0xCC }, "....#|.....#||......#|###...#" },
            { "a pair without an entry",    Text("II"), "#..#|#..#" },
            { "the other way round",        Text("_I"), ".....#|###..#" },
        });

        // A letter that has its width from one of its parts still has pairs of its own.
        const Characters text = { '_', 0xCC };
        font.glyphs[kStemGrave].parts[0].flags |= kUseMetrics;
        CheckAll(font.Make(), { { "a letter with the width of a part", text, "....#|.....#||......#|###...#" } });
        font.kerning = { { kBar, kStem, -1 }, { kBar, kStemGrave, 1 } };
        CheckAll(font.Make(), { { "both have a pair", text, "....#|.....#||......#|###...#" }, { "the part alone", Text("_I"), "....#|###.#" } });
        font.kerning = { { kBar, kStem, -1 } };
        CheckAll(font.Make(), { { "only the part has a pair", text, "...#|....#||.....#|###..#" } });

        // The pairs should be sorted by their first letter, but in some fonts they are not.
        font = Letters();
        font.kerning = { { kLast, kStem, 1 }, { kBar, kLast, 2 }, { kStem, kBar, -1 }, { kSpace, kStem, 1 } };
        CheckAll(font.Make(), {
            { "the first in the list",      Text("vI"), "#.#...#|.#....#" },
            { "the second",                 Text("_v"), ".......#.#|###.....#" },
            { "the third",                  Text("I_I"), "#......#|#.###..#" },
        });

        // A font can have a second list of pairs, for text that runs downwards. It must not matter here.
        font = Letters();
        font.kerning = { { kStem, kBar, -1 } };
        font.verticalKerning = { { kStem, kBar, 3 }, { kBar, kStem, 4 } };
        for (bool verticalFirst : { false, true })
        {
            font.verticalFirst = verticalFirst;
            CheckAll(font.Make(), { { verticalFirst ? "the other list comes first" : "the other list comes last", Text("I_I"), "#......#|#.###..#" } });
        }
    }

    BOOST_AUTO_TEST_CASE( ExtraGap )
    {
        // the offset of a text object comes between any two letters
        BOOST_CHECK_EQUAL(Draw(Letters().Make(), Text("I_I"), false, 2.0 * kCell / kUnitsPerEm), "#...........#|#....###....#");
        BOOST_CHECK_EQUAL(Draw(Letters().Make(), { 'I', 0xCC, 'I' }, false, 2.0 * kCell / kUnitsPerEm), "...#|....#||#....#....#|#....#....#");
    }

    BOOST_AUTO_TEST_CASE( DamagedOutlines )
    {
        // The number of the last point of each outline must not be less than that of the one before, and there cannot be 65,536 points.
        // Such a letter cannot be drawn, but the others of the font can.
        const std::vector<Box> two = { { 0, 0, 1, 3 }, { 2, 0, 3, 3 } };
        for (const std::vector<int>& ends : std::vector<std::vector<int>>{ { 7, 3 }, { 3, 2 }, { 3, 0 }, { 7, 0 }, { 3, 65535 }, { 65535, 7 }, { 65535, 65535 }, { 65534, 3 } })
        {
            Font font = Letters();
            font.glyphs[kBar] = Glyph(4, two);
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "#.#|#.#|#.#");
            font.glyphs[kBar].ends = ends;
            BOOST_TEST_CONTEXT("last points " << ends[0] << " and " << ends[1])
            {
                BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "error");
                BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I_")), "error");
                BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I")), "#|#");
            }
        }
        Font font = Letters();
        font.glyphs[kBar] = Glyph(4, std::vector<Box>{ { 0, 0, 1, 3 } });
        font.glyphs[kBar].ends = { 65535 };
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "error");

        // An outline without points does no harm, wherever it is.
        const Outline left = { { 0, 0, true }, { 0, 30, true }, { 10, 30, true }, { 10, 0, true } }, right = { { 20, 0, true }, { 20, 30, true }, { 30, 30, true }, { 30, 0, true } };
        for (const std::vector<Outline>& outlines : std::vector<std::vector<Outline>>{ { left, {}, right }, { left, right, {} }, { left, {}, {}, right, {}, {} } })
        {
            font.glyphs[kBar] = Glyph(4, outlines);
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_I")), "#.#|#.#..#|#.#..#");
        }
    }

    BOOST_AUTO_TEST_CASE( TooManyPoints )
    {
        // The parts of a letter can have more points or outlines together than there can be in one glyph.
        const auto letter = [](int parts, const Glyph& part) {
            Font font = Letters();
            font.glyphs[kBar] = Glyph(8, std::vector<Part>(parts, Part{ kGrave, 0, 0, kOffsets, {} }));
            font.glyphs[kGrave] = part;
            return font.Make(); };
        const Glyph points(8, std::vector<Box>(750, Box{ 0, 0, 2, 1 }));                            // 3,000 points, 750 outlines
        const Glyph outlines(8, std::vector<Outline>(3000, Outline{ { 0, 0, true } }));             // 3,000 of each
        BOOST_CHECK_EQUAL(Draw(letter(1, points), Text("_I")), ".........#|##.......#");
        BOOST_CHECK_EQUAL(Draw(letter(21, points), Text("_I")), ".........#|##.......#");             // 63,000 points
        for (int parts : { 22, 23, 44, 60 })
            BOOST_CHECK_EQUAL(Draw(letter(parts, points), Text("_I")), "error");
        BOOST_CHECK_EQUAL(Draw(letter(10, outlines), Text("_I")), ".........#|.........#");           // 30,000 outlines
        for (int parts : { 11, 21, 22, 30 })
            BOOST_CHECK_EQUAL(Draw(letter(parts, outlines), Text("_I")), "error");
        BOOST_CHECK_EQUAL(Draw(letter(60, points), Text("I")), "#|#");
    }

    BOOST_AUTO_TEST_CASE( PartsOfParts )
    {
        // A part of a letter may have parts itself.
        const auto with = [](int glyph, int times) { return Glyph(4, std::vector<Part>(times, Part{ glyph, 0, 0, kOffsets, {} })); };
        for (int depth : { 1, 2, 5, 20 })
        {
            Font font = Letters();
            font.glyphs[kGrave] = Glyph(4, std::vector<Box>{ { 0, 0, 1, 2 } });
            for (int i = 0; i < depth; ++i)
                font.glyphs.push_back(with((i == 0) ? int(kGrave) : int(kLast) + i, 1));
            font.glyphs[kBar] = with(kLast + depth, 1);
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_I")), "#....#|#....#");
        }

        // It cannot be a part of itself, though, neither directly nor by way of others.
        for (int length : { 1, 2, 3, 50 })
            for (int times : { 1, 2 })
            {
                Font font = Letters();
                font.glyphs[kBar] = with((length == 1) ? int(kBar) : int(kLast) + 1, times);
                for (int i = 1; i < length; ++i)
                    font.glyphs.push_back(with((i + 1 == length) ? int(kBar) : int(kLast) + i + 1, times));
                BOOST_TEST_CONTEXT("a ring of " << length << ", each " << times << " times")
                {
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "error");
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I_")), "error");
                    BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I")), "#|#");
                }
            }

        // Without a ring there is an end, but it can be out of reach: here the last glyph would be read 2 to the power of 40 times.
        for (int last : { int(kSpace), int(kStem) })
        {
            Font font = Letters();
            for (int i = 0; i < 40; ++i)
                font.glyphs.push_back(with((i == 0) ? last : int(kLast) + i, 2));
            font.glyphs[kBar] = with(kLast + 40, 1);
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "error");
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text("I")), "#|#");
        }

        // ... or too deep.
        Font font = Letters();
        for (int i = 0; i < 30000; ++i)
            font.glyphs.push_back(with((i == 0) ? int(kStem) : int(kLast) + i, 1));
        font.glyphs[kBar] = with(kLast + 30000, 1);
        font.longLocations = true;
        BOOST_CHECK_EQUAL(Draw(font.Make(), Text("_")), "error");
    }

    BOOST_AUTO_TEST_CASE( FarAwayParts )
    {
        // An offset, or an offset of an offset, can put a part of a letter where the numbers of a font don't reach. Nothing can be said about
        // that part, but the others must be in their places.
        Font font = Letters();
        font.glyphs[kGrave] = Glyph(4, std::vector<Box>{ { 100, 0, 101, 2 } });
        const std::vector<double> stem = Surfaces(TextObject(font.Make(), Text("I")), Vector3d(-1.0, 0.11, 0.41), Vector3d(1.0, 0.0, 0.0));
        BOOST_REQUIRE_EQUAL(stem.size(), 2);
        for (int far : { 100, 3000, 3150, 3176, 3177, 3200, 3270 })
        {
            const Glyph letter(4, std::vector<Part>{ { kStem, 0, 0, kOffsets | kWords, {} }, { kGrave, far, 0, kOffsets | kWords, {} } });
            font.glyphs[kBar] = letter;
            const std::vector<double> found = Surfaces(TextObject(font.Make(), Text("_")), Vector3d(-1.0, 0.11, 0.41), Vector3d(1.0, 0.0, 0.0));
            BOOST_TEST_CONTEXT("a part " << far << " cells away")
            {
                BOOST_REQUIRE_GE(found.size(), 2);
                BOOST_CHECK_SMALL(found[0] - stem[0], 1e-9);
                BOOST_CHECK_SMALL(found[1] - stem[1], 1e-9);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( UnitsPerEm )
    {
        // How large the letters are depends on a number in the font. It is 16 to 16384 by the standard, but others work, too. With 0 there is no size.
        Font font = Letters();
        font.glyphs[kBar] = Glyph(4, std::vector<Part>{ { kStem, 0, 0, kOffsets, {} } });
        const Vector3d origin(-1.0, 0.0011, 0.41), direction(1.0, 0.0, 0.0);
        for (const char *text : { "I", "_" })
        {
            font.unitsPerEm = kUnitsPerEm;
            const std::vector<double> usual = Surfaces(TextObject(font.Make(), Text(text)), origin, direction);
            BOOST_REQUIRE_EQUAL(usual.size(), 2);
            for (int units : { 1, 15, 16, 64, 1000, 16384, 16385, 65535 })
            {
                font.unitsPerEm = units;
                const double size = double(kUnitsPerEm) / units;
                const std::vector<double> found = Surfaces(TextObject(font.Make(), Text(text)), Vector3d(-1.0, 0.0011 * size, 0.41), direction);
                BOOST_TEST_CONTEXT(units << " units, letter " << text)
                {
                    BOOST_REQUIRE_EQUAL(found.size(), 2);
                    for (int i = 0; i < 2; ++i)
                        BOOST_CHECK_CLOSE_FRACTION(found[i] - 1.0, (usual[i] - 1.0) * size, 1e-6);
                }
            }
            font.unitsPerEm = 0;
            BOOST_CHECK_EQUAL(Draw(font.Make(), Text(text)), "error");
        }
    }

    BOOST_AUTO_TEST_CASE( CutShort )
    {
        // Cut anywhere, a font is either refused, or what is needed of it is there and gives the right picture.
        for (bool longLocations : { false, true })
        {
            Font font = Letters();
            font.longLocations = longLocations;
            font.kerning = { { kStem, kBar, -1 } };
            const Bytes file = font.Make();
            const Characters text = { 'I', 0xCC, 9, 'v', '_' };
            const std::string whole = Draw(file, text);
            BOOST_REQUIRE_NE(whole, "error");
            for (size_t length = 0; length < file.size(); ++length)
            {
                const std::string drawn = Draw(file.substr(0, length), text);
                BOOST_TEST_CONTEXT("cut after " << length << " of " << file.size() << " bytes")
                    BOOST_CHECK_MESSAGE((drawn == "error") || (drawn == whole), drawn);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( RefusedFonts )
    {
        // If a font is refused, its file is closed. (A leak checker sees the same about what was read of it.)
        Font font = Letters();
        font.kerning = { { kStem, kBar, -1 } };
        const Bytes file = font.Make();
        std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
        std::copy(file.begin(), file.end(), data.get());
        int open = 0, refused = 0;
        const auto read = [&](const Bytes& file) {
            try
            {
                const TrueTypeFont font(UCS2String(), new CountedStream(data.get(), file.size(), open), kStringEncoding_UTF8);
                BOOST_CHECK_EQUAL(open, 1);
            }
            catch (const pov_base::Exception&) { ++refused; } };
        read(file);
        BOOST_CHECK_EQUAL(open, 0);
        BOOST_CHECK_EQUAL(refused, 0);
        for (size_t length = 0; length < file.size(); ++length)
            read(file.substr(0, length));
        BOOST_CHECK_EQUAL(open, 0);
        BOOST_CHECK_GT(refused, 100);
    }

BOOST_AUTO_TEST_SUITE_END()
