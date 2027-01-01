//******************************************************************************
///
/// @file tests/source/tests_streams.cpp
///
/// Tests for the file names that stand for the standard streams.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2021 Persistence of Vision Raytracer Pty. Ltd.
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"
#include "base/pov_err.h"
#include "base/stringutilities.h"
#include "base/textstream.h"
#include "base/textstreambuffer.h"

// this must be the last file included
#include "base/povdebug.h"

namespace
{

/// An output file that shows which stream it writes to.
class Output : public pov_base::OStream
{
    public:

        Output(const std::string& name, unsigned int flags) :
            OStream(pov_base::UCS2String(name.begin(), name.end()), flags)
        {}

        FILE *Stream() const { return f; }
};


/// Keeps the length of the longest line that it is given.
class LongestLine : public pov_base::TextStreamBuffer
{
    public:

        unsigned int length;

        explicit LongestLine(unsigned int width) : TextStreamBuffer(8192, width), length(0) {}

    protected:

        virtual void lineoutput(const char *, unsigned int chars) override { length = std::max(length, chars); }
};

/// Sets a variable of the environment. The destructor gives it its old value.
class Variable
{
    public:

        Variable(const char *n, const char *value) :
            name(n), had(std::getenv(n) != nullptr), old(had ? std::getenv(n) : "")
        {
            Set(value);
        }

        ~Variable() { Set(had ? old.c_str() : nullptr); }

    private:

        std::string name;
        bool had;
        std::string old;

        void Set(const char *value)
        {
#ifdef _WIN32
            _putenv_s(name.c_str(), (value != nullptr) ? value : "");
#else
            if (value != nullptr)
                setenv(name.c_str(), value, 1);
            else
                unsetenv(name.c_str());
#endif
        }
};

}

BOOST_AUTO_TEST_SUITE( StandardStreams )

    BOOST_AUTO_TEST_CASE( OutputNames )
    {
        // changes.txt: "Output to "stderr", such as a picture with `+Ostderr` or text with `#fopen`, went to standard output in versions
        // 3.7.1 and 3.8. It goes to standard error again, as in 3.7.0." The case of the letters does not matter.
        struct { const char *name; FILE *expected; } table[] = {
            { "stdout", stdout }, { "STDOUT", stdout }, { "StdOut", stdout },
            { "stderr", stderr }, { "STDERR", stderr }, { "StdErr", stderr },
            { "stdin", nullptr },   // nothing can be written there
        };
        for (const auto& row : table)
            for (unsigned int flags : { unsigned(pov_base::IOBase::none), unsigned(pov_base::IOBase::append) })
                BOOST_TEST_CONTEXT(row.name << (flags != 0 ? ", to append" : ""))
                {
                    Output output(row.name, flags);
                    BOOST_CHECK(output.Stream() == row.expected);
                    BOOST_CHECK_EQUAL(!output, row.expected == nullptr);
                }
    }

    BOOST_AUTO_TEST_CASE( StreamsStayOpen )
    {
        // The streams belong to the program, so an output file with such a name must not close them.
        for (FILE *stream : { stdout, stderr })
        {
            {
                Output output(stream == stdout ? "stdout" : "stderr", pov_base::IOBase::none);
            }
            BOOST_CHECK_EQUAL(std::fflush(stream), 0);
            BOOST_CHECK_EQUAL(std::ferror(stream), 0);
        }
    }

    BOOST_AUTO_TEST_CASE( WidthOfText )
    {
        // changes.txt: "The width at which console output is wrapped, 80 columns until now, can be set with the environment variable `POVRAY_CONSOLE_COLUMNS`,
        // and that of the text stream files ... with `POVRAY_TEXTSTREAM_COLUMNS`; each takes a number from 80 to 999 (a smaller number gives 80, a larger one
        // 999). If only `POVRAY_TEXTSTREAM_COLUMNS` is set, it applies to the console as well."
        struct { const char *variable; unsigned int width, expected; } table[] = {
            { nullptr, 80, 80 }, { "100", 80, 100 }, { "999", 80, 999 }, { "20", 80, 80 }, { "-5", 80, 80 }, { "5000", 80, 999 }, { "wide", 80, 80 }, { "", 80, 80 },
            { nullptr, 132, 132 }, { "100", 132, 132 }, // the console has a width of its own
        };
        for (const auto& row : table)
            BOOST_TEST_CONTEXT((row.variable != nullptr ? row.variable : "no variable") << ", " << row.width)
            {
                const Variable variable("POVRAY_TEXTSTREAM_COLUMNS", row.variable);
                LongestLine text(row.width);
                text.print((std::string(3000, 'x') + "\n").c_str());
                text.flush();
                BOOST_CHECK_EQUAL(text.length, row.expected);
            }
    }

    BOOST_AUTO_TEST_SUITE( TextInput )

        /// Stands in for a file that can't be positioned in, such as a pipe, or that gets shorter while it is read.
        class OddFile final : public pov_base::IStream
        {
        public:
            OddFile(size_t size, bool seekable) : mSize(size), mSeekable(seekable) { fail = false; }
            size_t mSize, mPosition = 0;
            bool mSeekable;
            virtual bool seekg(POV_OFF_T pos, unsigned int whence) override
            {
                if (!mSeekable)
                    fail = true;
                else if (!fail)
                    mPosition = size_t(pos) + ((whence == seek_end) ? mSize : (whence == seek_cur) ? mPosition : 0);
                return !fail;
            }
            virtual bool eof() const override { return mPosition >= mSize; }
            virtual POV_OFF_T tellg() const override { return mSeekable ? POV_OFF_T(mPosition) : -1; }
            virtual bool clearstate() override { fail = false; return true; }
            virtual bool read(void *buffer, size_t count) override
            {
                if (!fail && (count > 0))
                {
                    fail = (mPosition + count > mSize);
                    const size_t given = fail ? mSize - std::min(mPosition, mSize) : count;
                    std::memset(buffer, ' ', given);
                    mPosition += given;
                }
                return !fail;
            }
            virtual int Read_Byte() override { return (mPosition < mSize) ? (++mPosition, ' ') : EOF; }
            virtual bool UnRead_Byte(int) override { return false; }
            virtual bool getline(char *, size_t) override { return false; }
            virtual size_t readUpTo(void *, size_t) override { return 0; }
        };

        static size_t Count(pov_base::IBufferedTextStream& text, size_t limit)
        {
            size_t count = 0;
            while ((count < limit) && (text.getchar() != EOF))
                ++count;
            return count;
        }

        BOOST_AUTO_TEST_CASE( WholeFile )
        {
            for (size_t size : { 0, 1, 511, 512, 513, 65535, 65536, 65537, 200000 })
                BOOST_TEST_CONTEXT(size << " characters")
                {
                    pov_base::IBufferedTextStream text(pov_base::ASCIItoUCS2String("plain").c_str(), new OddFile(size, true));
                    BOOST_CHECK_EQUAL(Count(text, 1000000), size);
                    BOOST_CHECK_EQUAL(text.getchar(), EOF);
                }
        }

        BOOST_AUTO_TEST_CASE( NoFileToPositionIn )
        {
            OddFile *pipe = new OddFile(100, false); // (still ours if the constructor fails)
            BOOST_CHECK_THROW(pov_base::IBufferedTextStream(pov_base::ASCIItoUCS2String("pipe").c_str(), pipe), pov_base::Exception);
            delete pipe;
        }

        BOOST_AUTO_TEST_CASE( ShorterThanBefore )
        {
            for (size_t rest : { 0, 13, 65536, 65537, 199999 })
                BOOST_TEST_CONTEXT(rest << " characters left")
                {
                    OddFile *file = new OddFile(200000, true);
                    pov_base::IBufferedTextStream text(pov_base::ASCIItoUCS2String("changing").c_str(), file);
                    file->mSize = rest;
                    BOOST_CHECK_THROW(Count(text, 1000000), pov_base::Exception);
                }
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( TextLines )

        static std::string Lines(pov_base::ITextStream& text, bool putBack)
        {
            std::string result;
            for (int c = text.getchar(); c != EOF; c = text.getchar())
            {
                if (putBack)
                {
                    text.ungetchar(c);
                    BOOST_CHECK_EQUAL(text.getchar(), c);
                }
                if (c != '\n')
                    result += char(c) + std::to_string(text.line()) + " ";
            }
            return result + "end " + std::to_string(text.line());
        }

        BOOST_AUTO_TEST_CASE( LineEnds )
        {
            // Whoever reads a character too many puts it back. With single CRs that used to skip the line behind it if it was empty, so messages named the wrong line.
            for (const std::string end : { "\n", "\r\n", "\r", "\n\r" })
                for (bool putBack : { false, true })
                    BOOST_TEST_CONTEXT("line end " << int(end[0]) << ", " << end.size() << " characters, " << (putBack ? "" : "not ") << "put back")
                    {
                        const std::string file = "a" + end + "b" + end + end + "c" + end + end + end + "d" + end + end;
                        const unsigned char *data = reinterpret_cast<const unsigned char *>(file.data());
                        const pov_base::UCS2String name = pov_base::ASCIItoUCS2String("lines");
                        pov_base::IBufferedTextStream buffered(name.c_str(), new pov_base::IMemStream(data, file.size(), "lines"));
                        BOOST_CHECK_EQUAL(Lines(buffered, putBack), "a1 b2 c4 d7 end 9");
                        pov_base::ITextStream::FilePos start;
                        start.offset = 0;
                        start.lineno = 1;
                        pov_base::IMemTextStream kept(name.c_str(), data, file.size(), start);
                        BOOST_CHECK_EQUAL(Lines(kept, putBack), "a1 b2 c4 d7 end 9");
                    }
        }

    BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
