//******************************************************************************
///
/// @file base/fileinputoutput.cpp
///
/// Implementations related to basic file input and output.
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

// Unit header file must be the first file included within POV-Ray *.cpp files (pulls in config)
#include "base/fileinputoutput.h"

// C++ variants of C standard header files
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

// C++ standard header files
#include <algorithm>
#include <string>

// System header files
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#endif

// POV-Ray header files (base module)
#include "base/filesystem.h"
#include "base/path.h"
#include "base/platformbase.h"
#include "base/povassert.h"
#include "base/pov_err.h"
#include "base/stringutilities.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

using std::min;
using std::max;

IOBase::IOBase() : filename(), fail(true)
{
}

IOBase::IOBase(const UCS2String& name) : filename(name), fail(true)
{
}

IOBase::~IOBase()
{
}

IStream::IStream() : IOBase()
{
}

IStream::IStream(const UCS2String& name) : IOBase(name)
{
}

IStream::~IStream()
{
}

IFileStream::IFileStream(const UCS2String& name) : IStream(name), f(nullptr)
{
    if(pov_stricmp(UCS2toSysString(name).c_str(), "stdin") == 0)
    {
        f = stdin;
    }
    else if((pov_stricmp(UCS2toSysString(name).c_str(), "stdout") == 0) ||
            (pov_stricmp(UCS2toSysString(name).c_str(), "stderr") == 0))
    {
        f = nullptr;
    }
    else
    {
        f = PlatformBase::GetInstance().OpenLocalFile (name, "rb");
    }
    fail = (f == nullptr);
}

IFileStream::~IFileStream()
{
    if (f != nullptr)
    {
        if (f != stdout && f != stderr && f != stdin)
            fclose(f);
    }
}

bool IFileStream::UnRead_Byte(int c)
{
    if(!fail)
        fail = ungetc(c, f) != c;
    return !fail;
}

// Strictly speaking, this should -not- be called seekg, since 'seekg'(an iostreams
// term) applies only to an input stream, and therefore the use of this name here
// implies that only the input stream will be affected on streams opened for I/O
// (which is not the case with fseek, since fseek moves the pointer for output too).
// However, the macintosh code seems to need it to be called seekg, so it is ...
bool IFileStream::seekg(POV_OFF_T pos, unsigned int whence)
{
    fail = POV_FSEEK(f, pos, whence) != 0;
    return !fail;
}

bool IFileStream::read(void *buffer, size_t exactCount)
{
    if(!fail && exactCount > 0)
        fail = fread(buffer, exactCount, 1, f) != 1;
    return !fail;
}

size_t IFileStream::readUpTo(void *buffer, size_t maxCount)
{
    if (!fail && maxCount > 0)
    {
        size_t count = fread(buffer, 1, maxCount, f);
        fail = (count == 0);
        return count;
    }
    else
        return 0;
}

int IFileStream::Read_Byte()
{
    return(fail ? EOF : fgetc(f));
}

bool IFileStream::getline(char *s, size_t buflen)
{
    int chr = 0;

    if(feof(f) != 0)
        fail = true;

    if(!fail && buflen > 0)
    {
        while(buflen > 1)
        {
            chr = fgetc(f);
            if(chr == EOF)
                break;
            else if(chr == 10)
            {
                chr = fgetc(f);
                if(chr != 13)
                    ungetc(chr, f);
                break;
            }
            else if(chr == 13)
            {
                chr = fgetc(f);
                if(chr != 10)
                    ungetc(chr, f);
                break;
            }
            *s = chr;
            s++;
            buflen--;
        }
        *s = 0;
    }

    return !fail;
}

IMemStream::IMemStream(const unsigned char* data, size_t size, const char* formalName, POV_OFF_T formalStart) :
    IStream(SysToUCS2String(formalName)), size(size), pos(0), formalStart(formalStart), start(data), mUngetBuffer(EOF), mEndReached(false)
{
    fail = false;
}

IMemStream::IMemStream(const unsigned char* data, size_t size, const UCS2String& formalName, POV_OFF_T formalStart) :
    IStream(formalName), size(size), pos(0), formalStart(formalStart), start(data), mUngetBuffer(EOF), mEndReached(false)
{
    fail = false;
}

IMemStream::~IMemStream()
{
}

OStream::OStream(const UCS2String& name, unsigned int Flags) : IOBase(name), f(nullptr)
{
    const char* mode;

    if((Flags & append) == 0)
    {
        mode = "wb";
    }
    else
    {
        // we cannot use append mode here, since "a" mode is totally incompatible with any
        // output file format that requires in-place updates(i.e. writing to any location
        // other than the end of the file). BMP files are in this category. In theory, "r+"
        // can do anything "a" can do(with appropriate use of seek()) so append mode should
        // not be needed.
        mode = "r+b";
    }

    if(pov_stricmp(UCS2toSysString(name).c_str(), "stdin") == 0)
    {
        f = nullptr;
    }
    else if(pov_stricmp(UCS2toSysString(name).c_str(), "stdout") == 0)
    {
        // appending to standard output (or standard error) is the same as writing to it
        f = stdout;
    }
    else if(pov_stricmp(UCS2toSysString(name).c_str(), "stderr") == 0)
    {
        f = stderr;
    }
    else
    {
        f = PlatformBase::GetInstance().OpenLocalFile (name, mode);
        if (f == nullptr)
        {
            if((Flags & append) == 0)
                f = nullptr;
            else
            {
                // to maintain traditional POV +c(continue) mode compatibility, if
                // the open for append of an existing file fails, we allow a new file
                // to be created.
                mode = "wb";
                f = PlatformBase::GetInstance().OpenLocalFile (name, mode);
            }
        }

        if (f != nullptr)
        {
            fail = false;

            if((Flags & append) != 0)
            {
                if(!seekg(0, seek_end))
                {
                    fclose(f);
                    f = nullptr;
                }
            }
        }
    }

    fail = (f == nullptr);
}

OStream::~OStream()
{
    if (f != nullptr)
    {
        if (f != stdout && f != stderr && f != stdin)
            fclose(f);
    }
}

OStream& OStream::flush()
{
    // a write error may show only now, when the C library hands its buffer to the system
    if ((f != nullptr) && (fflush(f) != 0))
        fail = true;
    return *this;
}

// Strictly speaking, this should -not- be called seekg, since 'seekg'(an iostreams
// term) applies only to an input stream, and therefore the use of this name here
// implies that only the input stream will be affected on streams opened for I/O
// (which is not the case with fseek, since fseek moves the pointer for output too).
// However, the macintosh code seems to need it to be called seekg, so it is ...
bool OStream::seekg(POV_OFF_T pos, unsigned int whence /* = seek_set */)
{
    if(!fail)
        fail = POV_FSEEK(f, pos, whence) != 0;
    return !fail;
}

bool OStream::write(const void *buffer, size_t count)
{
    if(!fail && count > 0)
        fail = fwrite(buffer, count, 1, f) != 1;
    return !fail;
}

void OStream::printf(const char *format, ...)
{
    va_list marker;
    char buffer[1024];

    va_start(marker, format);
    std::vsnprintf(buffer, sizeof(buffer), format, marker);
    va_end(marker);

    write(reinterpret_cast<const void *>(buffer), strlen(buffer));
}

IStream *NewIStream(const Path& p, unsigned int stype)
{
    if (!PlatformBase::GetInstance().AllowLocalFileAccess(p(), stype, false))
    {
        std::string str ("IO Restrictions prohibit read access to '") ;
        str += UCS2toSysString(p());
        str += "'";
        throw POV_EXCEPTION(kCannotOpenFileErr, str);
    }

    // Callers test the pointer, not the stream's state, so a file that could not be opened yields no stream.
    IStream *stream = new IFileStream(p().c_str());
    if (!*stream)
    {
        delete stream;
        stream = nullptr;
    }
    return stream;
}

OStream *NewOStream(const Path& p, unsigned int stype, bool sappend)
{
    unsigned int Flags = IOBase::none;

    if(sappend)
        Flags |= IOBase::append;

    if (!PlatformBase::GetInstance().AllowLocalFileAccess(p(), stype, true))
    {
        std::string str ("IO Restrictions prohibit write access to '") ;
        str += UCS2toSysString(p());
        str += "'";
        throw POV_EXCEPTION(kCannotOpenFileErr, str);
    }

    // Callers test the pointer, not the stream's state, so a file that could not be opened yields no stream.
    OStream *stream = new OStream(p().c_str(), Flags);
    if (!*stream)
    {
        delete stream;
        stream = nullptr;
    }
    return stream;
}

UCS2String GetFileExtension(const Path& p)
{
    UCS2String::size_type pos = p.GetFile().find_last_of('.');

    if(pos != UCS2String::npos)
        return UCS2String(p.GetFile(), pos);

    return UCS2String();
}

UCS2String GetFileName(const Path& p)
{
    UCS2String::size_type pos = p.GetFile().find_last_of('.');

    if(pos != UCS2String::npos)
        return UCS2String(p.GetFile(), 0, pos);

    return p.GetFile();
}

bool CheckIfFileExists(const Path& p)
{
    FILE *tempf = PlatformBase::GetInstance().OpenLocalFile (p(), "r");

    if (tempf == nullptr)
        return false;

#ifdef S_ISDIR
    // On POSIX systems a directory can be opened like a file, but it is not one that can be
    // read, so do not report it as one. (On Windows opening a directory fails anyway.)
    struct stat info;
    if ((fstat(fileno(tempf), &info) == 0) && S_ISDIR(info.st_mode))
    {
        fclose(tempf);
        return false;
    }
#endif

    fclose(tempf);

    return true;
}

bool IsSpecialFile(const Path& p)
{
    struct stat info;
    return (stat(UCS2toSysString(p()).c_str(), &info) == 0) && ((info.st_mode & S_IFMT) != S_IFREG) && ((info.st_mode & S_IFMT) != S_IFDIR);
}

bool CheckIfFileWritable(const Path& p, unsigned int stype)
{
    if (!PlatformBase::GetInstance().AllowLocalFileAccess(p(), stype, true))
    {
        std::string str ("IO Restrictions prohibit write access to '") ;
        str += UCS2toSysString(p());
        str += "'";
        throw POV_EXCEPTION(kCannotOpenFileErr, str);
    }

    // Look at what is there (following symbolic links), without needing read access.
    std::string name(UCS2toSysString(p()));
    struct stat info;
    bool found = (stat(name.c_str(), &info) == 0);

    // Leave alone anything that is neither a file nor a directory: opening a pipe, a FIFO or a device only to
    // close it again can disturb it (the reader of a FIFO takes the close for the end of its input).
    if (found && ((info.st_mode & S_IFMT) != S_IFREG) && ((info.st_mode & S_IFMT) != S_IFDIR))
        return true;

    // An existing file is opened for appending, which needs only write permission and never truncates it.
    FILE *tempf;
    if (found)
    {
        tempf = PlatformBase::GetInstance().OpenLocalFile(p(), "ab");
        if (tempf == nullptr)
            return false;
        fclose(tempf);
        return true;
    }

    // Leave a dangling symbolic link alone too: creating its target here would leave an empty file behind should
    // the render stop early, and the link could then be taken for an existing output file and removed.
#ifdef _WIN32
    if (_access(name.c_str(), 0) == 0) // does not follow links
#else
    if (lstat(name.c_str(), &info) == 0)
#endif
        return true;

    // A name not in use is created exclusively, so that nothing can be lost by removing it again.
    tempf = PlatformBase::GetInstance().OpenLocalFile(p(), "wbx");
    if (tempf == nullptr)
        return false;
    fclose(tempf);
    (void)Filesystem::DeleteFile(p());
    return true;
}

POV_OFF_T GetFileLength(const Path& p)
{
    FILE *tempf = PlatformBase::GetInstance().OpenLocalFile (p(), "rb");
    POV_OFF_T result = -1;

    if (tempf != nullptr)
    {
        POV_FSEEK(tempf, 0, SEEK_END);
        result = POV_FTELL(tempf);
        fclose(tempf);
    }

    return result;
}

bool IMemStream::read(void *buffer, size_t exactCount)
{
    size_t count = 0;

    if (fail)
        return false;

    unsigned char* p = reinterpret_cast<unsigned char*>(buffer);

    if (exactCount == 0)
        return true;

    // read from unget buffer first
    if (mUngetBuffer != EOF)
    {
        *(p++) = (unsigned char)mUngetBuffer;
        mUngetBuffer = EOF;
        if (++count == exactCount)
            return true;
    }

    size_t copyFromBuffer = min(exactCount-count, size-pos);
    memcpy(p, &(start[pos]), copyFromBuffer);
    count += copyFromBuffer;
    pos += copyFromBuffer;
    if (count == exactCount)
        return true;

    fail = true;
    return false;
}

size_t IMemStream::readUpTo(void *buffer, size_t maxCount)
{
    size_t count = 0;

    if (fail)
        return count;

    unsigned char* p = reinterpret_cast<unsigned char*>(buffer);

    if (maxCount == 0)
        return count;

    // read from unget buffer first
    if (mUngetBuffer != EOF)
    {
        *(p++) = (unsigned char)mUngetBuffer;
        mUngetBuffer = EOF;
        if (++count == maxCount)
            return count;
    }

    size_t copyFromBuffer = min(maxCount - count, size - pos);
    memcpy(p, &(start[pos]), copyFromBuffer);
    count += copyFromBuffer;
    pos += copyFromBuffer;

    fail = (count == 0);
    return count;
}

int IMemStream::Read_Byte()
{
    int v;
    if (fail)
    {
        v = EOF;
    }
    else if (mUngetBuffer != EOF)
    {
        v = mUngetBuffer;
        mUngetBuffer = EOF;
    }
    else
    {
        if (pos < size)
            v = start[pos++];
        else
        {
            fail = true;
            v = EOF;
        }
    }
    return v;
}

bool IMemStream::UnRead_Byte(int c)
{
    if (fail)
        return false;

    mUngetBuffer = c;

    return true;
}

// Reads a line as IFileStream::getline() does: up to and excluding the line ending
// (LF, CR, CR LF or LF CR), at most `buflen - 1` characters, and fails only when
// called at the end of the data after the end has been reached.
bool IMemStream::getline(char *s,size_t buflen)
{
    if (fail)
        return false;

    if ((mUngetBuffer == EOF) && (pos >= size) && mEndReached)
    {
        fail = true;
        return false;
    }

    if (buflen == 0)
        return true;

    while (buflen > 1)
    {
        int chr = Peek_Byte();
        if (chr == EOF)
            break;
        Skip_Byte();
        if ((chr == 10) || (chr == 13))
        {
            int other = (chr == 10) ? 13 : 10;
            if (Peek_Byte() == other)
                Skip_Byte();
            break;
        }
        *s = char(chr);
        s++;
        buflen--;
    }
    *s = 0;

    return true;
}

// Returns the next byte without consuming it, or EOF at the end of the data
// (noting that the end has been reached, as reading past the end of a file does).
int IMemStream::Peek_Byte()
{
    if (mUngetBuffer != EOF)
        return mUngetBuffer;
    if (pos < size)
        return start[pos];
    mEndReached = true;
    return EOF;
}

void IMemStream::Skip_Byte()
{
    if (mUngetBuffer != EOF)
        mUngetBuffer = EOF;
    else if (pos < size)
        pos++;
}

POV_OFF_T IMemStream::tellg() const
{
    // a byte in the unget buffer has been read from the position before `pos`
    size_t physicalPos = pos;
    if ((mUngetBuffer != EOF) && (physicalPos > 0))
        --physicalPos;
    return formalStart + physicalPos;
}

bool IMemStream::seekg(POV_OFF_T posi, unsigned int whence)
{
    // Any seek operation renders the end-of-file status and unget buffer's content obsolete.
    fail = false;
    mUngetBuffer = EOF;
    mEndReached = false;

    switch(whence)
    {
        case seek_set:
            if (posi < formalStart)
                fail = true;
            else if (posi - formalStart <= size)
                pos = posi - formalStart;
            else
                fail = true;
            break;
        case seek_cur:
            if ((posi <= size) && (pos <= size-posi))
                pos += posi;
            else
                fail = true;
            break;
        case seek_end:
            if (posi <= size)
                pos = size - posi;
            else
                fail = true;
            break;
        default:
            POV_ASSERT(false);
            break;
    }
    return !fail;
}

}
// end of namespace pov_base
