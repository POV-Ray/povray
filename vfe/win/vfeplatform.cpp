//******************************************************************************
///
/// @file vfe/win/vfeplatform.cpp
///
/// Platform-specific support code for the VFE.
///
/// @author Christopher J. Cason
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

#include <limits>
#include <system_error>
#include <vector>

#include <windows.h>
#include <winioctl.h>

// (sdkddkver.h, which windows.h includes, sets _WIN32_WINNT if the project does not)
#if !defined(_WIN32_WINNT) || (_WIN32_WINNT < 0x0600)
#error "vfeplatform.cpp needs GetFinalPathNameByHandle: set _WIN32_WINNT and WINVER to 0x0600 or later in the project settings, as in vfewin.vcxproj"
#endif

#include "vfe.h"

#include <boost/algorithm/string.hpp>

namespace pov_frontend
{
  bool MinimizeShellouts(void);
  bool ShelloutsPermitted(void);
  bool NoShelloutWait(void);
}

namespace vfePlatform
{
  using namespace vfe;

  /////////////////////////////////////////////////////////////////////////
  // return a number that uniquely identifies the calling thread amongst
  // all other running threads in the process (and preferably in the OS).
  POVMS_Sys_Thread_Type GetThreadId ()
  {
    return (GetCurrentThreadId ());
  }

  vfeWinSession::vfeWinSession(int id) :
    m_LastTimestamp(0),
    m_TimestampOffset(0),
    vfeSession(id)
  {
    char str [MAX_PATH];

    if (GetTempPath (sizeof (str) - 7, str) == 0)
      throw vfeException("Could not get temp dir from Windows API");
    strcat (str, "povwin\\");
    // if we fail to creat our temp dir, just use the default one
    if ((CreateDirectory(str, nullptr) == 0) && (GetLastError() != ERROR_ALREADY_EXISTS))
      GetTempPath (sizeof (str), str);
    m_TempPath = Path(str);
    m_TempPathString = str;
  }

  vfeWinSession::~vfeWinSession()
  {
    for (vector<string>::const_iterator it = m_TempFilenames.begin(); it != m_TempFilenames.end(); it++)
      DeleteFile(it->c_str());
  }

  void vfeWinSession::Clear(bool Notify)
  {
    {
      boost::mutex::scoped_lock lock(m_FilesMutex);
      m_ReadFiles.clear();
      m_WriteFiles.clear();
    }
    vfeSession::Clear(Notify);
  }

  //////////////////////////////////////////////////////////////
  // User-interface functions
  //////////////////////////////////////////////////////////////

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
  int vfeWinSession::RequestNewOutputPath(int CallCount, const string& Reason, const UCS2String& OldPath, UCS2String& NewPath)
  {
    // TODO
    return 0;
  }

  //////////////////////////////////////////////////////////////////////////////
  // Pause and Resume are carried out by the worker thread, and the caller waits for it (see vfeSession::Pause).
  // The worker may at that very moment be waiting for the caller: POV-Ray for Windows makes a render window in
  // the context of its main thread (WinLegacyDisplay::Initialise sends that thread a message and waits), and
  // does so once for every frame of an animation. With each thread waiting for the other nothing moved until
  // the caller's three seconds were over, and the request was then given up. So the wait is taken in short
  // turns here, and between two turns the messages that other threads have sent to this thread are let
  // through (those only: nothing is taken from the thread's message queue).
  // The answer is read from m_RequestResult, which is set to -1 before the request is made and to 0 or 1 by
  // the worker, so that an answer given before this thread began to wait is not missed either.
  bool vfeWinSession::RequestOfWorker(int request)
  {
    boost::mutex::scoped_lock lock (m_RequestMutex);

    CheckFrontend();

    DWORD started = GetTickCount();
    m_RequestResult = -1;
    m_RequestFlag = request;
    while (m_RequestResult == -1)
    {
      if (GetTickCount() - started >= 3000)
      {
        m_RequestFlag = rqNoRequest;
        m_LastError = vfeRequestTimedOut;
        return (false);
      }

      // TODO FIXME - boost::xtime has been deprecated since boost 1.34.
      boost::xtime t;
      boost::xtime_get (&t, POV_TIME_UTC);
      t.nsec += 10000000 ;
      m_RequestEvent.timed_wait(lock, t);
      if (m_RequestResult != -1)
        break;

      MSG msg;
      lock.unlock();
      PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
      lock.lock();
    }
    m_LastError = vfeNoError;
    return (m_RequestResult != 0);
  }

  bool vfeWinSession::Pause()
  {
    return RequestOfWorker(rqPauseRequest);
  }

  bool vfeWinSession::Resume()
  {
    return RequestOfWorker(rqResumeRequest);
  }

  //////////////////////////////////////////////////////////////
  // File-system related support functions
  //////////////////////////////////////////////////////////////

  /////////////////////////////////////////////////////////////////////////
  // return an absolute path including trailing path separator.
  // *nix platforms might want to just return "/tmp/" here.
  UCS2String vfeWinSession::GetTemporaryPath(void) const
  {
    return ASCIItoUCS2String(m_TempPathString.c_str());
  }

  /////////////////////////////////////////////////////////////////////////
  // might be better called 'CreateTemporaryFileName()' since pov
  // doesn't actually want the file opened; just the full path and
  // name to one that it can use.
  UCS2String vfeWinSession::CreateTemporaryFile(void) const
  {
    char str [MAX_PATH] = "" ;

    GetTempFileName (m_TempPathString.c_str(), "pv", 0, str) ;
    remove (str) ;
    m_TempFilenames.push_back(str);
    return (ASCIItoUCS2String (str)) ;
  }

  /////////////////////////////////////////////////////////////////////////
  // you could check that the path given lies within the paths that
  // your platform gives out for temporary files if you want; this
  // example doesn't do that but it's not a bad idea to add.
  void vfeWinSession::DeleteTemporaryFile(const UCS2String& filename) const
  {
    remove (UCS2toASCIIString (filename).c_str());
  }

  /////////////////////////////////////////////////////////////////////////
  // names are converted as for opening files (see vfeFOpen() in vfe.cpp)
  bool vfeWinSession::ListDirectory(const UCS2String& dir, vector<UCS2String>& names) const
  {
    names.clear();
    string pattern (UCS2toASCIIString (dir));
    if (!pattern.empty() && pattern.back() != '\\' && pattern.back() != '/' && pattern.back() != ':')
      pattern += '\\';
    pattern += '*';
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA (pattern.c_str(), &data);
    // a directory that is not there is empty; one that cannot be listed (e.g. a share that
    // allows traversal only) may still have files that can be opened by name, so the caller
    // looks for them
    if (h == INVALID_HANDLE_VALUE)
    {
      DWORD err = GetLastError();
      return ((err == ERROR_FILE_NOT_FOUND) || (err == ERROR_PATH_NOT_FOUND) || (err == ERROR_DIRECTORY) || (err == ERROR_INVALID_NAME) ||
              (err == ERROR_BAD_NETPATH) || (err == ERROR_BAD_NET_NAME));
    }
    do
    {
      if (strcmp (data.cFileName, ".") != 0 && strcmp (data.cFileName, "..") != 0)
        names.push_back (ASCIItoUCS2String (data.cFileName));
    } while (FindNextFileA (h, &data));
    FindClose (h);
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
  void vfeWinSession::NotifyCriticalError (const char *message, const char *filename, int line)
  {
    MessageBox (nullptr, message, "POV-Ray Critical Error", MB_ICONERROR | MB_OK) ;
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
  POV_LONG vfeWinSession::GetTimestamp(void) const
  {
    __int64           fileTime ;
    SYSTEMTIME        systemTime ;

    GetSystemTime (&systemTime) ;
    SystemTimeToFileTime (&systemTime, reinterpret_cast<FILETIME *>(&fileTime)) ;
    fileTime /= 10000;
    fileTime += m_TimestampOffset;
    if (fileTime < m_LastTimestamp)
    {
      // perhaps the system clock has been adjusted?
      m_TimestampOffset += m_LastTimestamp - fileTime;
      fileTime = m_LastTimestamp;
    }
    else
      m_LastTimestamp = fileTime;
    return (fileTime) ;
  }

  /////////////////////////////////////////////////////////////////////////
  // called when the worker thread starts - you could if you like set the
  // thread priority here.
  void vfeWinSession::WorkerThreadStartup()
  {
    // on the windows platform it's important to set this to a higher
    // value than the render threads, otherwise we have problems with
    // e.g. processing cancel render requests etc.
    SetThreadPriority (GetCurrentThread (), THREAD_PRIORITY_HIGHEST);
  }

  /////////////////////////////////////////////////////////////////////////
  // called just before the worker thread exits.
  void vfeWinSession::WorkerThreadShutdown()
  {
  }

  /////////////////////////////////////////////////////////////////////////
  // The following methods support the I/O permissions feature
  /////////////////////////////////////////////////////////////////////////

  /////////////////////////////////////////////////////////////////////////
  // this really should take the codepage into consideration and not convert
  // to an ASCII string.
  bool vfeWinSession::StrCompareIC (const UCS2String& lhs, const UCS2String& rhs) const
  {
    return (_stricmp (UCS2toASCIIString(lhs).c_str(), UCS2toASCIIString(rhs).c_str()) == 0);
  }

  /////////////////////////////////////////////////////////////////////////
  // return true if the path component of file is equal to the path component
  // of path. will also return true if recursive is true and path is a parent
  // of file. does not support relative paths, and will convert UCS2 paths to
  // ASCII and perform case-insensitive comparisons.
  bool vfeWinSession::TestPath (const Path& path, const Path& file, bool recursive) const
  {
    // we don't support relative paths
    if (path.HasVolume() == false || file.HasVolume() == false)
      return (false);
    if (StrCompareIC(path.GetVolume(), file.GetVolume()) == false)
      return (false);

    vector<UCS2String> pc = path.GetAllFolders();
    vector<UCS2String> fc = file.GetAllFolders();
    if (fc.size() < pc.size())
      return (false) ;
    for (int i = 0 ; i < pc.size(); i++)
      if (StrCompareIC(fc[i], pc[i]) == false)
        return (false) ;
    return (fc.size() == pc.size() ? true : recursive);
  }

  /////////////////////////////////////////////////////////////////////////
  // removes what Windows ignores or takes for something other than the name
  // of the file: a stream (name.ini:stream), trailing dots and spaces.
  static std::string PlainFileName (const std::string& path)
  {
    std::string result (path);
    const std::string::size_type file = result.find_last_of ("\\/");
    const std::string::size_type stream = result.find (':', (file == std::string::npos) ? 0 : file);
    if ((stream != std::string::npos) && (stream > 1)) // (C: is a drive)
      result.erase (stream);
    result.erase (result.find_last_not_of (". ") + 1);
    return result;
  }

  // opens a file just to ask about it, which needs no access rights to its content
  static HANDLE OpenForQuery (const std::string& name)
  {
    return CreateFileA (name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  }

  // returns where a symbolic link leads, or an empty text if the file is not one. a link to a file that does
  // not exist cannot be followed by opening it, but writing to it would create that file.
  static std::wstring LinkTarget (const std::wstring& name)
  {
    const HANDLE link = CreateFileW (name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (link == INVALID_HANDLE_VALUE)
      return std::wstring();
    std::vector<char> data (MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD size = 0;
    const BOOL ok = DeviceIoControl (link, FSCTL_GET_REPARSE_POINT, nullptr, 0, data.data(), DWORD(data.size()), &size, nullptr);
    CloseHandle (link);

    // this is a REPARSE_DATA_BUFFER, which only the driver kit declares: at 0 the kind of link, at 8 and 10 the
    // offset and length in bytes of the name it leads to, and the names from 20 on
    const size_t names = 20;
    DWORD tag = 0;
    WORD offset = 0, length = 0;
    if (!ok || (size < names))
      return std::wstring();
    memcpy (&tag, &data[0], sizeof (tag));
    memcpy (&offset, &data[8], sizeof (offset));
    memcpy (&length, &data[10], sizeof (length));
    if ((tag != IO_REPARSE_TAG_SYMLINK) || (length < sizeof (wchar_t)) || (names + offset + length > size))
      return std::wstring();
    std::wstring target (length / sizeof (wchar_t), L'\0');
    memcpy (&target[0], &data[names + offset], target.size() * sizeof (wchar_t));

    // a full name has the prefix of the system's own names; any other is seen from the drive or folder of the link
    if (target.compare (0, 4, L"\\??\\") == 0)
      return ((target.size() > 5) && (target[5] == L':')) ? target.substr (4) : L"\\\\?\\" + target.substr (4);
    if (target[0] == L'\\')
      return name.substr (0, 2) + target;
    return name.substr (0, name.find_last_of (L"\\/") + 1) + target;
  }

  void vfeWinSession::GetFileAliases(const std::string& name, std::vector<std::string>& aliases) const
  {
    std::vector<char> buf (32768);

    const DWORD length = GetFullPathNameA (name.c_str(), DWORD(buf.size()), buf.data(), nullptr);
    const std::string plain (PlainFileName (((length > 0) && (length < buf.size())) ? std::string (buf.data(), length) : name));
    aliases.push_back (plain);

    // an existing file may also have been given by its short name or through a link; the system knows its
    // real name.
    const HANDLE file = OpenForQuery (plain);
    if (file == INVALID_HANDLE_VALUE)
    {
      const int maxLinks = 40; // more than that is a loop
      std::wstring link (plain.size() + 1, L'\0');
      link.resize (MultiByteToWideChar (CP_ACP, 0, plain.c_str(), int(plain.size()), &link[0], int(link.size())));
      for (int i = 0; (i < maxLinks) && !(link = LinkTarget (link)).empty(); i++)
      {
        const int targetLength = WideCharToMultiByte (CP_ACP, 0, link.c_str(), int(link.size()), buf.data(), int(buf.size()), nullptr, nullptr);
        aliases.push_back (PlainFileName (std::string (buf.data(), targetLength)));
      }
      return;
    }
    const DWORD finalLength = GetFinalPathNameByHandleA (file, buf.data(), DWORD(buf.size()), 0);
    if ((finalLength > 0) && (finalLength < buf.size()))
      aliases.push_back (PlainFileName (std::string (buf.data(), finalLength)));
    CloseHandle (file);
  }

  std::string vfeWinSession::GetFileIdentity(const std::string& name) const
  {
    std::string result;
    const HANDLE file = OpenForQuery (name);
    if (file == INVALID_HANDLE_VALUE)
      return result;
    BY_HANDLE_FILE_INFORMATION info;
    if ((GetFileType (file) == FILE_TYPE_DISK) && GetFileInformationByHandle (file, &info) &&
        ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0))
      result = std::to_string (info.dwVolumeSerialNumber) + ":" + std::to_string (info.nFileIndexHigh) + ":" + std::to_string (info.nFileIndexLow);
    CloseHandle (file);
    return result;
  }

  /////////////////////////////////////////////////////////////////////////
  // returns true if opening the given file in the specified mode is to
  // be permitted. it is allowed to ask the user, so this method could
  // take some time to return (especially if user is not at workstation ...)
  //
  // TODO: modify this to work fully with UCS2 strings (no conversion)
  bool vfeWinSession::TestAccessAllowed (const Path& file, bool isWrite) const
  {
    char buf[_MAX_PATH];
    char drive[_MAX_DRIVE];
    char dir[_MAX_DIR];
    char longbuf[_MAX_PATH];
    char *s;
    bool returnOK = false;

    // if no paths are set we assume that the IO restrictions feature isn't being used
    if (GetExcludedPaths().empty() && GetReadPaths().empty() && GetWritePaths().empty())
      returnOK = true;

    // if it's a read and there are no read paths set, we assume all reads are allowed
    if (isWrite == false && GetReadPaths().empty() == true)
      returnOK = true;

    int n = GetFullPathName (UCS2toASCIIString(file()).c_str(), sizeof (buf), buf, &s);
    if ((n == 0) || (n > sizeof(buf)) || (s == nullptr) || (s == buf))
    {
      if (returnOK == true)
        return (true);

      // TODO: issue appropriate error message
      return (false) ;
    }

    // GetLongPathName is available on win95 due to the inclusion of newapis.h
    n = GetLongPathName (buf, longbuf, sizeof (longbuf)) ;
    if ((n > 0) && (n < sizeof(longbuf)))
    {
      // we store the filename before doing anything else, since this may be used elsewhere
      // note that we convert it to lower case first
      _strlwr(longbuf);
      // more than one thread can be here at once (see m_FilesMutex)
      boost::mutex::scoped_lock lock(m_FilesMutex);
      if (isWrite)
        m_WriteFiles.insert(longbuf);
      else
        m_ReadFiles.insert(longbuf);
    }

    // now we have stored the filename for later use, if there is no need to
    // continue testing, we can return success
    if (returnOK)
      return (true);

    // remove filename from buf
    *s = '\0';

    // check our temp dir; if it's within that, both read and write are permitted.
    if (_stricmp(m_TempPathString.c_str(), buf) == 0)
      return (true);

    n = GetLongPathName (buf, buf, sizeof (buf)) ;
    if ((n == 0) || (n > sizeof(buf)))
    {
      if (GetLastError() != ERROR_PATH_NOT_FOUND)
      {
        // TODO: issue appropriate error message
        return (false) ;
      }
      // if the path is not found we just continue (this is by design)
    }

    Path fullPath(buf);

    if (isWrite)
    {
      // we do special-case hard-coded exclusion test(s) here
      for (IOPathVector::const_iterator it = GetExcludedPaths().begin(); it != GetExcludedPaths().end(); it++)
      {
        if (TestPath(it->GetPath(), fullPath, it->IsRecursive()))
        {
          // TODO: issue appropriate error message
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

    // check to see if the file is in the scene source directory. if the scene source name
    // is not yet known, use the current working directory.
    if (m_InputFilename.empty() == true)
    {
      if (_getcwd (buf, sizeof (buf) - 2) == nullptr)
      {
        // TODO: issue appropriate error message
        return (false) ;
      }
    }
    else
      n = GetFullPathName (UCS2toASCIIString(m_InputFilename).c_str(), sizeof (buf), buf, &s);
    if ((n == 0) || (n > sizeof(buf)) || (s == nullptr) || (s == buf))
    {
      // TODO: issue appropriate error message
      return (false) ;
    }

    // get the containing directory. we have to ensure that we don't test for file access here
    // as the source filename may be incomplete (e.g. 'c:\temp\test' for c:\temp\test.pov).
    _splitpath(buf, drive, dir, nullptr, nullptr);
    sprintf(buf, "%s%s", drive, dir);
    n = GetLongPathName (buf, buf, sizeof (buf)) ;
    if ((n == 0) || (n > sizeof(buf)))
    {
      if (GetLastError() == ERROR_PATH_NOT_FOUND || GetLastError() == ERROR_FILE_NOT_FOUND)
        throw POV_EXCEPTION(kCannotOpenFileErr, string ("Input folder '") + buf + "' not found; cannot determine I/O permission for write.");

      // TODO: issue appropriate error message
      return (false) ;
    }
    // allow recursive test for read, but non-recursive for write
    if (TestPath(Path(buf), fullPath, !isWrite) == true)
      return (true);

    // TODO: issue error message and prompt for temporary access
    return (false);
  }

  /////////////////////////////////////////////////////////////////////////
  /////////////////////////////////////////////////////////////////////////

  WinShelloutProcessing::WinShelloutProcessing(POVMS_Object& opts, const string& scene, unsigned int width, unsigned int height, vfeSession *session): ShelloutProcessing(opts, scene, width, height)
  {
    m_Session = session;
    m_Event = lastShelloutEvent;
    m_InProcessEvent = false;
    m_ProcessRunning = m_ProcessLetGo = false;
    m_ProcessId = m_LastError = m_ExitCode = 0;
    m_ProcessHandle = m_ThreadHandle = nullptr;

    // we need to re-init the actions so they will call our instance of ExtractCommand
    // this isn't necessary on platforms that don't implement a custom ExtractCommand
    shellouts[preFrame].reset(new ShelloutAction(this, kPOVAttrib_PreFrameCommand, opts));
    shellouts[postFrame].reset(new ShelloutAction(this, kPOVAttrib_PostFrameCommand, opts));
    shellouts[preScene].reset(new ShelloutAction(this, kPOVAttrib_PreSceneCommand, opts));
    shellouts[postScene].reset(new ShelloutAction(this, kPOVAttrib_PostSceneCommand, opts));
    shellouts[userAbort].reset(new ShelloutAction(this, kPOVAttrib_UserAbortCommand, opts));
    shellouts[fatalError].reset(new ShelloutAction(this, kPOVAttrib_FatalErrorCommand, opts));
  }

  WinShelloutProcessing::~WinShelloutProcessing()
  {
    if (WinShelloutProcessing::CommandRunning())
    {
      KillShellouts(1, true);
      CollectCommand();
    }
  }

  // in the windows version of ExtractCommand, we don't treat backslashes in the command itself specially
  bool WinShelloutProcessing::ExtractCommand(const string& src, string& command, string& parameters) const
  {
    bool inSQ = false;
    bool inDQ = false;
    bool treatAsPath = false;
    const char *s;

    command.clear();
    parameters.clear();
    string str = boost::trim_copy(src);
    string tmp = boost::to_lower_copy(str);

    for (s = str.c_str(); *s != '\0'; s++)
    {
      if (*s == '"')
        inDQ = !inDQ;
      else if (*s == '\'')
        inSQ = !inSQ;
      else if (isspace(*s) && !inSQ && !inDQ)
        break;
      command.push_back(*s);
    }

    boost::trim(command);
    if (command.empty())
      return false;

    if (command.size() > 1)
    {
      char ch1 = command[0];
      char ch2 = command[command.size() - 1];
      if ((ch1 == '\'' || ch1 == '"') && ch1 == ch2)
      {
        command = boost::trim_copy(command.substr(1, command.size() - 2));
        if (command.empty())
          return false;
      }
    }

    parameters = boost::trim_copy(string(s));
    return true;
  }

  bool WinShelloutProcessing::ExecuteCommand(const string& cmd, const string& params)
  {
    STARTUPINFO         startupInfo;
    PROCESS_INFORMATION procInfo;

    if (WinShelloutProcessing::CommandRunning())
      throw POV_EXCEPTION(kNotNowErr, "Cannot create new process as previous shellout has not terminated");

    CollectCommand();
    m_Command = cmd;
    m_Params = params;
    m_LastError = m_ExitCode = 0;
    m_ProcessLetGo = false;
    memset(&procInfo, 0, sizeof(procInfo));
    memset(&startupInfo, 0, sizeof(startupInfo));
    startupInfo.cb = sizeof (startupInfo);

    // this may change during a render, so we check it in real time
    startupInfo.dwFlags = pov_frontend::MinimizeShellouts() ? STARTF_USESHOWWINDOW : 0;
    startupInfo.wShowWindow = SW_SHOWMINNOACTIVE;

    // No Shellout Wait is read here, as the program is started, for the same reason. a
    // program started while it was off is waited for to its end, even if it is turned on
    // while the program runs (POV-Ray 3.6 stopped waiting in that case; this does not).
    bool letGo = pov_frontend::NoShelloutWait();

    // a double quote cannot be part of a file name on Windows, and would break the quoting
    // below: such a command is reported as one that could not be started
    if (cmd.find('"') != string::npos)
    {
      m_ProcessRunning = false;
      m_LastError = ERROR_INVALID_NAME;
      ReportStartFailure();
      return false;
    }

    // the whole line is the command line and there is no application name, as up to POV-Ray
    // 3.6: the program receives the parameters as its arguments (argv[1] on), and a program
    // named without a folder or an extension is searched for, with .exe added, as Windows
    // does for any command line. ExtractCommand has taken any quotes off the program; it is
    // always put back in double quotes, so a path with spaces works. the parameters are
    // passed as written.
    string line = "\"" + cmd + "\"";
    if (!params.empty())
      line += " " + params;
    std::vector<char> buf(line.begin(), line.end());
    buf.push_back('\0');
    if ((m_ProcessRunning = CreateProcess(nullptr, buf.data(), nullptr, nullptr, false, 0, nullptr, nullptr, &startupInfo, &procInfo)))
    {
      if (letGo)
      {
        // the program is left to run on its own: its handles are closed now, so it is
        // never waited for, killed or collected later (not by a stop, the end of the
        // render, the next shell-out, the destructor or POV-Ray's exit). to the core it
        // is a command that ran and returned 0, which CollectCommand reports once.
        CloseHandle (procInfo.hProcess);
        CloseHandle (procInfo.hThread);
        m_ProcessRunning = false;
        m_ProcessLetGo = true;
      }
      else
      {
        m_ProcessHandle = procInfo.hProcess;
        m_ThreadHandle = procInfo.hThread;
        m_ProcessId = procInfo.dwProcessId;
      }
    }
    else
    {
      m_LastError = GetLastError();
      ReportStartFailure();
    }
    return m_ProcessRunning || m_ProcessLetGo;
  }

  bool WinShelloutProcessing::ProcessEvent(shelloutEvent event)
  {
    // the core handles a pre-frame event as the pre-scene one until pre-scene has been seen
    m_Event = HadPreScene() ? event : preScene;
    m_InProcessEvent = true;
    try
    {
      bool result = ShelloutProcessing::ProcessEvent(event);
      m_InProcessEvent = false;
      return result;
    }
    catch (...)
    {
      m_InProcessEvent = false;
      throw;
    }
  }

  // Windows' own text for an error. Some of the texts have a place for the name of the program, as "%1 is not a valid
  // Win32 application." for a file that is no program: the name goes there.
  static std::string SystemErrorText (DWORD error, const std::string& program)
  {
    char *buffer = nullptr;
    std::string text;

    // FORMAT_MESSAGE_IGNORE_INSERTS: otherwise the call fails for a text with such a place, and leaves no buffer
    if (FormatMessage (FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr,
                       error,
                       MAKELANGID (LANG_ENGLISH, SUBLANG_ENGLISH_US),
                       reinterpret_cast<char *>(&buffer),
                       0,
                       nullptr) != 0 && buffer != nullptr)
    {
      text = buffer;
      LocalFree (buffer);
    }
    boost::trim_right (text);
    if (text.empty())
      text = "error " + std::to_string (error);
    if (text.back() != '.')
      text += '.';
    boost::replace_all (text, "%1", "'" + program + "'");
    return text;
  }

  // a program that could not be started is told to the user once, as a warning, whatever
  // the return action does with the failure (the core keeps CollectCommand's text to itself).
  // this runs on the thread that started the program, the session's worker thread.
  void WinShelloutProcessing::ReportStartFailure(void)
  {
    if (m_Session == nullptr)
      return;

    // outside ProcessEvent, a program is started only by the core itself when a return action
    // asks for the user-abort shell-out (the core sets exit code 2 first) or the fatal-error
    // one (exit code 1)
    shelloutEvent event = m_InProcessEvent ? m_Event : (exitCode == 2 ? userAbort : fatalError);

    m_Session->AppendWarningMessage ("Could not run the " + GetPhaseName (event) + " shell-out '" + m_Command + "': " + SystemErrorText (m_LastError, m_Command));
  }

  bool WinShelloutProcessing::CommandRunning(void)
  {
    if (!m_ProcessRunning)
      return false;
    return WaitForSingleObject(m_ProcessHandle, 0) == WAIT_TIMEOUT;
  }

  int WinShelloutProcessing::ProcessID(void)
  {
    if (!WinShelloutProcessing::CommandRunning())
      return 0;
    return m_ProcessId;
  }

  bool WinShelloutProcessing::KillCommand(int timeout, bool force)
  {
    // a program let go (No Shellout Wait) does not count as running here, so it is never killed
    if (!WinShelloutProcessing::CommandRunning())
      return true;
    TerminateProcess(m_ProcessHandle, 1);
    return WaitForSingleObject(m_ProcessHandle, timeout * 1000) != WAIT_TIMEOUT;
  }

  int WinShelloutProcessing::CollectCommand(void)
  {
    if (m_ProcessRunning == false)
    {
      // a program that was started and let go (No Shellout Wait) is collected once as a
      // command that returned 0, with no output; after that, as before, nothing is running
      if (m_ProcessLetGo)
      {
        m_ProcessLetGo = false;
        return 0;
      }
      return -2;
    }
    if (WinShelloutProcessing::CommandRunning())
      return -1;
    GetExitCodeProcess(m_ProcessHandle, &m_ExitCode);
    CloseHandle (m_ProcessHandle) ;
    CloseHandle (m_ThreadHandle) ;
    m_ProcessRunning = false;
    return m_ExitCode;
  }

  int WinShelloutProcessing::CollectCommand(string& output)
  {
    if (m_ProcessRunning == false && m_LastError != 0)
    {
      output = "Error: failed to run command '" + m_Command + "' - " + SystemErrorText (m_LastError, m_Command);
      return 1;
    }
    return CollectCommand();
  }

  bool WinShelloutProcessing::CommandPermitted(const string& command, const string& parameters)
  {
    // this may change during a render, so we check it in real time
    return pov_frontend::ShelloutsPermitted();
  }
}

namespace vfe
{
  //////////////////////////////////////////////////////////////
  // Memory-mapped file (shared display buffer, +SM)
  //////////////////////////////////////////////////////////////

  struct MappedFile::Data final
  {
      void* data;
      std::size_t size;
      std::string errorText;
      Data() : data(nullptr), size(0) {}
  };

  static std::string WindowsErrorText(const char* what, DWORD err)
  {
      return std::string(what) + ": " + std::system_category().message(int(err));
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
      if ((size > std::numeric_limits<SIZE_T>::max()) ||
          (size > std::uint_least64_t(std::numeric_limits<LONGLONG>::max())))
      {
          mpData->errorText = "file too large for this build";
          return false;
      }

      // The name is passed to the system exactly as `TestAccessAllowed()` checks it
      // (and as the output image is opened): as a narrow string. Opening the wide
      // name instead would let a name with characters outside Latin-1 be checked
      // as one path and opened as another.
      // TODO - use the wide name once the I/O restriction check works with it.
      const std::string name = UCS2toASCIIString(fileName);

      // Other processes must be able to open, map and eventually delete the file
      // while we have it open. The security flags stop a named pipe server from
      // acting on our behalf; such files are refused below anyway.
      HANDLE file = CreateFileA(name.c_str(),
                                GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                nullptr);
      if (file == INVALID_HANDLE_VALUE)
      {
          mpData->errorText = WindowsErrorText("cannot open file", GetLastError());
          return false;
      }
      // Note whether we created the file, so that a failure can remove it again.
      const bool existed = (GetLastError() == ERROR_ALREADY_EXISTS);
      const bool created = !existed && (GetFileType(file) == FILE_TYPE_DISK);

      LARGE_INTEGER originalSize;
      originalSize.QuadPart = 0;
      bool grow = false;
      DWORD err = ERROR_SUCCESS;
      const char* what = nullptr;
      void* data = nullptr;

      BY_HANDLE_FILE_INFORMATION info;
      if (GetFileType(file) != FILE_TYPE_DISK)
          mpData->errorText = "not a regular file";
      else if (!GetFileSizeEx(file, &originalSize) || !GetFileInformationByHandle(file, &info))
          what = "cannot query file";
      else
      {
          grow = (std::uint_least64_t(originalSize.QuadPart) < size);
          DWORD bytesReturned;
          FILE_SET_SPARSE_BUFFER notSparse;
          notSparse.SetSparse = FALSE;
          LARGE_INTEGER newSize;
          newSize.QuadPart = LONGLONG(size);
          // Writing to a page of a sparse file that has no disk space behind it on
          // a full disk raises an exception; making the file non-sparse allocates
          // the space, as growing a non-sparse file does.
          if ((info.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE) &&
              !DeviceIoControl(file, FSCTL_SET_SPARSE, &notSparse, sizeof(notSparse), nullptr, 0, &bytesReturned, nullptr))
              what = "cannot allocate sparse file";
          else if (grow && (!SetFilePointerEx(file, newSize, nullptr, FILE_BEGIN) || !SetEndOfFile(file)))
              what = "cannot set file size";
          else
          {
              ULARGE_INTEGER mapSize;
              mapSize.QuadPart = size;
              HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READWRITE, mapSize.HighPart, mapSize.LowPart, nullptr);
              if (mapping == nullptr)
                  what = "cannot map file";
              else
              {
                  data = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, SIZE_T(size));
                  if (data == nullptr)
                      what = "cannot map file";
                  err = GetLastError();
                  // The view keeps its own references to the mapping and the file.
                  CloseHandle(mapping);
              }
          }
          if (what != nullptr && err == ERROR_SUCCESS)
              err = GetLastError();
      }
      if (what != nullptr)
          mpData->errorText = WindowsErrorText(what, err);

      if (data == nullptr)
      {
          // Leave no trace of the attempt: remove a file we created, and give a
          // file we grew its old size back.
          if (!created && grow)
          {
              if (SetFilePointerEx(file, originalSize, nullptr, FILE_BEGIN))
                  (void)SetEndOfFile(file);
          }
          CloseHandle(file);
          if (created)
              (void)DeleteFileA(name.c_str());
          return false;
      }

      CloseHandle(file);

      mpData->data = data;
      mpData->size = std::size_t(size);
      return true;
  }

  void MappedFile::Close()
  {
      if (mpData->data != nullptr)
      {
          (void)UnmapViewOfFile(mpData->data);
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
}
