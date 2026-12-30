//******************************************************************************
///
/// @file parser/parsertypes.h
///
/// Essential types and forward declarations used throughout the parser.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2019 Persistence of Vision Raytracer Pty. Ltd.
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

#ifndef POVRAY_PARSER_PARSERTYPES_H
#define POVRAY_PARSER_PARSERTYPES_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "parser/configparser.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <algorithm>
#include <memory>
#include <type_traits>
#include <vector>

// POV-Ray header files (base module)
#include "base/fileinputoutput_fwd.h"
#include "base/messenger.h"
#include "base/stringtypes.h"

// POV-Ray header files (core module)
#include "core/coretypes.h"

// POV-Ray header files (parser module)
//  (none at the moment)

namespace pov_parser
{

using namespace pov_base;

enum TokenId : int;

//------------------------------------------------------------------------------

using StreamPtr = std::shared_ptr<pov_base::IStream>;
using ConstStreamPtr = std::shared_ptr<const pov_base::IStream>;

//------------------------------------------------------------------------------

struct LexemePosition : pov::SourcePosition
{
    LexemePosition();
    bool operator==(const LexemePosition& o) const;
    bool operator!=(const LexemePosition& o) const { return !(*this == o); }
    POV_OFF_T operator-(const LexemePosition& o) const;
};

//------------------------------------------------------------------------------

/// Error detected by the _scanner_ or _raw tokenizer_ stage of the parser.
///
/// This type serves as the base class for all exceptions thrown by @ref Scanner
/// or @ref RawTokenizer, indicating a malformed scene file.
///
/// Exceptions of this type carry information about the location of the error
/// (file name, binary offset, line and column), exposed as public data members.
/// For convenience, access to this information is also provided via the
/// @ref MessageContext interface.
///
struct TokenizerException : std::exception, MessageContext
{
    /// Name of the stream in which the error was encountered.
    UCS2String offendingStreamName;

    /// Location at which the error was encountered.
    LexemePosition offendingPosition;

    TokenizerException(const UCS2String& osn, const LexemePosition& op);

    virtual UCS2String GetFileName() const override;
    virtual POV_LONG GetLine() const override;
    virtual POV_LONG GetColumn() const override;
    virtual POV_OFF_T GetOffset() const override;
};

/// Missing end-of-comment marker in block comment.
///
/// This exception is thrown by @ref Scanner (and passed on by
/// @ref RawTokenizer) to indicate that a "C-style" block comment start sequence
/// (`/*`) was encountered without a matching end sequence (`*/`), implying a
/// broken comment or a comment nesting error.
///
struct IncompleteCommentException final : TokenizerException
{
    IncompleteCommentException(const UCS2String& osn, const LexemePosition& op);
};

/// Missing end-of-string marker in string literal.
///
/// This exception is thrown by @ref Scanner (and passed on by
/// @ref RawTokenizer) to indicate that an unbalanced double quote (`"`) was
/// encountered, implying a broken string literal.
///
struct IncompleteStringLiteralException final : TokenizerException
{
    IncompleteStringLiteralException(const UCS2String& osn, const LexemePosition& op);
};

/// Invalid encoding in input file.
///
/// This exception is thrown by @ref Scanner (and passed on by
/// @ref RawTokenizer) to indicate that an octet or octet sequence encountered
/// in the data stream does not conform to the expected character encoding
/// scheme, implying a broken or malformed file.
///
struct InvalidEncodingException final : TokenizerException
{
    /// Descriptive name of the expected encoding scheme.
    const char* encodingName;

    /// Brief description on the nature of the encoding scheme violation.
    /// May be `nullptr` to indicate that no further information is available
    /// or necessary.
    const char* details;

    InvalidEncodingException(const UCS2String& osn, const LexemePosition& op, const char* encodingName, const char* details = nullptr);
};

/// Invalid character in input file.
///
/// This exception is thrown by @ref Scanner (and passed on by
/// @ref RawTokenizer) to indicate that an unexpected ASCII control character
/// or non-ASCII character was encountered outside a string literal or comment.
///
struct InvalidCharacterException final : TokenizerException
{
    /// UCS code point corresponding to the unexpected character.
    UCS4 offendingCharacter;

    InvalidCharacterException(const UCS2String& osn, const LexemePosition& op, UCS4 oc);
};

/// Invalid escape sequence in string literal.
///
/// This exception is thrown by @ref AmbiguousStringValue (as created by
/// @ref RawTokenizer) to indicate that an unexpected sequence of characters was
/// encountered after a string literal escape character (`\`) while trying to
/// evaluate the literal in a non-filename context, implying a broken string
/// literal, malformed escape sequence or failure to properly escape a literal
/// backslash character.
///
struct InvalidEscapeSequenceException final : TokenizerException
{
    /// Offending escape sequence, including leading escape character.
    UTF8String offendingText;

    InvalidEscapeSequenceException(const UCS2String& osn, const LexemePosition& op, const UTF8String& ot);
    InvalidEscapeSequenceException(const UCS2String& osn, const LexemePosition& op,
                                   const UTF8String::const_iterator& otb, const UTF8String::const_iterator& ote);
};

/// Invalid numeric literal.
///
/// This exception is thrown by @ref RawTokenizer to indicate that a lexeme the scanner
/// classified as a float literal (e.g. `1e`, with an empty exponent) could not be
/// converted to a number.
///
struct InvalidNumericLiteralException final : TokenizerException
{
    /// Offending literal.
    UTF8String offendingText;

    InvalidNumericLiteralException(const UCS2String& osn, const LexemePosition& op, const UTF8String& ot);
};

//------------------------------------------------------------------------------

/// A simple list whose elements stay where they are when it grows.
///
/// The parser holds pointers to elements of an array while it is reading a new value for one, or while a macro has one as
/// its parameter, and the array may grow in that time. The elements are kept in blocks; each new block is as large as all
/// those before it together, so there are never many, and an array that does not grow has only one.
template<typename T>
class StableVector
{
    public:
        bool empty() const { return blocks.empty(); }
        size_t size() const { return (blocks.empty() ? 0 : blocks.back().start + blocks.back().items.size()); }
        const T& operator[](size_t i) const
        {
            size_t b = blocks.size() - 1;
            while (blocks[b].start > i)
                --b;
            return blocks[b].items[i - blocks[b].start];
        }
        T& operator[](size_t i) { return const_cast<T&>(static_cast<const StableVector&>(*this)[i]); }
        T& back() { return blocks.back().items.back(); }
        void append(size_t count, const T& value)
        {
            const size_t oldSize = size();
            if (count == 0)
                return;
            if (blocks.empty() || (blocks.back().items.capacity() - blocks.back().items.size() < count))
            {
                blocks.push_back(Block());
                blocks.back().start = oldSize;
                blocks.back().items.reserve(std::max(oldSize, count));
            }
            blocks.back().items.insert(blocks.back().items.end(), count, value);
        }
        void pop_back()
        {
            blocks.back().items.pop_back();
            if (blocks.back().items.empty())
                blocks.pop_back();
        }
    private:
        struct Block { size_t start; std::vector<T> items; };
        static_assert(std::is_nothrow_move_constructible<Block>::value, "Elements would move with their block.");
        std::vector<Block> blocks;
};

//------------------------------------------------------------------------------

/// Something that is only marked, and not freed, when the scene undefines or replaces it while a @ref Hold is on it.
struct Holdable
{
    int  holders   = 0;
    bool discarded = false;
};

/// Frees something that the scene has undefined or replaced, or leaves that to the last @ref Hold on it.
template<typename T>
void Discard(T* target)
{
    if (target->holders > 0)
        target->discarded = true;
    else
        delete target;
}

/// Keeps an array or a dictionary from being freed while the parser has pointers into it.
///
/// A directive may stand almost anywhere, so a scene can undefine or replace an array in the middle of the
/// statement that uses one of its elements. The last hold on it then frees it.
template<typename T>
class Hold final
{
public:
    explicit Hold(T* t) : target(t), before(t->discarded) { ++target->holders; }
    Hold(const Hold& o) : target(o.target), before(o.before) { ++target->holders; }
    ~Hold() { if ((--target->holders == 0) && target->discarded) delete target; }
    Hold& operator=(const Hold&) = delete;
    /// Whether the target was undefined or replaced since this hold began.
    bool Lost() const { return target->discarded && !before; }
private:
    T* target;
    bool before;
};

//------------------------------------------------------------------------------

/// Base class for miscellaneous things that can be assigned to a symbol.
struct Assignable : Holdable
{
    virtual ~Assignable() = default;
    virtual Assignable* Clone() const = 0;
};

//------------------------------------------------------------------------------

struct ParserOptions final
{
    bool    useClock;
    DBL     clock;
    size_t  randomSeed;
    ParserOptions(bool uc, DBL c, size_t rs) : useClock(uc), clock(c), randomSeed(rs) {}
};

//------------------------------------------------------------------------------

/// Value identifying a character encoding scheme.
///
/// Each value of this type represents a particular scheme for encoding
/// sequences of characters as sequences of octets.
///
enum class CharacterEncodingID
{
    kAutoDetect,    ///< Auto-detect (UTF-8 or Windows-1252 or compatible).

    kASCII,         ///< Strict ASCII.
    kLatin1,        ///< Strict ISO-8859-1 aka Latin-1.
    kMacOSRoman,    ///< Mac OS Roman (as used on classic Mac OS).
    kWindows1252,   ///< Windows code page 1252 aka [incorrectly] ANSI.

    kUTF8,          ///< Strict UTF-8.
};

//------------------------------------------------------------------------------

struct FileResolver
{
    /// FindFile() flag: the caller only asks whether the file exists and reports
    /// no error if it does not (`file_exists()`), so the front end prints no notes.
    static constexpr unsigned int kFindFileProbe = 1;
    /// FindFile() flag: the name is `#include`d by a file read from the built-in
    /// standard include files, so the front end takes a built-in copy in
    /// preference to the library paths.
    static constexpr unsigned int kFindFileFromBuiltinFile = 2;

    virtual ~FileResolver() = default;
    virtual pov_base::UCS2String FindFile(pov_base::UCS2String parsedFileName, unsigned int fileType, unsigned int flags = 0) = 0;
    virtual pov_base::IStream* ReadFile(const pov_base::UCS2String& parsedFileName,
                                        const pov_base::UCS2String& foundFileName, unsigned int fileType) = 0;
    virtual pov_base::OStream* CreateFile(const pov_base::UCS2String& parsedFileName,
                                          unsigned int fileType, bool append) = 0;
};

struct ProgressReporter
{
    virtual ~ProgressReporter() = default;
    virtual void ReportProgress(POV_LONG tokenCount) = 0;
};

//------------------------------------------------------------------------------

}
// end of namespace pov_parser

#endif // POVRAY_PARSER_PARSERTYPES_H
