//******************************************************************************
///
/// @file tests/source/tests_shellout.cpp
///
/// POV-Ray unit tests for the shell-out commands (@ref frontend/shelloutprocessing.h):
/// how a command is split from its parameters, the `%` substitutions, the order of events,
/// and what happens after a command returns (the return actions).
///
/// The options are given as INI text and go through the real option parser, as a user gives
/// them. The platform part of @ref pov_frontend::ShelloutProcessing is a stand-in that runs
/// nothing: it records each command it is asked to execute and returns the result code the
/// test has set for it. A small driver calls the class in the order `vfe/vfe.cpp` does.
///
/// The documented rule is the user manual, section 3.2.6 "Shell-out to Operating System"
/// (`doc/html/r3_2.html`), and after it the comments in `shelloutprocessing.h`.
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
#include <cstdarg>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/pov_err.h"
#include "base/stringutilities.h"
#include "base/textstream.h"
#include "frontend/processrenderoptions.h"
#include "frontend/shelloutprocessing.h"
#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;
using namespace pov_frontend;

namespace
{

typedef ShelloutProcessing SP;

//------------------------------------------------------------------------------

/// The real render option parser, reading one INI file from memory.
class IniOptions : public ProcessRenderOptions
{
    public:
        std::string content;
        std::vector<std::string> errors;

    protected:
        virtual void ParseError(const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record(format, marker);
            va_end(marker);
        }

        virtual void ParseErrorAt(ITextStream *, const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record(format, marker);
            va_end(marker);
        }

        virtual void ParseWarning(const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record(format, marker);
            va_end(marker);
        }

        virtual void ParseWarningAt(ITextStream *, const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record(format, marker);
            va_end(marker);
        }

        virtual ITextStream *OpenFileForRead(const char *filename, POVMSObjectPtr)
        {
            if (std::string(filename) != "test.ini")
                return nullptr;
            ITextStream::FilePos start;
            start.offset = 0;
            start.lineno = 1;
            return new IMemTextStream(ASCIItoUCS2String(filename).c_str(),
                                      reinterpret_cast<const unsigned char *>(content.data()), content.size(), start);
        }

    private:
        void Record(const char *format, va_list marker)
        {
            char buffer[1024];
            std::vsnprintf(buffer, sizeof(buffer), format, marker);
            errors.push_back(buffer);
        }
};

/// Parse INI text into a render options object, as a user's INI file would be.
std::shared_ptr<POVMS_Object> ParseIni(const std::string& content, bool expectOk = true, std::vector<std::string> *messages = nullptr)
{
    IniOptions options;
    options.content = content;
    POVMSObject obj;
    BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
    int err = options.ParseFile("test.ini", &obj);
    std::shared_ptr<POVMS_Object> result = std::make_shared<POVMS_Object>(obj); // takes ownership of obj
    if (expectOk)
    {
        BOOST_CHECK_EQUAL(err, kNoErr);
        BOOST_CHECK(options.errors.empty());
    }
    if (messages != nullptr)
        *messages = options.errors;
    return result;
}

//------------------------------------------------------------------------------

/// The platform part, standing in for a real one: it runs nothing, records every command it
/// is asked to execute, and returns the result code the test has set for that command.
class StandIn : public ShelloutProcessing
{
    public:
        StandIn(POVMS_Object& opts, const std::string& scene = "scene", unsigned int width = 320, unsigned int height = 240) :
            ShelloutProcessing(opts, scene, width, height),
            supported(true), runningPolls(0), pending(false), remaining(0)
        {}

        /// What ShelloutsSupported() says.
        bool supported;
        /// Commands CommandPermitted() refuses.
        std::set<std::string> refused;
        /// Result codes by entry ("command parameters"), and by command when no entry matches; else 0.
        std::map<std::string, int> codeFor;
        std::map<std::string, int> defaultCode;
        /// How many polls a started command reports itself as still running.
        int runningPolls;
        /// Every command executed, as "command parameters", in order; the driver adds its own lines.
        std::vector<std::string> ran;
        /// The parameter strings, in the same order.
        std::vector<std::string> params;

        virtual bool ShelloutsSupported() override { return supported; }
        virtual std::string LastShelloutResult() override { return lastOutput; }

        static std::string Entry(const std::string& cmd, const std::string& par)
        {
            return par.empty() ? cmd : cmd + " " + par;
        }

    protected:
        virtual bool ExecuteCommand(const std::string& cmd, const std::string& par) override
        {
            ran.push_back(Entry(cmd, par));
            params.push_back(par);
            pending = true;
            pendingCmd = cmd;
            pendingEntry = Entry(cmd, par);
            remaining = runningPolls;
            return true;
        }

        virtual bool CommandRunning() override
        {
            if (pending && (remaining > 0))
            {
                --remaining;
                return true;
            }
            return false;
        }

        virtual int CollectCommand(std::string& output) override
        {
            if (!pending)
                return -2;
            pending = false;
            output = lastOutput = "out:" + pendingCmd;
            std::map<std::string, int>::const_iterator i = codeFor.find(pendingEntry);
            if (i != codeFor.end())
                return i->second;
            i = defaultCode.find(pendingCmd);
            return (i != defaultCode.end()) ? i->second : 0;
        }

        virtual int CollectCommand() override
        {
            std::string output;
            return CollectCommand(output);
        }

        virtual bool CommandPermitted(const std::string& cmd, const std::string&) override
        {
            return refused.count(cmd) == 0;
        }

    private:
        bool pending;
        int remaining;
        std::string pendingCmd;
        std::string pendingEntry;
        std::string lastOutput;
};

/// Poll until no command runs, as the front end's state machine does.
void Wait(StandIn& sp)
{
    int polls = 0;
    while (sp.ShelloutRunning())
        BOOST_REQUIRE(++polls < 100);
}

std::string Str(int i)
{
    std::ostringstream s;
    s << i;
    return s.str();
}

/// Renders an animation of three frames, calling the class as `VirtualFrontEnd::Process()` and
/// `Stop()` in `vfe/vfe.cpp` do; the scene itself is the line "render <n>" in the record.
class Render
{
    public:
        Render(StandIn& s) : sp(s), frames(3), userStopInFrame(0), fatalInFrame(0), failed(false), userStopped(false) {}

        StandIn& sp;
        int frames;
        /// The frame during whose render the user stops POV-Ray, or 0.
        int userStopInFrame;
        /// The frame during whose render a fatal error occurs, or 0.
        int fatalInFrame;

        void Run()
        {
            int frame = 1;
            while (true)
            {
                // kStarting
                sp.SetFrameClock(frame, 0.5f * (frame - 1));
                if (!sp.SkipNextFrame())
                    sp.SetOutputFile("scene" + Str(frame) + ".png");
                bool hadPreScene = sp.HadPreScene();
                if (!Event(SP::preFrame))   // runs the pre-scene event instead the first time
                    break;
                if (Cancelled())
                    break;
                // kPreSceneShellout or kPreFrameShellout
                Wait(sp);
                if (Cancelled())
                    break;
                if (!hadPreScene)
                    continue;   // back to kStarting for the same frame
                if (sp.SkipNextFrame())
                {
                    sp.ran.push_back("skip " + Str(frame));
                    if (frame < frames)
                    {
                        ++frame;
                        continue;
                    }
                    break;
                }
                // kParsing, kRendering
                sp.ran.push_back("render " + Str(frame));
                if (frame == userStopInFrame)
                {
                    // Stop(): the user-abort event; the front end counts the render as failed
                    failed = userStopped = true;
                    Quiet(SP::userAbort);
                    break;
                }
                if (frame == fatalInFrame)
                {
                    failed = true;
                    break;
                }
                if (!Event(SP::postFrame))
                    break;
                if (Cancelled())
                    break;
                // kPostFrameShellout
                Wait(sp);
                if (Cancelled())
                    break;
                if (frame == frames)
                    break;
                if (sp.SkipAllFrames())
                    break;
                ++frame;
            }
            Finish();
        }

    private:
        bool failed;
        bool userStopped;

        /// ProcessEvent as kStarting and kRendering call it: a refused command is reported and
        /// does not fail the render; any other exception does.
        bool Event(SP::shelloutEvent e)
        {
            try
            {
                sp.ProcessEvent(e);
            }
            catch (pov_base::Exception& ex)
            {
                if (!ex.codevalid() || (ex.code() != kCannotOpenFileErr))
                {
                    failed = true;
                    return false;
                }
                sp.ran.push_back("refused");
            }
            return true;
        }

        /// ProcessEvent as kFailed, kStopped and Stop() call it: errors are ignored.
        void Quiet(SP::shelloutEvent e)
        {
            try { sp.ProcessEvent(e); }
            catch (pov_base::Exception&) { }
        }

        /// HandleShelloutCancel().
        bool Cancelled()
        {
            if (!sp.RenderCancelled())
                return false;
            if (sp.ExitCode() != 0)
                failed = true;
            return true;
        }

        /// kFailed, kStopped and kPostSceneShellout.
        void Finish()
        {
            if (userStopped)
            {
                // Here the driver departs from vfe.cpp on purpose: it waits for the user-abort
                // command to return, so that its return action is applied, and does not then send
                // the fatal-error event that vfe.cpp's kStopped sends for every failed render
                // (which a user stop is). Both are the front end's matters, not this class's.
                Wait(sp);
            }
            else if (failed)
                Quiet(SP::fatalError);  // kFailed
            if (sp.HadPreScene())
            {
                if (failed && !userStopped)
                    Quiet(SP::fatalError);
                if (!sp.HadPostScene())
                    Quiet(SP::postScene);
            }
            Wait(sp);
        }
};

//------------------------------------------------------------------------------
// The return actions: the manual's tables in section 3.2.6.3.

/// What a triggered return action does.
enum Outcome
{
    kContinue,          ///< nothing special: as I
    kSkipFrame,         ///< skip this frame: no render, no post-frame command; go on with the next frame
    kSkipToPostScene,   ///< skip all remaining frames, do the post-scene command, exit code 0
    kQuit,              ///< quit at once: no further shells, not even the post-scene command; exit code 0
    kUserAbort,         ///< do the user-abort command, exit code 2
    kFatalError         ///< do the fatal-error command, exit code 1
};

/// The four ordinary events, as the tables of 3.2.6.3 name them.
Outcome Documented(SP::shelloutEvent e, char action)
{
    switch (action)
    {
        case 'I': return kContinue;
        case 'Q': return kQuit;
        case 'U': return kUserAbort;
        case 'F': return kFatalError;
        default: break;
    }
    switch (e)
    {
        case SP::preScene:  return action == 'S' ? kSkipToPostScene : kQuit;    // A: "Works exactly like Q quit"
        case SP::preFrame:  return action == 'S' ? kSkipFrame : kSkipToPostScene;
        case SP::postFrame: return kSkipToPostScene;                             // "S or A"
        default:            return kContinue;                                    // post-scene: "the same as I"
    }
}

const char *EventName(SP::shelloutEvent e)
{
    switch (e)
    {
        case SP::preScene:   return "Pre_Scene";
        case SP::preFrame:   return "Pre_Frame";
        case SP::postFrame:  return "Post_Frame";
        case SP::postScene:  return "Post_Scene";
        case SP::userAbort:  return "User_Abort";
        default:             return "Fatal_Error";
    }
}

/// The command of each event, with the frame number as its parameter for the frame events.
const char *kCommands =
    "Pre_Scene_Command=pre\n"
    "Pre_Frame_Command=prefr %n\n"
    "Post_Frame_Command=postfr %n\n"
    "Post_Scene_Command=post\n"
    "User_Abort_Command=abort\n"
    "Fatal_Error_Command=fatal\n";

/// The record a three-frame render should leave when `e`'s command, in frame 2 for a frame
/// event, triggers outcome `o`.
std::vector<std::string> ExpectedRecord(SP::shelloutEvent e, Outcome o)
{
    std::vector<std::string> r;
    bool postScene = true;
    // what follows the command that triggered the outcome; true if no further frames are rendered
    struct After
    {
        static bool Do(Outcome o, std::vector<std::string>& r, bool& postScene)
        {
            switch (o)
            {
                case kQuit:
                    postScene = false;          // "Do no further shells, not even a Post_Scene_Command"
                    return true;
                case kUserAbort:
                    r.push_back("abort");       // "Do the User_Abort_Command, if any"
                    return true;                // post-scene command: pins current behaviour, no documented rule (it runs)
                case kFatalError:
                    r.push_back("fatal");       // "Do the Fatal_Error_Command, if any"
                    postScene = false;          // pins current behaviour, no documented rule (it does not run)
                    return true;
                case kSkipToPostScene:
                    return true;                // "Do the Post_Scene_Command, if any"
                default:
                    return false;
            }
        }
    };

    r.push_back("pre");
    bool stop = (e == SP::preScene) && After::Do(o, r, postScene);
    for (int f = 1; (f <= 3) && !stop; ++f)
    {
        r.push_back("prefr " + Str(f));
        if ((e == SP::preFrame) && (f == 2))
        {
            if (o == kSkipFrame)
            {
                r.push_back("skip 2");          // "Do not do the Post_Frame_Command. Proceed with the next frame."
                continue;
            }
            if ((stop = After::Do(o, r, postScene)))
                break;
        }
        r.push_back("render " + Str(f));
        r.push_back("postfr " + Str(f));
        if ((e == SP::postFrame) && (f == 2))
            stop = After::Do(o, r, postScene);
    }
    if (postScene)
    {
        r.push_back("post");
        if (e == SP::postScene)
            After::Do(o, r, postScene);
    }
    return r;
}

/// One case: the event, the action as written after `_Return=` (empty for none), and the
/// command's result code (in frame 2 for a frame event).
struct ReturnCase
{
    SP::shelloutEvent event;
    std::string action;
    int code;

    bool Negated() const { return !action.empty() && ((action[0] == '-') || (action[0] == '!')); }
    char Letter() const { return action.empty() ? 'I' : action[action.size() - 1]; }
    /// "take some appropriate action if the code is zero or non-zero"; `-` or `!` reverses it
    bool Triggered() const { return ((code != 0) != Negated()) && (Letter() != 'I'); }
    std::string Ini() const
    {
        std::string ini(kCommands);
        if (!action.empty())
            ini += std::string(EventName(event)) + "_Return=" + action + "\n";
        return ini;
    }
};

std::vector<ReturnCase> AllCases(SP::shelloutEvent e)
{
    static const char *actions[] = { "", "I", "S", "A", "Q", "U", "F",
                                         "-I", "-S", "-A", "-Q", "-U", "-F",
                                         "!I", "!S", "!A", "!Q", "!U", "!F" };
    std::vector<ReturnCase> cases;
    for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i)
        for (int code = 0; code <= 1; ++code)
        {
            ReturnCase c;
            c.event = e;
            c.action = actions[i];
            c.code = code;
            cases.push_back(c);
        }
    return cases;
}

/// Set the result codes: the command under test returns `c.code` where it is tested, and a
/// code that does not trigger its action everywhere else.
void SetCodes(StandIn& sp, const ReturnCase& c, const char *command, const std::string& entry)
{
    sp.defaultCode[command] = c.Negated() ? 1 : 0;
    sp.codeFor[entry] = c.code;
}

std::string Joined(const std::vector<std::string>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i)
        s += (i ? ", " : "") + v[i];
    return s;
}

/// Exit codes from the manual: "0 for success, 1 for fatal error and 2 for user abort".
int ExitCodeOf(Outcome o)
{
    return (o == kUserAbort) ? 2 : (o == kFatalError) ? 1 : 0;
}

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( Shellout )

    //--------------------------------------------------------------------------
    BOOST_AUTO_TEST_SUITE( ReturnActions )

        // On return from the pre-scene, pre-frame, post-frame and post-scene commands.
        BOOST_AUTO_TEST_CASE( OrdinaryEvents )
        {
            static const SP::shelloutEvent events[] = { SP::preScene, SP::preFrame, SP::postFrame, SP::postScene };
            static const char *commands[] = { "pre", "prefr", "postfr", "post" };
            static const char *entries[] = { "pre", "prefr 2", "postfr 2", "post" };
            for (int ev = 0; ev < 4; ++ev)
            {
                std::vector<ReturnCase> cases = AllCases(events[ev]);
                for (size_t i = 0; i < cases.size(); ++i)
                {
                    const ReturnCase& c = cases[i];
                    BOOST_TEST_CONTEXT(EventName(c.event) << "_Return=" << c.action << ", command returns " << c.code)
                    {
                        Outcome o = c.Triggered() ? Documented(c.event, c.Letter()) : kContinue;
                        std::shared_ptr<POVMS_Object> opts = ParseIni(c.Ini());
                        StandIn sp(*opts);
                        SetCodes(sp, c, commands[ev], entries[ev]);
                        Render(sp).Run();

                        BOOST_CHECK_EQUAL(Joined(sp.ran), Joined(ExpectedRecord(c.event, o)));
                        BOOST_CHECK_EQUAL(sp.ExitCode(), ExitCodeOf(o));
                        BOOST_CHECK_EQUAL(sp.RenderCancelled(), (o != kContinue) && (o != kSkipFrame));
                        // the skip flags: pre-frame S skips one frame (seen as "skip 2" in the record);
                        // pre-frame A and post-frame S or A skip the rest
                        if ((c.event == SP::preFrame) || (c.event == SP::postFrame))
                            BOOST_CHECK_EQUAL(sp.SkipAllFrames(), o == kSkipToPostScene);
                    }
                }
            }
        }

        // On return from the user-abort command: "F: Turn this user abort into a fatal error. Do
        // the Fatal_Error_Command, if any. Exit POV-Ray with error code 1. S, A, Q, or U: Proceed
        // with the user abort. Exit POV-Ray with error code 2."
        BOOST_AUTO_TEST_CASE( UserAbortCommand )
        {
            std::vector<ReturnCase> cases = AllCases(SP::userAbort);
            for (size_t i = 0; i < cases.size(); ++i)
            {
                const ReturnCase& c = cases[i];
                BOOST_TEST_CONTEXT("User_Abort_Return=" << c.action << ", command returns " << c.code)
                {
                    std::shared_ptr<POVMS_Object> opts = ParseIni(c.Ini());
                    StandIn sp(*opts);
                    SetCodes(sp, c, "abort", "abort");
                    Render r(sp);
                    r.userStopInFrame = 2;
                    r.Run();

                    bool fatal = c.Triggered() && (c.Letter() == 'F');
                    std::vector<std::string> expected;
                    expected.push_back("pre");
                    expected.push_back("prefr 1");
                    expected.push_back("render 1");
                    expected.push_back("postfr 1");
                    expected.push_back("prefr 2");
                    expected.push_back("render 2");
                    expected.push_back("abort");
                    if (fatal)
                        expected.push_back("fatal");
                    else
                        expected.push_back("post");     // pins current behaviour, no documented rule
                    BOOST_CHECK_EQUAL(Joined(sp.ran), Joined(expected));
                    if (c.Triggered())
                    {
                        BOOST_CHECK(sp.RenderCancelled());
                        BOOST_CHECK_EQUAL(sp.ExitCode(), fatal ? 1 : 2);
                    }
                    else
                    {
                        // pins current behaviour, no documented rule: when no action is triggered
                        // the class leaves the render and the exit code alone; the front end's own
                        // handling of the user's stop decides them
                        BOOST_CHECK(!sp.RenderCancelled());
                        BOOST_CHECK_EQUAL(sp.ExitCode(), 0);
                    }
                }
            }
        }

        // On return from the fatal-error command: "POV-Ray will proceed with the fatal error no
        // matter what. It will exit POV-Ray with error code 1."
        BOOST_AUTO_TEST_CASE( FatalErrorCommand )
        {
            std::vector<ReturnCase> cases = AllCases(SP::fatalError);
            for (size_t i = 0; i < cases.size(); ++i)
            {
                const ReturnCase& c = cases[i];
                BOOST_TEST_CONTEXT("Fatal_Error_Return=" << c.action << ", command returns " << c.code)
                {
                    std::shared_ptr<POVMS_Object> opts = ParseIni(c.Ini());
                    StandIn sp(*opts);
                    SetCodes(sp, c, "fatal", "fatal");
                    Render r(sp);
                    r.fatalInFrame = 2;
                    r.Run();

                    // no post-scene command after it: pins current behaviour, no documented rule
                    BOOST_CHECK_EQUAL(Joined(sp.ran), "pre, prefr 1, render 1, postfr 1, prefr 2, render 2, fatal");
                    BOOST_CHECK(sp.RenderCancelled());
                    BOOST_CHECK_EQUAL(sp.ExitCode(), 1);
                }
            }
        }

        BOOST_AUTO_TEST_CASE( ActionLetters )
        {
            // the action letter may be given in either case (the parser folds it)
            std::shared_ptr<POVMS_Object> lower = ParseIni("Pre_Scene_Command=pre\nPre_Scene_Return=q\n");
            StandIn a(*lower);
            BOOST_CHECK(a.IsSet(SP::preScene));
            BOOST_CHECK(a.ReturnAction(SP::preScene) == ShelloutAction::quit);
            std::shared_ptr<POVMS_Object> negated = ParseIni("Pre_Scene_Command=pre\nPre_Scene_Return=!f\n");
            StandIn b(*negated);
            BOOST_CHECK(b.ReturnAction(SP::preScene) == ShelloutAction::fatal);
            // "The default for all shells is I"
            std::shared_ptr<POVMS_Object> none = ParseIni("Pre_Scene_Command=pre\n");
            StandIn d(*none);
            BOOST_CHECK(d.ReturnAction(SP::preScene) == ShelloutAction::ignore);

            // which also holds if no action is given, or one that does not exist: the command runs, and nothing
            // depends on its result; only the latter draws a message
            for (const std::string action : { "", "X", "-", "-x", "!" })
            {
                BOOST_TEST_CONTEXT("Pre_Scene_Return=" << action)
                {
                    std::vector<std::string> messages;
                    std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre\nPre_Scene_Return=" + action + "\n", action.empty(), &messages);
                    BOOST_CHECK_EQUAL(messages.size(), action.empty() ? 0u : 1u);
                    if (!messages.empty())
                        BOOST_CHECK(messages[0].find("'" + action + "' for option 'Pre_Scene_Return'") != std::string::npos);
                    for (int code : { 0, 1 })
                    {
                        StandIn x(*opts);
                        x.defaultCode["pre"] = code;
                        BOOST_CHECK(x.IsSet(SP::preScene));
                        BOOST_CHECK(x.ReturnAction(SP::preScene) == ShelloutAction::ignore);
                        BOOST_CHECK(!x.ProcessEvent(SP::preScene));
                        BOOST_CHECK_EQUAL(x.ran.size(), 1u);
                        BOOST_CHECK(!x.ShelloutRunning());
                        BOOST_CHECK(!x.RenderCancelled());
                    }
                }
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

    //--------------------------------------------------------------------------
    // The substitution table of 3.2.6.1, in a parameter string. The class is given the scene
    // name and the output file name by its caller (vfe.cpp decides their form), so %s and %o
    // are checked to give what the class was given.
    BOOST_AUTO_TEST_CASE( Substitutions )
    {
        struct Case
        {
            const char *params;
            const char *expected;
        };
        static const Case cases[] = {
            { "%o",             "mysce012.tga" },               // "Output file name with extension and embedded frame number if any"
            { "%s",             "myscene" },                    // "Scene name derived by stripping path and ext from input name"
            { "%n",             "12" },                         // "Frame number of this frame"
            { "%k",             "0.250000" },                   // "Clock value of this frame"; the number format pins current behaviour, no documented rule
            { "%h",             "240" },                        // "Height of image in pixels"
            { "%w",             "320" },                        // "Width of image in pixels"
            { "-m %s %o",       "-m myscene mysce012.tga" },    // the manual's pkzip example
            { "%s%n.%w",        "myscene12.320" },
            { "a 'b c' \"d\"",  "a 'b c' \"d\"" },              // text without a % passes unchanged
            { "%x %O",          "%x %O" },                      // pins current behaviour, no documented rule: other letters pass unchanged
            { "%%",             "%" },                          // "A single % sign"
            { "100%% of %w",    "100% of 320" },
            { "%%s %%%s %%%%",  "%s %myscene %%" },
            { "100%",           "100%" },                       // one at the very end stands for itself
            { "%",              "%" },
            { "%s%",            "myscene%" },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        {
            const Case& c = cases[i];
            BOOST_TEST_CONTEXT("parameters \"" << c.params << "\"")
            {
                std::shared_ptr<POVMS_Object> opts = ParseIni(std::string("Pre_Frame_Command=cmd ") + c.params + "\n");
                StandIn sp(*opts, "myscene", 320, 240);
                sp.SetOutputFile("mysce012.tga");
                sp.SetFrameClock(12, 0.25f);
                sp.ProcessEvent(SP::preScene);
                sp.ProcessEvent(SP::preFrame);
                BOOST_REQUIRE_EQUAL(sp.params.size(), 1u);
                BOOST_CHECK_EQUAL(sp.RawParameters(SP::preFrame), c.params);
                BOOST_CHECK_EQUAL(sp.params[0], c.expected);
            }
        }
    }

    //--------------------------------------------------------------------------
    // Splitting the command from its parameters, as the comment above ExtractCommand in
    // shelloutprocessing.h states it: the source is trimmed; the command ends at the first
    // blank outside quotes that is not escaped; quotes around the command are removed; in the
    // command a backslash escapes the next character and is removed; the parameters are left
    // as they are; an empty command is no command. Seen through Command() and RawParameters().
    BOOST_AUTO_TEST_CASE( CommandAndParameters )
    {
        struct Case
        {
            const char *value;      // after `Pre_Scene_Command=`
            bool set;
            const char *command;
            const char *parameters;
        };
        static const Case cases[] = {
            { "tga2gif -d -m myfile",           true,   "tga2gif",      "-d -m myfile" },       // the manual's example
            { "prog",                           true,   "prog",         "" },
            { "prog   a  b   ",                 true,   "prog",         "a  b" },
            { "\"my prog\" a \"b c\"",          true,   "my prog",      "a \"b c\"" },
            { "'my prog' x",                    true,   "my prog",      "x" },
            { "\"/opt/my prog/run\"",           true,   "/opt/my prog/run", "" },
            { "my\\ prog x",                    true,   "my prog",      "x" },
            { "my\\\"prog x",                   true,   "my\"prog",     "x" },
            { "dir\\\\prog x",                  true,   "dir\\prog",    "x" },
            { "prog a\\ b \\\"c\\\"",           true,   "prog",         "a\\ b \\\"c\\\"" },
            { "\"\"",                           false,  "",             "" },
            { "\"   \"",                        false,  "",             "" },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        {
            const Case& c = cases[i];
            BOOST_TEST_CONTEXT("Pre_Scene_Command=" << c.value)
            {
                std::shared_ptr<POVMS_Object> opts = ParseIni(std::string("Pre_Scene_Command=") + c.value + "\n");
                StandIn sp(*opts);
                BOOST_CHECK_EQUAL(sp.IsSet(SP::preScene), c.set);
                if (c.set)
                {
                    BOOST_CHECK_EQUAL(sp.Command(SP::preScene), c.command);
                    BOOST_CHECK_EQUAL(sp.RawParameters(SP::preScene), c.parameters);
                }
            }
        }
        // the longest command that there is room for, and what is longer; the next line is read as usual
        for (size_t length : { 65534, 65535, 65536, 70000 })
        {
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=" + std::string(length, 'x') + "\nWidth=320\n");
            StandIn sp(*opts);
            BOOST_CHECK_EQUAL(sp.Command(SP::preScene).size(), std::min(length, size_t(65535)));
            BOOST_CHECK_EQUAL(opts->TryGetInt(kPOVAttrib_Width, -1), 320);
        }
        // no command given at all
        std::shared_ptr<POVMS_Object> none = ParseIni("Width=320\n");
        StandIn sp(*none);
        for (int e = SP::preScene; e < SP::lastShelloutEvent; ++e)
            BOOST_CHECK(!sp.IsSet(SP::shelloutEvent(e)));
    }

    //--------------------------------------------------------------------------
    BOOST_AUTO_TEST_SUITE( Events )

        BOOST_AUTO_TEST_CASE( PreSceneOnce )
        {
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre\nPre_Frame_Command=prefr %n\n");
            StandIn sp(*opts);
            BOOST_CHECK(!sp.HadPreScene());
            sp.SetFrameClock(1, 0.0f);
            // vfe.cpp: the pre-frame event "will do pre-scene instead if it hasn't yet been done"
            sp.ProcessEvent(SP::preFrame);
            Wait(sp);
            BOOST_CHECK(sp.HadPreScene());
            sp.ProcessEvent(SP::preScene);
            Wait(sp);
            sp.ProcessEvent(SP::preFrame);
            Wait(sp);
            BOOST_CHECK_EQUAL(Joined(sp.ran), "pre, prefr 1");
        }

        BOOST_AUTO_TEST_CASE( StillRunning )
        {
            // the return action is applied only once the command is no longer running
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre a\nPre_Scene_Return=Q\n");
            StandIn sp(*opts);
            sp.codeFor["pre a"] = 1;
            sp.runningPolls = 3;
            BOOST_CHECK(!sp.ProcessEvent(SP::preScene));
            BOOST_CHECK(sp.ShelloutRunning());
            BOOST_CHECK(!sp.RenderCancelled());
            // ProcessName(): "the name of the currently running shellout (without parameters)"
            BOOST_CHECK_EQUAL(sp.ProcessName(), "pre");
            Wait(sp);
            BOOST_CHECK(sp.RenderCancelled());
            // "if no shellout is running, an empty string should be returned"
            BOOST_CHECK_EQUAL(sp.ProcessName(), "");
        }

        BOOST_AUTO_TEST_CASE( SkipNextFrame )
        {
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Frame_Command=prefr %n\nPre_Frame_Return=S\nPost_Frame_Command=postfr %n\n");
            StandIn sp(*opts);
            sp.codeFor["prefr 4"] = 1;
            sp.ProcessEvent(SP::preScene);
            sp.SetFrameClock(4, 0.5f);
            sp.ProcessEvent(SP::preFrame);
            Wait(sp);
            BOOST_CHECK(sp.SkipNextFrame());
            BOOST_CHECK(!sp.SkipAllFrames());
            // SkipNextFrame(): "if so, pre-frame and post-frame actions will be ignored"
            sp.ProcessEvent(SP::preFrame);
            sp.ProcessEvent(SP::postFrame);
            BOOST_CHECK_EQUAL(Joined(sp.ran), "prefr 4");
            // SetFrameClock(): it "will continue to return true until the frame number supplied
            // via this method has changed"
            sp.SetFrameClock(4, 0.75f);
            BOOST_CHECK(sp.SkipNextFrame());
            sp.SetFrameClock(5, 1.0f);
            BOOST_CHECK(!sp.SkipNextFrame());
            sp.ProcessEvent(SP::preFrame);
            Wait(sp);
            BOOST_CHECK_EQUAL(Joined(sp.ran), "prefr 4, prefr 5");
        }

        BOOST_AUTO_TEST_CASE( SkipAllFrames )
        {
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Frame_Command=prefr %n\nPre_Frame_Return=A\n"
                                                          "Post_Frame_Command=postfr %n\nPost_Scene_Command=post\n");
            StandIn sp(*opts);
            sp.codeFor["prefr 1"] = 1;
            sp.ProcessEvent(SP::preScene);
            sp.SetFrameClock(1, 0.0f);
            sp.ProcessEvent(SP::preFrame);
            Wait(sp);
            BOOST_CHECK(sp.SkipAllFrames());
            // "NB skip all frames does not imply skip next frame"
            BOOST_CHECK(!sp.SkipNextFrame());
            // SkipAllFrames(): "any subsequent calls for pre-frame and post-frame actions will be
            // ignored ... the post-scene action should always be called"; the manual: "Do the
            // Post_Scene_Command, if any"
            sp.SetFrameClock(2, 0.5f);
            sp.ProcessEvent(SP::preFrame);
            sp.ProcessEvent(SP::postFrame);
            sp.ProcessEvent(SP::postScene);
            Wait(sp);
            BOOST_CHECK_EQUAL(Joined(sp.ran), "prefr 1, post");
            BOOST_CHECK_EQUAL(sp.ExitCode(), 0);
        }

        BOOST_AUTO_TEST_CASE( NotSupported )
        {
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre\n");
            StandIn sp(*opts);
            sp.supported = false;
            bool threw = false;
            try { sp.ProcessEvent(SP::preScene); }
            catch (pov_base::Exception& e) { threw = e.codevalid() && (e.code() == kCannotOpenFileErr); }
            BOOST_CHECK(sp.ran.empty());
            KNOWN_DEFECT("ProcessEvent returns quietly when shell-outs are not supported; its comment says that "
                         "\"if a render defines one, the code will thrown a kCannotOpenFileErr exception\"", threw);
        }

        BOOST_AUTO_TEST_CASE( Refused )
        {
            // CommandPermitted(): "if it fails, an exception will generally be thrown by the caller";
            // ProcessEvent(): a kCannotOpenFileErr exception
            std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre\nPre_Scene_Return=Q\nPost_Scene_Command=post\n");
            StandIn sp(*opts);
            sp.refused.insert("pre");
            bool threw = false;
            try { sp.ProcessEvent(SP::preScene); }
            catch (pov_base::Exception& e) { threw = e.codevalid() && (e.code() == kCannotOpenFileErr); }
            BOOST_CHECK(threw);
            BOOST_CHECK(sp.ran.empty());
            // pins current behaviour, no documented rule: the refused command counts as one that
            // failed, so its return action applies (here Q: no further shells)
            Wait(sp);
            BOOST_CHECK(sp.RenderCancelled());
            BOOST_CHECK_EQUAL(sp.ExitCode(), 0);
            sp.ProcessEvent(SP::postScene);
            Wait(sp);
            BOOST_CHECK(sp.ran.empty());
        }

        // The numbered places of the cancel and skip messages, as the comments above
        // GetCancelMessage and GetSkipMessage list them.
        BOOST_AUTO_TEST_CASE( Messages )
        {
            {
                std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Scene_Command=pre p1\nPre_Scene_Return=U\nUser_Abort_Command=abort\n");
                StandIn sp(*opts);
                sp.codeFor["pre p1"] = 1;
                sp.SetCancelMessage("%1%|%2%|%3%|%4%|%5%|%6%|%7%|%8%|%9%");
                sp.ProcessEvent(SP::preScene);
                Wait(sp);
                BOOST_CHECK_EQUAL(sp.GetCancelMessage(), "pre-scene|2|USER ABORT|user abort|generate a user abort|pre|p1|1|out:pre");
            }
            {
                std::shared_ptr<POVMS_Object> opts = ParseIni("Pre_Frame_Command=prefr %n\nPre_Frame_Return=S\n");
                StandIn sp(*opts);
                sp.codeFor["prefr 10"] = 3;
                sp.SetSkipMessage("%1%|%3%|%4%|%5%|%6%");
                sp.ProcessEvent(SP::preScene);
                sp.SetFrameClock(10, 0.5f);
                sp.ProcessEvent(SP::preFrame);
                Wait(sp);
                BOOST_CHECK_EQUAL(sp.GetSkipMessage(), "pre-frame|prefr|10|3|out:prefr");
                // pins current behaviour, no documented rule: the comment's example is only
                // "skip frame 11"; the number given is that of the frame after the one skipped
                sp.SetSkipMessage("%2%");
                BOOST_CHECK_EQUAL(sp.GetSkipMessage(), "skip frame 11");
            }
            {
                std::shared_ptr<POVMS_Object> opts = ParseIni("Post_Frame_Command=postfr %n\nPost_Frame_Return=A\n");
                StandIn sp(*opts);
                sp.codeFor["postfr 2"] = 1;
                sp.SetSkipMessage("%1%: %2%");
                sp.ProcessEvent(SP::preScene);
                sp.SetFrameClock(2, 0.5f);
                sp.ProcessEvent(SP::preFrame);
                sp.ProcessEvent(SP::postFrame);
                Wait(sp);
                BOOST_CHECK_EQUAL(sp.GetSkipMessage(), "post-frame: skip all remaining frames");
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
