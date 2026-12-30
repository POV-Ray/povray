//******************************************************************************
///
/// @file vfe/unix/vfeplatform.cpp
///
/// This module contains *nix platform-specific support code for the VFE.
///
/// Based on @ref vfe/win/vfeplatform.cpp by Christopher J. Cason
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2018 Persistence of Vision Raytracer Pty. Ltd.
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

// must come first, will pull in "config.h" for HAVE_* macros
#include "syspovconfig.h"

// C++ variants of C standard headers
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef HAVE_TIME_H
# include <ctime>
#endif

// C++ standard headers
#include <limits>
#include <system_error>
#include <vector>

// other library headers
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <pwd.h>
#include <spawn.h>
#ifdef HAVE_SYS_MMAN_H
# include <sys/mman.h>
#endif
#include <sys/stat.h>
#ifdef HAVE_SYS_TIME_H
# include <sys/time.h>
#endif
#include <sys/wait.h>
#include <unistd.h>

// from directory "vfe"
#include "vfe.h"
#include "unix/unixoptions.h"

// the environment handed on to shell-out commands; POSIX has the program declare it
extern "C" char **environ;

namespace vfePlatform
{
    using namespace vfe;

    bool gShelloutsPermittedFixThis = false;

    /////////////////////////////////////////////////////////////////////////
    // return a number that uniquely identifies the calling thread amongst
    // all other running threads in the process (and preferably in the OS).
    POVMS_Sys_Thread_Type GetThreadId ()
    {
        return (POVMS_Sys_Thread_Type) pthread_self();
    }

    //////////////////////////////////////////////////////////////
    // User-interface functions
    //////////////////////////////////////////////////////////////

    vfeUnixSession::vfeUnixSession(int id) :
        m_LastTimestamp(0), m_TimestampOffset(0), vfeSession(id)
    {
        m_OptionsProc = shared_ptr<UnixOptionsProcessor>(new UnixOptionsProcessor(this));
    }

    /////////////////////////////////////////////////////////////////////////
    // this method will get called when a render completes and the image writing
    // code is unable to write the requested output file for some reason (e.g.
    // disk full, existing output file is read-only, or whatever). the return
    // value can determine any one of several possible actions the code will take.
    // it's up to you what you do here, but a typical example would be to display
    // an error dialog showing the reason (which will be a short string) and the old
    // path, and allow the user to browse for a new path (you may want to auto-
    // suggest one). it is allowable to perform tests yourself on the path to
    // obtain some OS-specific information as to why it failed in order to better
    // determine what to suggest as the new path (e.g. the the output path is
    // not writable due to insufficient privileges, you may want to default the
    // new path to the user's home directory).
    //
    // any new path that is to be returned should be placed in NewPath. the parameter
    // CallCount will initially be 0, and represents the number of times the
    // method has been called for a given rendering; this allows you for example
    // to auto-default on the first call and prompt the user on subsequent ones.
    // (note that if you do this and the auto-default succeeds, it's up to you to
    // notify the user that the output file is not what they originally asked for).
    //
    // you may want to place a timeout on this dialog if the session is running
    // an animation and return in the case of a timeout a default value.
    //
    // the return values can be any of the following:
    //
    //   0 : don't try again, leave the render without an output file but preserve
    //       the state file (so a render with +c will reload the image data).
    //   1 : reserved for later support
    //   2 : don't try again and delete the state file (rendered data can't be
    //       recovered).
    //   3 : try again with the same file (NewPath is ignored).
    //   4 : try again with the new path returned in NewPath.
    //
    // note that if you choose to specify any of the "don't try again" options,
    // and the session happens to be an animation, and it's likely the same
    // error will occur again (e.g. invalid output path or something), then
    // you may want to call the render cancel API so the user isn't bombarded
    // with an error message for each frame of the render.
    int vfeUnixSession::RequestNewOutputPath(int CallCount, const string& Reason, const UCS2String& OldPath, UCS2String& NewPath)
    {
        // TODO: print warning and cancel?
        return 0;
    }

    //////////////////////////////////////////////////////////////
    // File-system related support functions
    //////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////
    // return an absolute path including trailing path separator.
    // *nix platforms might want to just return "/tmp/" here.
    UCS2String vfeUnixSession::GetTemporaryPath(void) const
    {
        return ASCIItoUCS2String (m_OptionsProc->GetTemporaryPath().c_str());
    }

    /////////////////////////////////////////////////////////////////////////
    // might be better called 'CreateTemporaryFileName()' since pov
    // doesn't actually want the file opened; just the full path and
    // name to one that it can use.
    UCS2String vfeUnixSession::CreateTemporaryFile(void) const
    {
        // TODO FIXME - This allows only one temporary file per process!
        char str [POV_FILENAME_BUFFER_CHARS+1] = "";
        std::snprintf(str, sizeof(str), "%spov%d", m_OptionsProc->GetTemporaryPath().c_str(), getpid ());
        POV_DELETE_FILE (str);

        return ASCIItoUCS2String (str);
    }

    /////////////////////////////////////////////////////////////////////////
    // you could check that the path given lies within the paths that
    // your platform gives out for temporary files if you want; this
    // example doesn't do that but it's not a bad idea to add.
    void vfeUnixSession::DeleteTemporaryFile(const UCS2String& filename) const
    {
        POV_DELETE_FILE (UCS2toASCIIString (filename).c_str());
    }

    /////////////////////////////////////////////////////////////////////////
    // names are converted as for opening files (see vfeFOpen() in vfe.cpp)
    bool vfeUnixSession::ListDirectory(const UCS2String& dir, vector<UCS2String>& names) const
    {
        names.clear();
        DIR *d = opendir(dir.empty() ? "." : UCS2toASCIIString(dir).c_str());
        // a directory that is not there is empty; one that cannot be listed (e.g. mode 0111)
        // may still have files that can be opened by name, so the caller looks for them
        if (d == nullptr)
            return ((errno == ENOENT) || (errno == ENOTDIR));
        while (struct dirent *e = readdir(d))
        {
            if ((strcmp(e->d_name, ".") != 0) && (strcmp(e->d_name, "..") != 0))
                names.push_back(ASCIItoUCS2String(e->d_name));
        }
        closedir(d);
        return true;
    }

    //////////////////////////////////////////////////////////////
    // vfe or POVMS related support functions
    //////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////
    // This method will get called on POVMS critical errors (e.g. cannot
    // allocate memory, amongst other things). Note that you should not
    // assume that you can e.g. allocate memory when processing this call.
    //
    // Before calling this function vfe sets a flag that prevents the worker
    // thread from processing any more messages; it will wait for you to
    // call Shutdown(). Your UI thread can find out if this method has been
    // called by checking for the presence of the stCriticalError status bit
    // returned from vfeSession::GetStatus() (note that this bit is not
    // necessarily already set at the time the method is called though).
    //
    // If you are running a genuine virtual frontend (e.g. stateless HTTP
    // interface), we may want to set a flag to display the message later
    // rather than pop up a messagebox on the local windowstation. Otherwise
    // you would probably display the message immediately.
    void vfeUnixSession::NotifyCriticalError (const char *message, const char *filename, int line)
    {
        fprintf (stderr, "POV-Ray Critical Error: %s", message);
    }

    ////////////////////////////////////////////////////////////////////////
    // Return a timestamp to be used internally for queue sorting etc. The
    // value returned must be 64-bit and in milliseconds; the origin of the
    // count is not important (e.g. milliseconds since 1/1/1970, or whatever
    // it doesn't matter), as long as it is consistent value (milliseconds
    // since system boot is NOT a valid value since it will change each boot).
    // Also please don't call time() and multiply by 1000 since vfe wants at
    // least 100ms precision (so it can do sub-one-second event timing).
    //
    // It's also important that the count not go backwards during the life
    // of a vfeSession instance; this means you should attempt to detect wall
    // clock changes by caching the last value your implementation returns
    // and adding an appropriate offset if you calculate a lower value later
    // in the session.
    POV_LONG vfeUnixSession::GetTimestamp(void) const
    {
        POV_LONG timestamp = 0;  // in milliseconds
#ifdef HAVE_CLOCK_GETTIME
        struct timespec ts;
        if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
            timestamp = (POV_LONG) (1000)*ts.tv_sec + ts.tv_nsec/1000000;
        else
#endif
#ifdef HAVE_GETTIMEOFDAY
        {
            struct timeval tv;  // seconds + microseconds since the Epoch (1970-01-01)
            if (gettimeofday(&tv, nullptr) == 0)
                timestamp = (POV_LONG) (1000)*tv.tv_sec + tv.tv_usec/1000;
        }
#endif
// FIXME: add fallback using boost::xtime()
        timestamp += m_TimestampOffset;
        if (timestamp < m_LastTimestamp)
        {
            // perhaps the system clock has been adjusted?
            m_TimestampOffset += m_LastTimestamp - timestamp;
            timestamp = m_LastTimestamp;
        }
        else
            m_LastTimestamp = timestamp;
        return timestamp;
    }

    /////////////////////////////////////////////////////////////////////////
    // called when the worker thread starts - you could if you like set the
    // thread priority here.
    void vfeUnixSession::WorkerThreadStartup()
    {
    }

    /////////////////////////////////////////////////////////////////////////
    // called just before the worker thread exits.
    void vfeUnixSession::WorkerThreadShutdown()
    {
    }

    /////////////////////////////////////////////////////////////////////////
    // The following methods support the I/O permissions feature
    /////////////////////////////////////////////////////////////////////////

    /////////////////////////////////////////////////////////////////////////
    // case-sensitive string comparison
    bool vfeUnixSession::StrCompare (const UCS2String& lhs, const UCS2String& rhs) const
    {
        return lhs.compare(rhs);
    }

    /////////////////////////////////////////////////////////////////////////
    // return true if the path component of file is equal to the path component
    // of path. will also return true if recursive is true and path is a parent
    // of file. does not support relative paths, and will perform case-sensitive
    // comparisons.
    bool vfeUnixSession::TestPath (const Path& path, const Path& file, bool recursive) const
    {
        // we don't support relative paths
        if (path.HasVolume() == false || file.HasVolume() == false)
            return (false);
        if (StrCompare(path.GetVolume(), file.GetVolume()) == false)
            return (false);

        vector<UCS2String> pc = path.GetAllFolders();
        vector<UCS2String> fc = file.GetAllFolders();
        if (fc.size() < pc.size())
            return (false) ;
        for (int i = 0 ; i < pc.size(); i++)
            if (StrCompare(fc[i], pc[i]) == false)
                return (false) ;
        return (fc.size() == pc.size() ? true : recursive);
    }

    /////////////////////////////////////////////////////////////////////////
    // returns true if opening the given file in the specified mode is to
    // be permitted. it is allowed to ask the user, so this method could
    // take some time to return (especially if user is not at workstation ...)
    //
    // TODO: modify this to work fully with UCS2 strings (no conversion)
    bool vfeUnixSession::TestAccessAllowed (const Path& file, bool isWrite) const
    {
        if (!m_OptionsProc->isIORestrictionsEnabled(isWrite))
            return true;

        string FullFnm = m_OptionsProc->CanonicalizePath(UCS2toASCIIString(file()));
        if(FullFnm.length() == 0)
            return false;

        Path fullPath(FullFnm);

        if (isWrite)
        {
            // we do special-case hard-coded exclusion test(s) here
            for (IOPathVector::const_iterator it = GetExcludedPaths().begin(); it != GetExcludedPaths().end(); it++)
            {
                if (TestPath(it->GetPath(), fullPath, it->IsRecursive()))
                {
                    m_OptionsProc->IORestrictionsError(UCS2toASCIIString(file()), isWrite, false);
                    return (false) ;
                }
            }
        }
        else
        {
            // it's a read
            for (IOPathVector::const_iterator it = GetReadPaths().begin(); it != GetReadPaths().end(); it++)
                if (TestPath(it->GetPath(), fullPath, it->IsRecursive()))
                    return (true) ;

            // access for write implies access for read (this is by design).
            // so we check the write specs below instead of giving an error here.
        }

        for (IOPathVector::const_iterator it = GetWritePaths().begin(); it != GetWritePaths().end(); it++)
            if (TestPath(it->GetPath(), fullPath, it->IsRecursive()))
                return (true) ;

        m_OptionsProc->IORestrictionsError(UCS2toASCIIString(file()), isWrite, true);
        return (false);
    }

    /////////////////////////////////////////////////////////////////////////
    // as in the shell, HOME counts for the user who runs the program
    bool vfeUnixSession::GetHomeFolder(const std::string& user, std::string& folder) const
    {
        const char *home = user.empty() ? std::getenv("HOME") : nullptr;
        if ((home == nullptr) || (*home == '\0'))
        {
            const struct passwd *account = user.empty() ? getpwuid(getuid()) : getpwnam(user.c_str());
            if (account == nullptr)
                return false;
            home = account->pw_dir;
        }
        folder = home;
        return !folder.empty();
    }

    bool vfeUnixSession::GetOwnVariable(const std::string& name, std::string& value) const
    {
        if (name != "INSTALLDIR")
            return false;
        value = UnixOptionsProcessor::GetInstallDir();
        return true;
    }

    /////////////////////////////////////////////////////////////////////////
    // follows a symbolic link, also one to a file that does not exist (which
    // would be created there). only the last part of the path matters here:
    // links to folders do not change the name of the file.
    void vfeUnixSession::GetFileAliases(const std::string& name, std::vector<std::string>& aliases) const
    {
        const int maxLinks = 40; // more than that is a loop, which no system follows
        std::string path(name);

        for (int i = 0; i < maxLinks; i++)
        {
            std::vector<char> target(256);
            ssize_t length;
            while ((length = readlink(path.c_str(), target.data(), target.size())) == ssize_t(target.size()))
                target.resize(target.size() * 2);
            if (length <= 0) // not a link, or nothing there
                return;

            const std::string to(target.data(), length);
            const std::string::size_type pos = path.rfind('/');
            if ((to[0] == '/') || (pos == std::string::npos))
                path = to;
            else
                path = path.substr(0, pos + 1) + to;
            aliases.push_back(path);
        }
    }

    std::string vfeUnixSession::GetFileIdentity(const std::string& name) const
    {
        struct stat info;
        if ((stat(name.c_str(), &info) != 0) || !S_ISREG(info.st_mode))
            return std::string();
        return std::to_string((unsigned long long)(info.st_dev)) + ":" + std::to_string((unsigned long long)(info.st_ino));
    }

    /////////////////////////////////////////////////////////////////////////////
    // Shellout support class (UnixShelloutProcessing)
    /////////////////////////////////////////////////////////////////////////////
    // See the comments in source/frontend/shelloutprocessing.h for documentation
    // on the requirements for these methods.
    /////////////////////////////////////////////////////////////////////////////

    // Runs a command line through the shell and waits for it. Returns the status waitpid() reports for it,
    // or -1 with errno set if it could not be started; pid receives the shell's process ID while it runs.
    //
    // This is what system() does, without the two things that made a keyboard interrupt vanish while a
    // command was running:
    //
    //  - system() has the calling process ignore SIGINT and SIGQUIT until the command has ended. That suits a
    //    program which leaves the interrupt to the command. Here a thread of its own waits for these signals
    //    in order to cancel the render, and a signal that is being ignored when it arrives may be thrown away
    //    for good (POSIX leaves that open: FreeBSD does so by default, Linux keeps the signal while it is
    //    blocked).
    //
    //  - the command inherits the signal mask of the thread that starts it, and this program keeps the signals
    //    it handles blocked in every thread. Whether the command gets to see an interrupt then depends on the
    //    shell: in tests dash started its programs with those signals unblocked, while bash and FreeBSD's
    //    sh passed the mask on.
    //
    // So the command is started with no signal blocked, and nothing is ignored on its account. Signal actions
    // are passed on as they are: one this program was started with as ignored (as under nohup) stays ignored
    // in the command.
    static int RunShellCommand(const string& command, unsigned long& pid)
    {
        posix_spawnattr_t attr;
        sigset_t noSignals;
        pid_t child;
        int status;
        char shellName[] = "sh";
        char shellOption[] = "-c";
        std::vector<char> commandLine(command.c_str(), command.c_str() + command.size() + 1);
        char *const argv[] = { shellName, shellOption, &commandLine[0], nullptr };

        int error = posix_spawnattr_init(&attr);
        if (error == 0)
        {
            sigemptyset(&noSignals);
            error = posix_spawnattr_setsigmask(&attr, &noSignals);
            if (error == 0)
                error = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK);
            if (error == 0)
                error = posix_spawn(&child, "/bin/sh", nullptr, &attr, argv, environ);
            posix_spawnattr_destroy(&attr);
        }
        if (error != 0)
        {
            errno = error;
            return -1;
        }

        pid = static_cast<unsigned long>(child);
        while (waitpid(child, &status, 0) == -1)
        {
            if (errno != EINTR)
                return -1;
        }
        return status;
    }

    UnixShelloutProcessing::UnixShelloutProcessing(POVMS_Object& opts, const string& scene, unsigned int width, unsigned int height): ShelloutProcessing(opts, scene, width, height)
    {
        m_ProcessRunning = false;
        m_ResultPending = false;
        m_ProcessId = m_LastError = m_ExitCode = 0;
    }

    UnixShelloutProcessing::~UnixShelloutProcessing()
    {
        if (UnixShelloutProcessing::CommandRunning())
            KillShellouts(1, true);
        CollectCommand();
    }

    bool UnixShelloutProcessing::ExecuteCommand(const string& cmd, const string& params)
    {
#if 0
        if (UnixShelloutProcessing::CommandRunning())
            throw POV_EXCEPTION(kNotNowErr, "Cannot create new process as previous shellout has not terminated");

        CollectCommand();
        m_Command = cmd;
        m_Params = params;
        m_ProcessId = m_LastError = m_ExitCode = 0;

        // TODO: IMPLEMENT (see vfe/win/vfeplatform.cpp for example)
#else
        // until we get a UNIX guy to assist, this is as simple an implementation as possible: the command is
        // run through the shell and waited for (see RunShellCommand for how that differs from system()).
        // no background support or output piping is done.
        m_Command = cmd;
        m_Params = params;
        m_ProcessId = m_LastError = m_ExitCode = 0;

        string command = cmd + " " + params;
        boost::trim(command);
        if (command.empty())
            throw POV_EXCEPTION(kParamErr, "Empty shellout command");
        if (*command.rbegin() == '&') // background processing not supported
            throw POV_EXCEPTION(kParamErr, "Background execution of shellout commands not currently supported");

        m_ProcessRunning = true;
        int result = RunShellCommand(command, m_ProcessId);
        m_ProcessRunning = false;
        m_ResultPending = true;
        if (result == -1)
        {
            m_LastError = errno;
            m_ExitCode = -1;
        }
        else if (WIFSIGNALED(result))
        {
            // a command ended by a signal has no exit status of its own (WEXITSTATUS would read as 0, a
            // success): report it the way a shell does, so that it counts as failed
            m_ExitCode = 128 + WTERMSIG(result);
        }
        else
        {
            m_ExitCode = WEXITSTATUS(result);
        }
#endif

        return false;
    }

    bool UnixShelloutProcessing::CommandRunning(void)
    {
        // TODO: IMPLEMENT (see vfe/win/vfeplatform.cpp for example)
        return m_ProcessRunning;
    }

    int UnixShelloutProcessing::ProcessID(void)
    {
        if (!UnixShelloutProcessing::CommandRunning())
            return 0;
        return m_ProcessId;
    }

    bool UnixShelloutProcessing::KillCommand(int timeout, bool force)
    {
        if (!UnixShelloutProcessing::CommandRunning())
            return true;
        // TODO: IMPLEMENT (see vfe/win/vfeplatform.cpp for example)
        throw POV_EXCEPTION(kCannotHandleRequestErr, "Kill for shellout commands not currently supported");
    }

    int UnixShelloutProcessing::CollectCommand(void)
    {
        if (UnixShelloutProcessing::CommandRunning())
            return -1;
        // ExecuteCommand waits for the command, so it has ended by now: hand its result out, once
        if (m_ResultPending == false)
            return -2;
        m_ResultPending = false;
        return m_ExitCode;
    }

    int UnixShelloutProcessing::CollectCommand(string& output)
    {
        // TODO: IMPLEMENT IF OUTPUT COLLECTION TO BE SUPPORTED
        return CollectCommand();
    }

    bool UnixShelloutProcessing::CommandPermitted(const string& command, const string& parameters)
    {
        // until we get a unix support guy, this is just a hack: use a global
        string cmd = command + " " + parameters;
        boost::trim(cmd);
        if (command.empty() || *command.rbegin() == '&')
            return false;
        return gShelloutsPermittedFixThis;
    }
}

namespace vfe
{
    //////////////////////////////////////////////////////////////
    // Memory-mapped file (shared display buffer, +SM)
    //////////////////////////////////////////////////////////////

#ifdef HAVE_SYS_MMAN_H

    struct MappedFile::Data final
    {
        void* data;
        std::size_t size;
        std::string errorText;
        Data() : data(nullptr), size(0) {}
    };

    static std::string ErrnoText(const char* what, int err)
    {
        return std::string(what) + ": " + std::generic_category().message(err);
    }

    MappedFile::MappedFile() :
        mpData(new Data)
    {}

    MappedFile::~MappedFile()
    {
        Close();
    }

    bool MappedFile::Open(const UCS2String& fileName, std::uint_least64_t size)
    {
        Close();
        mpData->errorText.clear();

        if (size == 0)
        {
            mpData->errorText = "cannot map an empty file";
            return false;
        }
        if ((size > std::numeric_limits<std::size_t>::max()) ||
            (size > std::uint_least64_t(std::numeric_limits<off_t>::max())))
        {
            mpData->errorText = "file too large for this build";
            return false;
        }

        const std::string name = UCS2toASCIIString(fileName);

        // O_NOCTTY and O_NONBLOCK make opening a device or FIFO harmless; such files
        // are refused below.
        int openFlags = O_RDWR | O_NOCTTY | O_NONBLOCK;
#ifdef O_CLOEXEC
        openFlags |= O_CLOEXEC; // Don't leak the descriptor into shell-out commands.
#endif
        // Note whether we create the file, so that a failure can remove it again.
        bool created = false;
        int handle = open(name.c_str(), openFlags);
        if ((handle == -1) && (errno == ENOENT))
        {
            handle = open(name.c_str(), openFlags | O_CREAT | O_EXCL,
                          S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH | S_IWOTH);
            if (handle != -1)
                created = true;
            else if (errno == EEXIST)
                handle = open(name.c_str(), openFlags); // Someone else was faster.
        }
        if (handle == -1)
        {
            mpData->errorText = ErrnoText("cannot open file", errno);
            return false;
        }

        struct stat info;
        if (fstat(handle, &info) != 0)
        {
            mpData->errorText = ErrnoText("cannot query file", errno);
            close(handle);
            if (created)
                (void)unlink(name.c_str());
            return false;
        }
        if (!S_ISREG(info.st_mode))
        {
            mpData->errorText = "not a regular file";
            close(handle);
            return false;
        }
        const off_t originalSize = info.st_size;
        const bool grow = (std::uint_least64_t(originalSize) < size);

        // Reserve the disk space for the whole mapped range now if we can, also when
        // the file is long enough already (it may be sparse): writing to a page that
        // has no disk space behind it on a full file system raises SIGBUS.
        int err = EINVAL;
#ifdef HAVE_POSIX_FALLOCATE
        err = posix_fallocate(handle, 0, off_t(size));
#endif
        if ((err == EINVAL) || (err == EOPNOTSUPP))
        {
            // No reservation possible; just set the size.
            err = 0;
            if (grow && (ftruncate(handle, off_t(size)) != 0))
                err = errno;
        }
        void* data = MAP_FAILED;
        if (err != 0)
            mpData->errorText = ErrnoText("cannot set file size", err);
        else
        {
            data = mmap(nullptr, std::size_t(size), PROT_READ | PROT_WRITE, MAP_SHARED, handle, 0);
            if (data == MAP_FAILED)
                mpData->errorText = ErrnoText("cannot map file", errno);
        }

        if (data == MAP_FAILED)
        {
            // Leave no trace of the attempt: remove a file we created, and give a
            // file we grew its old size back (releasing the disk space reserved).
            if (created)
                (void)unlink(name.c_str());
            else if (grow && (ftruncate(handle, originalSize) != 0))
                {} // Nothing more we can do; the original error is the one to report.
            close(handle);
            return false;
        }

        // The mapping keeps its own reference to the file.
        close(handle);

        mpData->data = data;
        mpData->size = std::size_t(size);
        return true;
    }

    void MappedFile::Close()
    {
        if (mpData->data != nullptr)
        {
            (void)munmap(mpData->data, mpData->size);
            mpData->data = nullptr;
            mpData->size = 0;
        }
    }

    void* MappedFile::GetData() const
    {
        return mpData->data;
    }

    std::size_t MappedFile::GetSize() const
    {
        return mpData->size;
    }

    const std::string& MappedFile::GetErrorText() const
    {
        return mpData->errorText;
    }

#else // HAVE_SYS_MMAN_H

    struct MappedFile::Data final
    {
        std::string errorText;
    };

    MappedFile::MappedFile() :
        mpData(new Data)
    {}

    MappedFile::~MappedFile()
    {}

    bool MappedFile::Open(const UCS2String& fileName, std::uint_least64_t size)
    {
        mpData->errorText = "memory-mapped files are not supported on this platform";
        return false;
    }

    void MappedFile::Close()
    {}

    void* MappedFile::GetData() const
    {
        return nullptr;
    }

    std::size_t MappedFile::GetSize() const
    {
        return 0;
    }

    const std::string& MappedFile::GetErrorText() const
    {
        return mpData->errorText;
    }

#endif // HAVE_SYS_MMAN_H
}
