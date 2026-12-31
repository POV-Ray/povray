//******************************************************************************
///
/// @file vfe/unix/unixconsole.cpp
///
/// Adapted from @ref vfe/win/console/winconsole.cpp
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

// C++ variants of C standard header files
#include <csignal>
#include <cstdlib>
#include <cstring>

// C++ standard header files
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// Boost library files
#include <boost/algorithm/string.hpp>

// Other library header files
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/select.h>

// from directory "vfe"
#include "vfe.h"

// from directory "unix"
#include "disp.h"
#include "disp_text.h"
#include "disp_window.h"
#include "disp_sdl.h"
#ifdef HAVE_LIBX11
#include "disp_x11.h"
#endif

// from directory "source"
#include "backend/povray.h"
#include "backend/control/benchmark.h"
#include "base/builtinfiles.h"
#include "base/version_build.h"

namespace pov_frontend
{
    std::shared_ptr<Display> gDisplay;
    std::mutex gDisplayMutex;
}
// end of namespace pov_frontend

using namespace vfe;
using namespace vfePlatform;

enum DispMode
{
    DISP_MODE_NONE,
    DISP_MODE_TEXT,
    DISP_MODE_WINDOW
};

static DispMode gDisplayMode;

enum ReturnValue
{
    RETURN_OK=0,
    RETURN_ERROR,
    RETURN_USER_ABORT
};

static bool gCancelRender = false;

// for handling asynchronous (external) signals: the signals received that the main thread has not
// looked at yet. (A single slot here lost a signal whenever another one followed it before the main
// thread looked: an interrupt sent to the process group while a shell-out command was running was
// wiped out by the SIGCHLD of that command ending, and the render went on.) Emptied in main() before
// the signal thread starts.
static sigset_t gSignalsReceived;
static std::mutex gSignalMutex;
static volatile bool gTerminateSignalHandler = false;


static void SignalHandler (void)
{
    sigset_t  sigset;
    timespec  timeout;
    int       signum;

    sigfillset(&sigset);
    timeout.tv_sec  = 0;
    timeout.tv_nsec = 10000000; // 10 ms

    while(!gTerminateSignalHandler)
    {
        // Wait till a signal is caught.
#ifdef HAVE_SIGTIMEDWAIT
        signum = sigtimedwait(&sigset, nullptr, &timeout);
        if (signum == -1)
            continue; // Error. Presumably timed out; check whether to end the task.
#else
        if (sigwait(&sigset, &signum) != 0)
            continue;
#endif

        // Got a signal.
        std::lock_guard<std::mutex> lock(gSignalMutex);
        sigaddset(&gSignalsReceived, signum);
    }
}


static void ProcessSignal (void)
{
    sigset_t received;

    {
        std::lock_guard<std::mutex> lock(gSignalMutex);
        received = gSignalsReceived;
        sigemptyset(&gSignalsReceived);
    }

#ifdef SIGQUIT
    if (sigismember(&received, SIGQUIT) == 1)
    {
        fprintf(stderr, "\n%s: received signal SIGQUIT: Quit; requested render cancel\n", PACKAGE);
        gCancelRender = true;
    }
#endif
#ifdef SIGTERM
    if (sigismember(&received, SIGTERM) == 1)
    {
        fprintf(stderr, "\n%s: received signal SIGTERM: Termination; requested render cancel\n", PACKAGE);
        gCancelRender = true;
    }
#endif
#ifdef SIGINT
    if (sigismember(&received, SIGINT) == 1)
    {
        fprintf(stderr, "\n%s: received signal SIGINT: Interrupt; requested render cancel\n", PACKAGE);
        gCancelRender = true;
    }
#endif
#ifdef SIGPIPE
    if (sigismember(&received, SIGPIPE) == 1)
    {
        fprintf(stderr, "\n%s: received signal SIGPIPE: Broken pipe; requested render cancel\n", PACKAGE);
        gCancelRender = true;
    }
#endif

    // SIGCHLD: for now, ignore this (side-effect of the shell-out code).
    // once properly implemented, the shell-out code would want to know this has happened, though.
}

static vfeDisplay *UnixDisplayCreator (unsigned int width, unsigned int height, vfeSession *session, bool visible)
{
    std::shared_ptr<UnixDisplay> display = GetRenderWindow () ;
    switch (gDisplayMode)
    {
        case DISP_MODE_WINDOW:
            if (display != nullptr && display->GetWidth() == width && display->GetHeight() == height)
            {
                // the next frame of an animation: it starts from the picture the window is showing
                UnixDisplay *p = new UnixWindowDisplay (width, height, session, false) ;
                if (p->TakeOver (display.get()))
                    return p;
                delete p;
            }
            return new UnixWindowDisplay (width, height, session, visible) ;
            break;
        case DISP_MODE_TEXT:
            return new UnixTextDisplay (width, height, session, visible) ;
            break;
        default:
            return nullptr;
    }
}

static void PrintStatus (vfeSession *session)
{
    // TODO -- when invoked while processing "--help" command-line switch,
    //         GNU/Linux customs would be to print to stdout (among other differences).

    std::string str;
    vfeSession::MessageType type;
    static vfeSession::MessageType lastType = vfeSession::mUnclassified;

    while (session->GetNextCombinedMessage (type, str))
    {
        if (type != vfeSession::mGenericStatus)
        {
            if (lastType == vfeSession::mGenericStatus)
                fprintf (stderr, "\n") ;
            fprintf (stderr, "%s\n", str.c_str());
        }
        else
            fprintf (stderr, "%s\r", str.c_str());
        lastType = type;
    }
}

// Whether a preview window is there to take the p and q keys.
static bool HasPreviewWindow (void)
{
    std::shared_ptr<UnixDisplay> window = GetRenderWindow();
    return (window != nullptr) && window->HasWindow();
}

static void PrintStatusChanged (vfeSession *session, State force = kUnknown)
{
    if (force == kUnknown)
        force = session->GetBackendState();
    switch (force)
    {
        case kParsing:
            fprintf (stderr, "==== [Parsing...] ==========================================================\n");
            break;
        case kRendering:
            if (HasPreviewWindow())
            {
                fprintf (stderr, "==== [Rendering... Press p to pause, q to quit] ============================\n");
            }
            else
            {
                fprintf (stderr, "==== [Rendering...] ========================================================\n");
            }
            break;
        case kPausedRendering:
            if (HasPreviewWindow())
            {
                fprintf (stderr, "==== [Paused... Press p to resume] =========================================\n");
            }
            else
            {
                fprintf (stderr, "==== [Paused...] ===========================================================\n");
            }
            break;
        default:
            // Do nothing special.
            break;
    }
}

static void PrintVersion(void)
{
    // TODO -- GNU/Linux customs would be to print to stdout (among other differences).

    fprintf(stderr,
        "%s %s\n\n"
        "%s\n%s\n%s\n"
        "%s\n%s\n%s\n\n",
        PACKAGE_NAME, POV_RAY_VERSION,
        DISTRIBUTION_MESSAGE_1, DISTRIBUTION_MESSAGE_2, DISTRIBUTION_MESSAGE_3,
        POV_RAY_COPYRIGHT, DISCLAIMER_MESSAGE_1, DISCLAIMER_MESSAGE_2
    );
    fprintf(stderr,
        "Built-in features:\n"
        "  I/O restrictions:          %s\n"
        "  Preview window:            %s\n"
        "  Supported image formats:   %s\n"
        "  Unsupported image formats: %s\n\n",
        BUILTIN_IO_RESTRICTIONS, BUILTIN_XWIN_DISPLAY, BUILTIN_IMG_FORMATS, MISSING_IMG_FORMATS
    );
    fprintf(stderr,
        "Compilation settings:\n"
        "  Build architecture:  %s\n"
        "  Built/Optimized for: %s\n"
        "  Compiler vendor:     %s\n"
        "  Compiler version:    %s\n"
        "  Compiler flags:      %s\n",
        BUILD_ARCH, BUILT_FOR, COMPILER_VENDOR, COMPILER_VERSION, CXXFLAGS
    );
}

static void PrintGeneration(void)
{
    fprintf(stdout, "%s\n", POV_RAY_GENERATION POV_RAY_BETA_SUFFIX);
}

static void ErrorExit(vfeSession *session)
{
    // The messages still waiting say what is wrong and where, for example the file and the line of a mistake
    // in an INI file. The error string alone does not.
    const std::string error(session->GetErrorString());
    bool printed = false;
    vfeSession::MessageType type;
    std::string str;

    while (session->GetNextNonStatusMessage(type, str))
    {
        fprintf(stderr, "%s\n", str.c_str());
        if (str == error)
            printed = true;
    }
    if (!printed)
        fprintf(stderr, "%s\n", error.c_str());
    session->Shutdown();
    delete session;
    std::exit(RETURN_ERROR);
}

// the width of the terminal the console output (stderr) goes to, or 0 if it is
// not a terminal (a pipe or a file) or its width cannot be found
static int GetTerminalWidth(void)
{
#ifdef TIOCGWINSZ
    struct winsize size;
    if (isatty(STDERR_FILENO) && (ioctl(STDERR_FILENO, TIOCGWINSZ, &size) == 0))
        return size.ws_col;
#endif
    return 0;
}

static void CancelRender(vfeSession *session)
{
    session->CancelRender();  // request the backend to cancel
    PrintStatus (session);
    while (session->GetBackendState() != kReady)  // wait for the render to effectively shut down
        Delay(10);
    PrintStatus (session);
}

static void PauseWhenDone(vfeSession *session, UnixDisplay *window)
{
    window->UpdateScreen(true);
    window->PauseWhenDoneNotifyStart();
    while (window->PauseWhenDoneResumeIsRequested() == false)
    {
        ProcessSignal();
        if (gCancelRender)
            break;
        else
            Delay(10);
    }
    window->PauseWhenDoneNotifyEnd();
}

// The main loop's wait for something to do: an event of the session, or the time to look after the
// preview window again. While the frames of a real-time render come in, the wait is for the next
// frame instead, so that it is shown as soon as it is finished, and the session is only asked.
static vfeStatusFlags WaitForStatus(vfeSession *session)
{
    if (UnixWindowDisplay::RealTimeRender())
    {
        UnixWindowDisplay::WaitForFrame();
        return session->GetStatus(true, 0);
    }
    return session->GetStatus(true, UnixWindowDisplay::PollInterval());
}

// Chooses the preview window and connects to its window system. This is done here, on the main
// thread and before the render starts, because the main thread is the one that opens the window,
// shows the picture and reads the keys, and because the frontend thread needs the size of the
// screen when it makes the first display.
static void ConnectPreview(vfeUnixSession *session)
{
    std::string choice = session->GetUnixOptions()->QueryOptionString("display", "preview");
    bool scaled = session->GetUnixOptions()->isOptionSet("display", "scaled");
    bool built = false;
    bool trySDL = true;
    std::string error, firstError;

    gDisplayMode = DISP_MODE_TEXT;
    boost::to_lower(choice);
    if ((choice == "text") || !session->GetBoolOption("Display", true))
        return;

    // With no preview named, X11 comes first. Where no X display is named at all, SDL is tried
    // next: it may still find a screen, for instance on a Wayland desktop that runs no X server.
    // Where a display is named and does not answer, SDL would only ask the same server again,
    // and has no limit on how long it waits.
#ifdef HAVE_LIBX11
    if (choice.empty() || (choice == "x11"))
    {
        built = true;
        if (UnixWindowDisplay::Connect(new X11PreviewBackend, scaled, error))
        {
            gDisplayMode = DISP_MODE_WINDOW;
            return;
        }
        firstError = error;
        const char *named = std::getenv("DISPLAY");
        trySDL = (named == nullptr) || (*named == 0);
    }
#endif
#ifdef HAVE_LIBSDL
    if ((choice == "sdl") || (choice.empty() && trySDL))
    {
        built = true;
        if (UnixWindowDisplay::Connect(new SDLPreviewBackend, scaled, error))
        {
            gDisplayMode = DISP_MODE_WINDOW;
            return;
        }
        if (firstError.empty())
            firstError = error;
    }
#endif
    // Why there is no window is said only where one could be expected: a preview was asked for
    // by name, or the environment names a screen. A run on a machine without any screen, with
    // the display on only because the default INI file says so, has nothing to be told.
    const char *x11Screen = std::getenv("DISPLAY");
    const char *waylandScreen = std::getenv("WAYLAND_DISPLAY");

    if (choice.empty() && ((x11Screen == nullptr) || (*x11Screen == 0)) && ((waylandScreen == nullptr) || (*waylandScreen == 0)))
        return;

    if (built)
        UnixWindowDisplay::NoPreview(firstError);
    else if (!choice.empty())
        UnixWindowDisplay::NoPreview("this build has no '" + choice + "' preview");
}

static ReturnValue WriteIncludes(const std::string& dir)
{
    if (dir.empty())
    {
        fprintf(stderr, "%s: --write-includes needs a directory, as in --write-includes=DIR (. for the current directory)\n", PACKAGE);
        return RETURN_ERROR;
    }

    pov_base::WriteBuiltinFilesResult result = pov_base::WriteBuiltinFiles(SysToUCS2String(dir.c_str()));

    for (std::vector<std::string>::const_iterator i = result.written.begin(); i != result.written.end(); i++)
        fprintf(stderr, "%s: wrote %s\n", PACKAGE, i->c_str());
    for (std::vector<std::string>::const_iterator i = result.existing.begin(); i != result.existing.end(); i++)
        fprintf(stderr, "%s: %s already exists\n", PACKAGE, i->c_str());

    if (result.ok)
    {
        fprintf(stderr, "%s: wrote the %u built-in standard include files (%lu bytes) to %s\n",
                PACKAGE, (unsigned int)result.written.size(), (unsigned long)result.bytes, dir.c_str());
        return RETURN_OK;
    }

    fprintf(stderr, "%s: %s\n", PACKAGE, result.message.c_str());
    return RETURN_ERROR;
}

static ReturnValue PrepareBenchmark(vfeSession *session, vfeRenderOptions& opts, std::string& ini, std::string& pov, int argc, char **argv)
{
    // parse command-line options
    while (*++argv)
    {
        std::string s = std::string(*argv);
        boost::to_lower(s);
        // set number of threads to run the benchmark
        if (boost::starts_with(s, "+wt") || boost::starts_with(s, "-wt"))
        {
            s.erase(0, 3);
            int n = std::atoi(s.c_str());
            if (n)
                opts.SetThreadCount(n);
            else
                fprintf(stderr, "%s: ignoring malformed '%s' command-line option\n", PACKAGE, *argv);
        }
        // add library path
        else if (boost::starts_with(s, "+l") || boost::starts_with(s, "-l"))
        {
            // the path as given, not the lower-cased copy that recognised the option
            opts.AddLibraryPath(std::string(*argv + 2));
        }
    }

    int benchversion = pov::Get_Benchmark_Version();
    fprintf(stderr, "\
%s %s\n\n\
Entering the standard POV-Ray %s benchmark version %x.%02x.\n\n\
This built-in benchmark renders a scene held in the program, and needs no\n\
installed files.  There will be neither display nor file output, and\n\
any additional command-line option except setting the number of render\n\
threads (+wtN for N threads) and library paths (+Lpath) will be ignored.\n\
To get an accurate benchmark result you might consider running POV-Ray\n\
with the Unix 'time' command (e.g. 'time povray -benchmark').\n\n\
The benchmark will run using %d render thread(s).\n\
Press <Enter> to continue or <Ctrl-C> to abort.\n\
",
        PACKAGE_NAME, POV_RAY_VERSION_INFO,
        VERSION_BASE, benchversion / 256, benchversion % 256,
        opts.GetThreadCount()
    );

    // wait for user input from stdin (including abort signals)
    while (true)
    {
        ProcessSignal();
        if (gCancelRender)
        {
            fprintf(stderr, "Render cancelled by user\n");
            return RETURN_USER_ABORT;
        }

        fd_set readset;
        struct timeval tv = {0,0};  // no timeout
        FD_ZERO(&readset);
        FD_SET(STDIN_FILENO, &readset);
        if (select(STDIN_FILENO+1, &readset, nullptr, nullptr, &tv) < 0)
            break;
        if (FD_ISSET(STDIN_FILENO, &readset))  // user input is available
        {
            char s[3];
            read(STDIN_FILENO, s, 1);         // read till <ENTER> is hit
            tcflush(STDIN_FILENO, TCIFLUSH);  // discard unread data
            break;
        }
        Delay(20);
    }

    // the scene and INI file are read from memory (see pov::Register_Benchmark_Files())
    ini = "<builtin>/benchmark.ini";
    pov = "<builtin>/benchmark.pov";
    fprintf(stderr, "Running standard POV-Ray benchmark version %x.%02x\n", benchversion / 256, benchversion % 256);

    return RETURN_OK;
}

static void TerminateSignalHandler(std::thread* sigthread)
{
    gTerminateSignalHandler = true;
#ifdef HAVE_SIGTIMEDWAIT
    // `std::thread`s must be `join`ed or `detach`ed before destruction,
    // otherwise their destructor causes ungraceful termination of the entire
    // program.
    sigthread->join();
#else
    // `std::thread`s must be `join`ed or `detach`ed before destruction,
    // otherwise their destructor causes ungraceful termination of the entire
    // program. `join` is not an option because we can't reliably make the
    // thread terminate itself, so we must trust the OS that it will kill any
    // `detach`ed threads when their parent process exits.
    // TODO - This is a hackish solution.
    sigthread->detach();
#endif
}

int main (int argc, char **argv)
{
    vfeUnixSession   *session;
    vfeStatusFlags    flags;
    vfeRenderOptions  opts;
    ReturnValue       retval = RETURN_OK;
    bool              running_benchmark = false;
    std::string       bench_ini_name;
    std::string       bench_pov_name;
    sigset_t          sigset;
    std::thread*      sigthread;
    char **           argv_copy=argv; /* because argv is updated later */
    int               argc_copy=argc; /* because it might also be updated */

    /*fprintf(stderr, "%s: This is a RELEASE CANDIDATE version of POV-Ray. General distribution is discouraged.\n", PACKAGE);*/

    // block some signals for this thread as well as those created afterwards
    sigemptyset(&sigset);

#ifdef SIGQUIT
    sigaddset(&sigset, SIGQUIT);
#endif
#ifdef SIGTERM
    sigaddset(&sigset, SIGTERM);
#endif
#ifdef SIGINT
    sigaddset(&sigset, SIGINT);
#endif
#ifdef SIGPIPE
    sigaddset(&sigset, SIGPIPE);
#endif
#ifdef SIGCHLD
    sigaddset(&sigset, SIGCHLD);
#endif

    pthread_sigmask(SIG_BLOCK, &sigset, nullptr);

    // create the signal handling thread
    sigemptyset(&gSignalsReceived);
    sigthread = new std::thread(SignalHandler);

    session = new vfeUnixSession();

    // unless an environment variable sets the console width, wrap the console
    // output at the width of the terminal it goes to (80 if it goes to a pipe
    // or a file); the width is read once, so resizing the window later has no
    // effect on this run
    if ((std::getenv("POVRAY_CONSOLE_COLUMNS") == nullptr) && (std::getenv("POVRAY_TEXTSTREAM_COLUMNS") == nullptr))
    {
        int width = GetTerminalWidth();
        if (width > 0)
            session->SetConsoleWidth(width);
    }

    if (session->Initialize(nullptr, nullptr) != vfeNoError)
        ErrorExit(session);

    // display mode registration; which preview is used is settled once the options are known
    UnixWindowDisplay::Register(session);
    UnixTextDisplay::Register(session);
    gDisplayMode = DISP_MODE_TEXT;

    // default number of work threads: number of CPUs or 4
    int nthreads = 1;
#ifdef _SC_NPROCESSORS_ONLN  // online processors
    nthreads = sysconf(_SC_NPROCESSORS_ONLN);
#endif
#ifdef _SC_NPROCESSORS_CONF  // configured processors
    if (nthreads < 2)
        nthreads = sysconf(_SC_NPROCESSORS_CONF);
#endif
    if (nthreads < 2)
        nthreads = 4;
    opts.SetThreadCount(nthreads);

    // `--write-includes` with an empty or missing directory is an error, not an option left unset
    bool writeIncludesGiven = false;
    for (int i = 1; (i < argc) && !writeIncludesGiven; i++)
        writeIncludesGiven = (strcmp(argv[i], "--write-includes") == 0) || (strncmp(argv[i], "--write-includes=", 17) == 0);

    // process command-line options
    session->GetUnixOptions()->ProcessOptions(&argc, &argv);
    if (session->GetUnixOptions()->isOptionSet("general", "help"))
    {
        session->Shutdown() ;
        PrintStatus (session) ;
        // TODO: general usage display (not yet in core code)
        session->GetUnixOptions()->PrintOptions();
        TerminateSignalHandler(sigthread);
        delete sigthread;
        delete session;
        return RETURN_OK;
    }
    else if (session->GetUnixOptions()->isOptionSet("general", "version"))
    {
        session->Shutdown() ;
        PrintVersion();
        TerminateSignalHandler(sigthread);
        delete sigthread;
        delete session;
        return RETURN_OK;
    }
    else if (session->GetUnixOptions()->isOptionSet("general", "generation"))
    {
        session->Shutdown();
        PrintGeneration();
        TerminateSignalHandler(sigthread);
        delete sigthread;
        delete session;
        return RETURN_OK;
    }
    else if (writeIncludesGiven)
    {
        retval = WriteIncludes(session->GetUnixOptions()->QueryOptionString("general", "write-includes"));
        session->Shutdown();
        TerminateSignalHandler(sigthread);
        delete sigthread;
        delete session;
        return retval;
    }
    else if (session->GetUnixOptions()->isOptionSet("general", "benchmark"))
    {
        retval = PrepareBenchmark(session, opts, bench_ini_name, bench_pov_name, argc, argv);
        if (retval == RETURN_OK)
            running_benchmark = true;
        else
        {
            session->Shutdown();
            TerminateSignalHandler(sigthread);
            delete sigthread;
            delete session;
            return retval;
        }
    }

    // process INI settings
    if (running_benchmark)
    {
        // read only the provided INI file and set minimal lib paths
        opts.AddLibraryPath(std::string(POVLIBDIR "/include"));
        opts.AddINI(bench_ini_name.c_str());
        opts.SetSourceFile(bench_pov_name.c_str());
    }
    else
    {
        char *s = std::getenv ("POVINC");
        session->SetDisplayCreator(UnixDisplayCreator);
        if (!session->GetUnixOptions()->Process_povray_ini(opts))
        {
            session->Shutdown();
            delete session;
            return RETURN_ERROR;
        }
        if (s != nullptr)
            opts.AddLibraryPath (s);
        while (*++argv)
            opts.AddCommand (*argv);
    }

    // show the settings instead of rendering; what stops a render stops this too, after they have been shown if possible
    if (!running_benchmark && session->GetUnixOptions()->isOptionSet("general", "print-effective-config"))
    {
        session->RecordOptions(true);
        const int error = session->SetOptions(opts);
        if ((error == vfeNoError) || (error == vfeNoInputFile))
            session->GetUnixOptions()->PrintEffectiveConfig(opts, error == vfeNoError);
        fflush(stdout);
        if (error != vfeNoError)
            ErrorExit(session);

        // the warnings that a render with these settings would print
        vfeSession::MessageType type;
        std::string str;
        while (session->GetNextNonStatusMessage(type, str))
            fprintf(stderr, "%s\n", str.c_str());

        session->Shutdown();
        delete session;
        return RETURN_OK;
    }

    // set all options and start rendering
    if (session->SetOptions(opts) != vfeNoError)
    {
        fprintf(stderr,"\nProblem with option setting\n");
        for(int loony=0;loony<argc_copy;loony++)
        {
            fprintf(stderr,"%s%c",argv_copy[loony],loony+1<argc_copy?' ':'\n');
        }
        ErrorExit(session);
    }
    if (!running_benchmark)
        ConnectPreview(session);

    // A real-time render goes on until it is stopped, and shows its frames in the preview window.
    // Without one (the text display, -D, no screen) it would run unseen and could be stopped only
    // by a signal, so it is not started, unless its frames go to a shared display buffer (+SM).
    if (!running_benchmark && session->GetBoolOption("Real_Time_Raytracing", false))
    {
#ifdef RTR_HACK
        // (an empty name turns the buffer off)
        if (!UnixWindowDisplay::Connected() && session->GetOptions().GetOptions().TryGetUCS2String(kPOVAttrib_SharedMemory, "").empty())
        {
            fprintf(stderr, "%s: real-time raytracing (+RTR) shows its frames in the preview window, and there is none; not rendering.\n", PACKAGE);
            session->Shutdown();
            UnixWindowDisplay::Disconnect();
            TerminateSignalHandler(sigthread);
            delete sigthread;
            delete session;
            return RETURN_ERROR;
        }
#else
        fprintf(stderr, "%s: this build has no real-time raytracing; +RTR renders the scene once.\n", PACKAGE);
#endif
    }

    if (session->StartRender() != vfeNoError)
        ErrorExit(session);

    // set inter-frame pause for animation
    if (session->RenderingAnimation() && session->GetBoolOption("Pause_When_Done", false))
        session->PauseWhenDone(true);

    // for that pause: whether a frame has been completed that is followed by another, which has not
    // been started yet, and whether the user has asked for the next one
    bool frameCompleted = false;
    bool nextFrameWanted = false;

    // main render loop
    session->SetEventMask(stBackendStateChanged);  // immediately notify this event
    // with a preview window open, look after it often enough for the picture and the keys to feel
    // live, and for each frame while the frames of a real-time render come in
    while (((flags = WaitForStatus(session)) & stRenderShutdown) == 0)
    {
        ProcessSignal();
        if (gCancelRender)
        {
            CancelRender(session);
            break;
        }

        if (flags & stAnimationStatus)
            fprintf(stderr, "\nRendering frame %d of %d (#%d)\n", session->GetCurrentFrame(), session->GetTotalFrames(), session->GetCurrentFrameId());
        if (flags & stAnyMessage)
            PrintStatus (session);
        if (flags & stBackendStateChanged)
            PrintStatusChanged (session);

        // our own reference: the frontend thread replaces the render window between frames
        std::shared_ptr<UnixDisplay> window = GetRenderWindow();

        if (window != nullptr)
        {
            // early exit
            if (window->HandleEvents())
            {
                gCancelRender = true;  // will set proper return value
                CancelRender(session);
                break;
            }

            window->UpdateScreen();
        }

        // inter-frame pause
        if (flags & stAnimationStatus)
            frameCompleted = nextFrameWanted = false;
        if (((flags & stAnimationFrameCompleted) != 0) && (session->GetCurrentFrame() < session->GetTotalFrames()))
            frameCompleted = true;
        // A completed frame is reported before its post-frame command is run and its scene is
        // closed, either of which can take long. The pause begins only after that, and a request
        // to resume that comes too early is given up after a few seconds.
        if (frameCompleted
        && session->GetPauseWhenDone()
        && session->GetBackendState() == kPausedRendering
        && session->Failed() == false)
        {
            // The backend now waits to be resumed. Without a render window there is no key to
            // wait for, so the animation goes on at once rather than stopping after this frame.
            if ((window != nullptr) && !nextFrameWanted)
                PauseWhenDone(session, window.get());
            nextFrameWanted = true;
            // (if it could not be resumed, it is tried again in the next round)
            if (! gCancelRender && session->Resume())
                frameCompleted = nextFrameWanted = false;
        }
    }

    // pause when done for single or last frame of an animation
    std::shared_ptr<UnixDisplay> window = GetRenderWindow();
    if (session->Failed() == false && window != nullptr && session->GetBoolOption("Pause_When_Done", false))
    {
        PrintStatusChanged(session, kPausedRendering);
        PauseWhenDone(session, window.get());
        gCancelRender = false;
    }

    if (session->Succeeded() == false)
        retval = gCancelRender ? RETURN_USER_ABORT : RETURN_ERROR;
    session->Shutdown();
    PrintStatus (session);
    UnixWindowDisplay::Disconnect();
    TerminateSignalHandler(sigthread);
    delete sigthread;
    delete session;

    return retval;
}
