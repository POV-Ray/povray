//******************************************************************************
///
/// @file tests/windows/tests_largefiles.cpp
///
/// Unit tests for files of more than 2 GB. On Windows `long` has only 32 bits, so that `fseek()` and `ftell()` can't
/// deal with what is behind them.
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

#include <windows.h>
#include <winioctl.h>
#include <io.h>
#include <process.h>

#include <cstdio>
#include <cstdlib>
#include <string>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"
#include "base/path.h"
#include "base/textstream.h"

// this must be the last file included
#include "base/povdebug.h"

namespace
{

/// Where the text of a test file begins: a little behind 2 GB.
const POV_OFF_T kStart = 0x80000000LL + 1000;

/// A file with nothing up to `kStart` and a text behind it. It is a sparse one, so that what is in front of the text
/// takes no room on the disk and is not written.
class LargeFile
{
    public:

        explicit LargeFile(const std::string& text)
        {
            const char *dir = std::getenv("TEMP");
            const std::string name = std::string(dir != nullptr ? dir : ".") + "\\povtests-" + std::to_string((long long)_getpid()) + "-large.pov";
            FILE *f = std::fopen(name.c_str(), "wb");
            BOOST_REQUIRE(f != nullptr);
            mName = name;
            DWORD n;
            (void)DeviceIoControl((HANDLE)_get_osfhandle(_fileno(f)), FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr);
            BOOST_CHECK_EQUAL(_fseeki64(f, kStart, SEEK_SET), 0);
            BOOST_CHECK_EQUAL(std::fwrite(text.data(), 1, text.size(), f), text.size());
            std::fclose(f);
        }

        ~LargeFile() { (void)std::remove(mName.c_str()); }

        pov_base::Path Path() const { return pov_base::Path(mName); }

    private:

        std::string mName;
};

/// So many characters from a place in the file.
std::string Read(const pov_base::Path& path, POV_OFF_T from, size_t count)
{
    std::string text(count, '?');
    pov_base::IFileStream in(path());
    BOOST_CHECK(in.seekg(from));
    BOOST_CHECK(in.read(&text[0], count));
    return text;
}

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( LargeFiles )

BOOST_AUTO_TEST_CASE( PlacesInTheFile )
{
    const std::string text = "the end of a long story";
    const LargeFile file(text);
    const POV_OFF_T end = kStart + POV_OFF_T(text.size());
    BOOST_CHECK_EQUAL(pov_base::GetFileLength(file.Path()), end);
    BOOST_CHECK_EQUAL(Read(file.Path(), kStart, text.size()), text);

    pov_base::IFileStream in(file.Path()());
    BOOST_CHECK(in.seekg(0, pov_base::IOBase::seek_end));
    BOOST_CHECK_EQUAL(in.tellg(), end);
    BOOST_CHECK(in.seekg(kStart));
    BOOST_CHECK_EQUAL(in.tellg(), kStart);
    BOOST_CHECK(in.seekg(18, pov_base::IOBase::seek_cur));
    BOOST_CHECK_EQUAL(in.Read_Byte(), 's');
    BOOST_CHECK_EQUAL(in.tellg(), kStart + 19);
}

BOOST_AUTO_TEST_CASE( WritingGoesOn )
{
    // what a render does with its state file when it is continued: on from the end, or from a place in front of it
    const std::string text = "the end of a long story";
    const LargeFile file(text);
    const POV_OFF_T end = kStart + POV_OFF_T(text.size());
    {
        pov_base::OStream out(file.Path()(), pov_base::IOBase::append);
        BOOST_CHECK_EQUAL(out.tellg(), end);
        BOOST_CHECK(out.write(" of old", 7));
        BOOST_CHECK_EQUAL(out.tellg(), end + 7);
        BOOST_CHECK(out.seekg(kStart + 4));
        BOOST_CHECK(out.write("END", 3));
        BOOST_CHECK_EQUAL(out.tellg(), kStart + 7);
    }
    BOOST_CHECK_EQUAL(pov_base::GetFileLength(file.Path()), end + 7);
    BOOST_CHECK_EQUAL(Read(file.Path(), kStart, text.size() + 7), "the END of a long story of old");
}

BOOST_AUTO_TEST_CASE( TextOfAScene )
{
    // more than the stream reads at once, and the last part is less than that
    std::string text;
    while (text.size() < size_t(pov_base::ITEXTSTREAM_BUFFER_SIZE) * 5 / 2)
        text += "// line " + std::to_string(text.size()) + "\n";
    const LargeFile file(text);

    pov_base::IStream *in = new pov_base::IFileStream(file.Path()());
    BOOST_CHECK(in->seekg(kStart));
    pov_base::IBufferedTextStream stream(file.Path()().c_str(), in, 1); // (deletes `in`)
    const pov_base::ITextStream::FilePos start = stream.tellg();
    BOOST_CHECK_EQUAL(start.offset, kStart);

    std::string read;
    for (int c; (read.size() <= text.size()) && ((c = stream.getchar()) != EOF); )
        read += (char)c;
    BOOST_CHECK_EQUAL(read.size(), text.size());
    BOOST_CHECK(read == text);

    // back to where a loop begins
    BOOST_CHECK(stream.seekg(start));
    BOOST_CHECK_EQUAL(stream.getchar(), '/');
    BOOST_CHECK_EQUAL(stream.tellg().offset, kStart + 1);
}

BOOST_AUTO_TEST_SUITE_END()
