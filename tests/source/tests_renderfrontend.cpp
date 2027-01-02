//******************************************************************************
///
/// @file tests/source/tests_renderfrontend.cpp
///
/// POV-Ray unit tests for the front end's part of a render (@ref pov_frontend::RenderFrontend): what
/// a pause or a resume does to the state of a view when the front end is behind with its messages,
/// and what an unfinished render that is to be continued gives to the picture and to the back end.
///
/// The rule for a pause is the one stated in `RenderFrontendBase::PauseRender()`: the back end acts on
/// the request at once, so a reply that comes too late, because it is queued behind finished blocks of
/// the picture, does not make the request a failure; and a "done" that is handled while the reply is
/// awaited stands. The back end here is a stand-in that knows only whether it renders and whether it
/// is paused, and the clock is the tests' own (`povms_hooks.h`): no test here waits.
///
/// The file of an unfinished render may be damaged, or belong to another picture. A test makes it
/// block by block, has the front end start a render that continues it, and looks at the picture, at
/// the request that the back end gets, and at the file. The back end's part is to compare the places
/// of the finished blocks with its own; that is tested with the real one.
///
/// So is the mosaic preview: whatever squares have been drawn on the way, a render has to end with the
/// picture that it gives without a preview, and with the same on the display.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2026 Persistence of Vision Raytracer Pty. Ltd.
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
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"
#include "povms_hooks.h"

#include "base/pov_err.h"
#include "base/stringutilities.h"
#include "base/timer.h"
#include "base/image/image.h"
#include "backend/control/scene.h"
#include "backend/scene/view.h"
#include "frontend/console.h"
#include "frontend/display.h"
#include "frontend/filemessagehandler.h"
#include "frontend/imagemessagehandler.h"
#include "frontend/imageprocessing.h"
#include "frontend/parsermessagehandler.h"
#include "frontend/renderfrontend.h"
#include "frontend/rendermessagehandler.h"
#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;
using namespace pov_frontend;
using pov_tests::gPovmsClock;
using pov_tests::gPovmsMeanwhile;

namespace
{

const int kViewId = 7;

/// The time a request waits for its reply at most (see `kDefaultTimeout`), and so the number of blocks
/// that are handled in that time: each takes a second here.
#ifdef _DEBUG
const int kTimeLimit = 100;
#else
const int kTimeLimit = 10;
#endif

/// The part of the back end that a pause and a resume deal with.
class Backend : public POVMS_MessageReceiver
{
public:
    bool rendering = true;
    bool paused = false;
    int  error = kNoErr;    ///< If set, every request is refused with it.

    explicit Backend(POVMSContext c) : POVMS_MessageReceiver(c), context(c)
    {
        InstallFront(kPOVMsgClass_ViewControl, kPOVMsgIdent_PauseRender, this, &Backend::HandlePause);
        InstallFront(kPOVMsgClass_ViewControl, kPOVMsgIdent_ResumeRender, this, &Backend::HandleResume);
    }

    void HandleRequests()
    {
        while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    }

    void SendBlocks(POVMSAddress to, int count)
    {
        for (int i = 0; i < count; ++i)
            Send(to, kPOVMsgClass_ViewImage, kPOVMsgIdent_PixelBlockSet);
    }

    void SendDone(POVMSAddress to)
    {
        rendering = false;
        Send(to, kPOVMsgClass_ViewOutput, kPOVMsgIdent_Done);
    }

private:
    POVMSContext context;

    void Send(POVMSAddress to, POVMSType msgClass, POVMSType ident)
    {
        POVMS_Message msg(kPOVObjectClass_ResultData, msgClass, ident);
        msg.SetInt(kPOVAttrib_ViewId, kViewId);
        msg.SetDestinationAddress(to);
        POVMS_SendMessage(context, msg, nullptr, kPOVMSSendMode_NoReply);
    }

    void HandlePause(POVMS_Message&, POVMS_Message& result, int)  { Handle(result, true); }
    void HandleResume(POVMS_Message&, POVMS_Message& result, int) { Handle(result, false); }

    void Handle(POVMS_Message& result, bool pause)
    {
        int err = error;
        if ((err == kNoErr) && !rendering)
            err = kNotNowErr;
        if (err == kNoErr)
            paused = pause;
        result = POVMS_Message(result, result.GetClass(), (err == kNoErr) ? kPOVMsgIdent_Done : kPOVMsgIdent_Failed);
        if (err != kNoErr)
            result.SetInt(kPOVAttrib_ErrorNumber, err);
    }
};

/// A front end with one view, which takes a second to handle each block of the picture.
class Frontend : public RenderFrontendBase
{
public:
    ViewData view;
    ViewId   id;

    Frontend(POVMSContext c, POVMSAddress backend) : RenderFrontendBase(c), id(backend, kViewId)
    {
        view.state = ViewData::View_Rendering;
    }

    void Pause()  { RenderFrontendBase::PauseRender(view, id); }
    void Resume() { RenderFrontendBase::ResumeRender(view, id); }

    void HandleBacklog()
    {
        while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    }

    virtual std::shared_ptr<Console> GetConsole(SceneId) override { return std::shared_ptr<Console>(); }
    virtual std::shared_ptr<Image> GetImage(ViewId) override      { return std::shared_ptr<Image>(); }
    virtual std::shared_ptr<Display> GetDisplay(ViewId) override  { return std::shared_ptr<Display>(); }

protected:
    virtual void HandleParserMessage(SceneId, POVMSType, POVMS_Object&) override {}
    virtual void HandleFileMessage(SceneId, POVMSType, POVMS_Object&, POVMS_Object&) override {}
    virtual void HandleImageMessage(ViewId, POVMSType, POVMS_Object&) override { ++gPovmsClock; }
    virtual void OutputFatalError(const std::string&, int) override {}

    /// Sets the state as `RenderFrontend::HandleRenderMessage()` does.
    virtual void HandleRenderMessage(ViewId, POVMSType ident, POVMS_Object&) override
    {
        if (ident == kPOVMsgIdent_Done)
            view.state = ViewData::View_Rendered;
    }
};

struct FrontendFixture
{
    POVMSContext frontContext = nullptr;
    POVMSContext backContext = nullptr;
    POVMSAddress frontAddress = POVMSInvalidAddress;
    std::unique_ptr<Backend> backend;
    std::unique_ptr<Frontend> frontend;

    FrontendFixture()
    {
        POVMSAddress backAddress = POVMSInvalidAddress;
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&frontContext), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&backContext), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(frontContext, &frontAddress), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(backContext, &backAddress), kNoErr);
        backend.reset(new Backend(backContext));
        frontend.reset(new Frontend(frontContext, backAddress));
        // the back end answers a request at once: its reply goes to the end of the front end's queue
        gPovmsMeanwhile = [this] { backend->HandleRequests(); };
    }

    ~FrontendFixture()
    {
        gPovmsMeanwhile = nullptr;
        frontend.reset();
        backend.reset();
        POVMS_CloseContext(frontContext);
        POVMS_CloseContext(backContext);
    }

    int State() const { return frontend->view.state; }
};

/// The picture of the tests below is 10 x 6 pixels in blocks of 4 x 4: three in a row, of which the
/// last is 2 pixels wide, and two rows, of which the second is 2 pixels high.
const unsigned int kWidth = 10, kHeight = 6;

typedef std::vector<POVMSInt> Ints;

/// A message with finished pixels, all of them of the given brightness.
POVMS_Message PixelMessage(POVMSType ident, POVMSType key, size_t pixels, float brightness, int pixelSize)
{
    POVMS_Message msg(kPOVObjectClass_PixelData, kPOVMsgClass_ViewImage, ident);
    std::vector<POVMSFloat> numbers;
    for (size_t i = 0; i < pixels; ++i)
        numbers.insert(numbers.end(), { brightness, brightness, brightness, 0.0f, 0.0f });
    msg.SetFloatVector(key, numbers);
    msg.SetInt(kPOVAttrib_PixelSize, pixelSize);
    msg.SetInt(kPOVAttrib_ViewId, kViewId);
    msg.SetVoid(kPOVAttrib_PixelFinal);
    return msg;
}

/// A block; it lacks the given number of pixels at the end.
POVMS_Message Block(int left, int top, int right, int bottom, float brightness, int pixelSize = 1, int missing = 0)
{
    const int pixels = std::abs(right - left + 1) * std::abs(bottom - top + 1) - missing;
    POVMS_Message msg = PixelMessage(kPOVMsgIdent_PixelBlockSet, kPOVAttrib_PixelBlock, pixels, brightness, pixelSize);
    msg.SetInt(kPOVAttrib_Left, left);
    msg.SetInt(kPOVAttrib_Top, top);
    msg.SetInt(kPOVAttrib_Right, right);
    msg.SetInt(kPOVAttrib_Bottom, bottom);
    return msg;
}

/// Single pixels, as a render with a preview sends them; the places are x, y, x, y and so on.
POVMS_Message Pixels(Ints places, float brightness, int pixelSize = 1)
{
    POVMS_Message msg = PixelMessage(kPOVMsgIdent_PixelSet, kPOVAttrib_PixelColors, places.size() / 2, brightness, pixelSize);
    msg.SetIntVector(kPOVAttrib_PixelPositions, places);
    return msg;
}

/// The picture as text, a row to a line: a digit is the brightness in tenths, and a dot is a pixel not drawn.
std::string Text(const Image& image)
{
    std::string text;
    for (unsigned int y = 0; y < image.GetHeight(); ++y)
    {
        for (unsigned int x = 0; x < image.GetWidth(); ++x)
        {
            RGBTColour colour;
            image.GetRGBTValue(x, y, colour);
            const int tenths = int(std::floor(colour.red() * 10.0f + 0.5f));
            text += (tenths == 0) ? '.' : char('0' + tenths);
        }
        text += '\n';
    }
    return text;
}

/// What is in the file of an unfinished render.
class StateFile
{
public:
    std::string bytes;
    bool ofVersion37;   ///< Whether it lacks what only later versions write.

    explicit StateFile(bool v37 = false) : ofVersion37(v37)
    {
        Backup_File_Header header;
        std::memset(&header, 0, sizeof(header));
        std::memcpy(header.sig, RENDER_STATE_SIG, sizeof(header.sig));
        std::memcpy(header.ver, RENDER_STATE_VER, sizeof(header.ver));
        write(&header, sizeof(header));
    }

    /// Says in the header how large the picture is.
    StateFile& Size(unsigned int width, unsigned int height)
    {
        std::string text = "Image size";
        text.resize(12);
        for (unsigned int number : { width, height })
            for (int shift = 0; shift < 32; shift += 8)
                text += char((number >> shift) & 0xFF);
        bytes.replace(32, text.size(), text);
        return *this;
    }

    /// Adds pixels of an unfinished block, or those that finish the block of the given number.
    StateFile& Add(POVMS_Message msg, int number = -1)
    {
        if (number >= 0)
            msg.SetInt(kPOVAttrib_PixelId, number);
        if (ofVersion37)
        {
            POVMSObject object(msg());
            BOOST_REQUIRE_EQUAL(POVMSObject_Remove(&object, kPOVAttrib_PixelFinal), kNoErr);
            POVMS_Object(object).Write(*this);
        }
        else
            msg.Write(*this);
        return *this;
    }

    bool write(const void *data, size_t size)
    {
        bytes.append(static_cast<const char *>(data), size);
        return true;
    }
};

class SilentConsole : public Console
{
public:
    virtual void Initialise() override {}
    virtual void Output(const std::string&) override {}
};

/// Agrees to whatever a back end is asked for until a render starts, and keeps the request to start it.
class WillingBackend : public POVMS_MessageReceiver
{
public:
    std::unique_ptr<POVMS_Message> start;

    WillingBackend(POVMSContext c, POVMSAddress front) : POVMS_MessageReceiver(c), context(c), frontAddress(front)
    {
        InstallFront(kPOVMsgClass_BackendControl, kPOVMSType_WildCard, this, &WillingBackend::Agree);
        InstallFront(kPOVMsgClass_SceneControl, kPOVMSType_WildCard, this, &WillingBackend::Agree);
        InstallFront(kPOVMsgClass_ViewControl, kPOVMsgIdent_StartRender, this, &WillingBackend::Start);
    }

    void HandleRequests()
    {
        while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    }

    /// Says that all pixels have been rendered.
    void Finish()
    {
        POVMS_Message done(kPOVObjectClass_ResultData, kPOVMsgClass_ViewOutput, kPOVMsgIdent_Done);
        done.SetInt(kPOVAttrib_ViewId, kViewId);
        done.SetDestinationAddress(frontAddress);
        POVMS_SendMessage(context, done, nullptr, kPOVMSSendMode_NoReply);
    }

private:
    POVMSContext context;
    POVMSAddress frontAddress;

    void Agree(POVMS_Message& msg, POVMS_Message& result, int)
    {
        if (msg.GetIdentifier() == kPOVMsgIdent_StartParser)
        {
            POVMS_Message done(kPOVObjectClass_ResultData, kPOVMsgClass_SceneOutput, kPOVMsgIdent_Done);
            done.SetInt(kPOVAttrib_SceneId, 1);
            done.SetDestinationAddress(frontAddress);
            POVMS_SendMessage(context, done, nullptr, kPOVMSSendMode_NoReply);
            return; // (this request is sent without waiting for a reply)
        }
        result = POVMS_Message(result, result.GetClass(), kPOVMsgIdent_Done);
        result.SetInt(kPOVAttrib_SceneId, 1);
        result.SetInt(kPOVAttrib_ViewId, kViewId);
    }

    void Start(POVMS_Message& msg, POVMS_Message&, int) { start.reset(new POVMS_Message(msg)); }
};

/// A render of the picture that is to continue an unfinished one, up to its start.
class ContinuedRender
{
public:
    std::string stateFileName;
    std::string error;                      ///< What has kept it from being started; empty if nothing has.
    std::unique_ptr<POVMS_Message> start;   ///< The request to start it that the back end has got, if it has got one.
    std::string picture;                    ///< What was in the picture at that time.
    std::string stateFile;                  ///< What was in the state file at that time.
    std::string stateFiles;                 ///< If the render was to finish: whether the state file was there then, and after the image had been written.

    /// @param  exists  Whether there is a state file; without one, the render begins anew.
    /// @param  pipe    Whether it is a named pipe with the same content, whose length nobody can tell. (Not for Windows.)
    explicit ContinuedRender(const StateFile& unfinished, bool finish = false, bool exists = true, bool pipe = false)
    {
        typedef RenderFrontend<ParserMessageHandler, FileMessageHandler, RenderMessageHandler, ImageMessageHandler> Frontend;

        const std::string name = ScratchName();
        stateFileName = name + ".pov-state";
        std::FILE *file = nullptr;
#ifndef _WIN32
        int end = -1;
        if (pipe)
        {
            // (open in both directions, so that nobody waits for somebody at the other end)
            BOOST_REQUIRE_EQUAL(mkfifo(stateFileName.c_str(), 0600), 0);
            end = open(stateFileName.c_str(), O_RDWR | O_NONBLOCK);
            BOOST_REQUIRE_GE(end, 0);
            BOOST_REQUIRE_EQUAL(write(end, unfinished.bytes.data(), unfinished.bytes.size()), ssize_t(unfinished.bytes.size()));
        }
#endif
        if (exists && !pipe)
        {
            file = std::fopen(stateFileName.c_str(), "wb");
            BOOST_REQUIRE(file != nullptr);
            std::fwrite(unfinished.bytes.data(), 1, unfinished.bytes.size(), file);
            std::fclose(file);
        }

        POVMSContext frontContext = nullptr;
        POVMSContext backContext = nullptr;
        POVMSAddress frontAddress = POVMSInvalidAddress;
        POVMSAddress backAddress = POVMSInvalidAddress;
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&frontContext), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&backContext), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(frontContext, &frontAddress), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(backContext, &backAddress), kNoErr);
        {
            WillingBackend backend(backContext, frontAddress);
            Frontend frontend(frontContext);
            gPovmsMeanwhile = [&backend] { backend.HandleRequests(); };

            POVMS_Object options(kPOVObjectClass_RenderOptions);
            options.SetInt(kPOVAttrib_Width, kWidth);
            options.SetInt(kPOVAttrib_Height, kHeight);
            options.SetInt(kPOVAttrib_RenderBlockSize, 4);
            options.SetUCS2String(kPOVAttrib_OutputFile, ASCIItoUCS2String((name + ".png").c_str()).c_str());
            options.SetBool(kPOVAttrib_ContinueTrace, true);
            options.SetBool(kPOVAttrib_Display, false);
            options.SetBool(kPOVAttrib_AllConsole, false);

            std::shared_ptr<Console> noConsole;
            frontend.ConnectToBackend(backAddress, options, nullptr, noConsole);
            frontend.StartJob();
            const Frontend::SceneId scene = frontend.CreateScene(backAddress, options, [] { return new SilentConsole; });
            frontend.StartParser(scene, options);
            backend.HandleRequests();
            while (POVMS_ProcessMessages(frontContext, false, false) == kFalseErr) {}
            std::shared_ptr<ImageProcessing> processing(new ImageProcessing(options));
            const Frontend::ViewId view = frontend.CreateView(scene, options, processing, [](unsigned int, unsigned int) -> Display* { return nullptr; });
            try { frontend.StartRender(view, options); }
            catch (pov_base::Exception& e) { error = e.what(); }
            backend.HandleRequests();
            start = std::move(backend.start);
            picture = Text(*frontend.GetImage(view));
            if (finish && (start != nullptr))
            {
                const auto look = [this]
                {
                    std::FILE *there = std::fopen(stateFileName.c_str(), "rb");
                    stateFiles += (there != nullptr) ? "yes " : "no ";
                    if (there != nullptr)
                        std::fclose(there);
                };
                backend.Finish();
                while (POVMS_ProcessMessages(frontContext, false, false) == kFalseErr) {}
                stateFiles = (frontend.GetViewState(view) == ViewData::View_Rendered) ? "finished: " : "not finished: ";
                look();
                frontend.DiscardStateFile(view);
                look();
            }
            gPovmsMeanwhile = nullptr;
        }
        POVMS_CloseContext(frontContext);
        POVMS_CloseContext(backContext);

#ifndef _WIN32
        if (pipe)
        {
            char bytes[1024];
            for (ssize_t n = read(end, bytes, sizeof(bytes)); n > 0; n = read(end, bytes, sizeof(bytes)))
                stateFile.append(bytes, size_t(n));
            close(end);
        }
#endif
        file = (pipe ? nullptr : std::fopen(stateFileName.c_str(), "rb"));
        if (file != nullptr)
        {
            for (int c = std::fgetc(file); c != EOF; c = std::fgetc(file))
                stateFile += char(c);
            std::fclose(file);
        }
        std::remove(stateFileName.c_str());
    }

    /// Where the finished blocks are, as the back end is told: number, corner and opposite corner of each.
    std::string Places() const
    {
        std::string text;
        if ((start != nullptr) && start->Exist(kPOVAttrib_PixelBlockList))
        {
            const Ints list = start->GetIntVector(kPOVAttrib_PixelBlockList);
            for (size_t i = 0; i + 4 < list.size(); i += 5)
                text += (i == 0 ? "" : "  ") + std::to_string(list[i]) + ": " + std::to_string(list[i + 1]) + "," + std::to_string(list[i + 2]) +
                        " " + std::to_string(list[i + 3]) + "," + std::to_string(list[i + 4]);
        }
        return text;
    }

    /// The blocks that the back end is told not to render again: `n+` for all before block n, and then the others.
    std::string Finished() const
    {
        if (start == nullptr)
            return "not started";
        std::string text = std::to_string(start->GetInt(kPOVAttrib_PixelId)) + "+";
        if (start->Exist(kPOVAttrib_PixelSkipList))
            for (POVMSInt number : start->GetIntVector(kPOVAttrib_PixelSkipList))
                text += " " + std::to_string(number);
        return text;
    }

private:
    static std::string ScratchName()
    {
        static int counter = 0;
        const char *base = std::getenv("TMPDIR");
        if ((base == nullptr) || (*base == '\0')) base = std::getenv("TEMP");
        if ((base == nullptr) || (*base == '\0')) base = std::getenv("TMP");
#ifdef _WIN32
        if ((base == nullptr) || (*base == '\0')) base = ".";
        const int process = _getpid();
#else
        if ((base == nullptr) || (*base == '\0')) base = "/tmp";
        const int process = int(getpid());
#endif
        return std::string(base) + POV_PATH_SEPARATOR + "povtests-" + std::to_string(process) + "-unfinished" + std::to_string(++counter);
    }
};

/// Messages can be written to a file only once a context has been opened.
struct OpenContext
{
    POVMSContext context = nullptr;
    OpenContext()  { BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&context), kNoErr); }
    ~OpenContext() { POVMS_CloseContext(context); }
};

/// Shows the picture of the tests, and keeps what it has been given.
class PictureDisplay : public Display
{
public:
    std::string drawn = std::string(kWidth * kHeight, '.');

    PictureDisplay() : Display(kWidth, kHeight) {}
    virtual void Initialise() override {}
    virtual void DrawPixel(unsigned int x, unsigned int y, const RGBA8&) override { drawn.at(y * kWidth + x) = '#'; }
};

/// What decides which block of a render is where.
struct BlockSettings
{
    int width, height, size, pattern, step;
    float left, top, right, bottom; ///< The part of the picture, as columns and rows from 1 or as fractions.
};

/// Takes the finished blocks of a render from its messages: number, left, top, right and bottom edge of each.
class BlockReceiver : public POVMS_MessageReceiver
{
public:
    Ints blocks;

    explicit BlockReceiver(POVMSContext c) : POVMS_MessageReceiver(c)
    {
        InstallFront(kPOVMsgClass_ViewImage, kPOVMsgIdent_PixelBlockSet, this, &BlockReceiver::Take);
    }

private:
    void Take(POVMS_Message& msg, POVMS_Message&, int)
    {
        for (POVMSType key : { kPOVAttrib_PixelId, kPOVAttrib_Left, kPOVAttrib_Top, kPOVAttrib_Right, kPOVAttrib_Bottom })
            blocks.push_back(msg.GetInt(key));
    }
};

/// A display that keeps the colour of each pixel.
class Screen : public Display
{
public:
    std::vector<std::array<unsigned char, 4>> pixels;

    Screen(unsigned int w, unsigned int h) : Display(w, h), pixels(size_t(w) * h) {}
    virtual void Initialise() override {}
    virtual void DrawPixel(unsigned int x, unsigned int y, const RGBA8& c) override
    {
        if ((x < GetWidth()) && (y < GetHeight())) // (a square may reach over the edge of the picture)
            pixels[size_t(y) * GetWidth() + x] = {{ c.red, c.green, c.blue, c.alpha }};
    }
};

/// An image and a display, with what the front end has drawn there.
class Picture
{
public:
    long long traced = 0;   ///< How many pixels have been traced for it.

    Picture(int w, int h) : screen(new Screen(w, h))
    {
        view.image = ImageProcessing(w, h).GetImage();
        view.display = screen;
        view.greyscaleDisplay = false;
    }

    void Draw(POVMS_Message& msg)
    {
        ImageMessageHandler().HandleMessage(scene, view, msg.GetIdentifier(), msg);
    }

    /// Counts the pixels that are not those of another picture, in the image or on the display.
    int CountDifferent(const Picture& other) const
    {
        int count = 0;
        for (unsigned int i = 0; i < screen->pixels.size(); ++i)
        {
            const unsigned int x = i % screen->GetWidth(), y = i / screen->GetWidth();
            RGBTColour a, b;
            view.image->GetRGBTValue(x, y, a, true);
            other.view.image->GetRGBTValue(x, y, b, true);
            count += (a.red() != b.red()) || (a.green() != b.green()) || (a.blue() != b.blue()) || (a.transm() != b.transm()) ||
                     (screen->pixels[i] != other.screen->pixels[i]);
        }
        return count;
    }

    /// Counts the pixels of the display that have been drawn although they are not in the given part.
    int CountOutside(unsigned int left, unsigned int top, unsigned int right, unsigned int bottom) const
    {
        int count = 0;
        for (unsigned int i = 0; i < screen->pixels.size(); ++i)
        {
            const unsigned int x = i % screen->GetWidth(), y = i / screen->GetWidth();
            count += ((x < left) || (x > right) || (y < top) || (y > bottom)) && (screen->pixels[i][3] != 0);
        }
        return count;
    }

private:
    SceneData scene;
    ViewData view;
    std::shared_ptr<Screen> screen;
};

/// Has the front end draw what a render sends.
class PictureReceiver : public POVMS_MessageReceiver
{
public:
    PictureReceiver(POVMSContext c, Picture& p) : POVMS_MessageReceiver(c), picture(p)
    {
        InstallFront(kPOVMsgClass_ViewImage, kPOVMsgIdent_PixelSet, this, &PictureReceiver::Draw);
        InstallFront(kPOVMsgClass_ViewImage, kPOVMsgIdent_PixelBlockSet, this, &PictureReceiver::Draw);
        InstallFront(kPOVMsgClass_ViewOutput, kPOVMsgIdent_RenderStatistics, this, &PictureReceiver::Count);
    }

private:
    Picture& picture;

    void Draw(POVMS_Message& msg, POVMS_Message&, int)  { picture.Draw(msg); }
    void Count(POVMS_Message& msg, POVMS_Message&, int) { picture.traced += msg.GetLong(kPOVAttrib_Pixels); }
};

/// Takes what a render reports about its progress.
class ProgressReceiver : public POVMS_MessageReceiver
{
public:
    Ints all;       ///< Of each report: the pixels of the image, or of the part that is rendered.
    Ints restored;  ///< Of each report: those that the state file held (-1 if nothing is said about them).
    Ints done;      ///< Of each report: these and what has been rendered.

    explicit ProgressReceiver(POVMSContext c) : POVMS_MessageReceiver(c)
    {
        InstallFront(kPOVMsgClass_ViewOutput, kPOVMsgIdent_Progress, this, &ProgressReceiver::Take);
    }

private:
    void Take(POVMS_Message& msg, POVMS_Message&, int)
    {
        all.push_back(msg.GetInt(kPOVAttrib_Pixels));
        restored.push_back(msg.TryGetInt(kPOVAttrib_PixelsRestored, -1));
        done.push_back(msg.GetInt(kPOVAttrib_PixelsCompleted) + msg.TryGetInt(kPOVAttrib_PixelsRestored, 0));
    }
};

/// Renders a picture. All its messages have been handled then.
/// @param  more    Sets further options.
/// @return         What has kept the render from being started; empty if nothing has.
std::string Render(pov::Scene& scene, POVMSContext context, const BlockSettings& settings, const std::function<void(POVMS_Object&)>& more)
{
    std::string error;
    {
        POVMS_Object options(kPOVObjectClass_RenderOptions);
        options.SetInt(kPOVAttrib_RenderBlockSize, settings.size);
        options.SetInt(kPOVAttrib_RenderPattern, settings.pattern);
        options.SetInt(kPOVAttrib_RenderBlockStep, settings.step);
        options.SetFloat(kPOVAttrib_Left, settings.left);
        options.SetFloat(kPOVAttrib_Top, settings.top);
        options.SetFloat(kPOVAttrib_Right, settings.right);
        options.SetFloat(kPOVAttrib_Bottom, settings.bottom);
        more(options);
        const std::shared_ptr<pov::View> view = scene.NewView(settings.width, settings.height, kViewId);
        try
        {
            view->StartRender(options);
            while (view->IsRendering())
                Delay(1);
        }
        catch (pov_base::Exception& e) { error = e.what(); }
    }
    while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    return error;
}

const int kFrameSize = 8;

/// Takes the frames of a real-time render, and the pixels that it says it has rendered so far.
class FrameReceiver : public POVMS_MessageReceiver
{
public:
    int frames = 0;
    std::vector<long long> counts;

    explicit FrameReceiver(POVMSContext c) : POVMS_MessageReceiver(c)
    {
        InstallFront(kPOVMsgClass_ViewImage, kPOVMsgIdent_PixelBlockSet, this, &FrameReceiver::TakeFrame);
        InstallFront(kPOVMsgClass_ViewOutput, kPOVMsgIdent_Progress, this, &FrameReceiver::TakeCount);
    }

private:
    void TakeFrame(POVMS_Message&, POVMS_Message&, int)     { ++frames; }
    void TakeCount(POVMS_Message& msg, POVMS_Message&, int) { counts.push_back(msg.GetLong(kPOVAttrib_PixelsCompleted)); }
};

/// Renders frames as fast as possible and handles the messages, until there have been enough or after ten seconds.
void RenderFrames(pov::Scene& scene, POVMSContext context, const std::function<bool()>& enough)
{
    const std::shared_ptr<pov::View> view = scene.NewView(kFrameSize, kFrameSize, kViewId);
    POVMS_Object options(kPOVObjectClass_RenderOptions);
    options.SetBool(kPOVAttrib_RealTimeRaytracing, true);
    options.SetFloat(kPOVAttrib_RealTimeFrameRate, 0);
    view->StartRender(options);
    for (int i = 0; (i < 10000) && !enough(); ++i)
    {
        Delay(1);
        while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    }
    view->StopRender();
    while (view->IsRendering())
        Delay(1);
    while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
}

/// Renders a picture of which the given blocks are said to be finished. The blocks that have been rendered are in `rendered` then.
std::string Render(pov::Scene& scene, POVMSContext context, const BlockSettings& settings, Ints finished, Ints& rendered)
{
    BlockReceiver receiver(context);
    const std::string error = Render(scene, context, settings, [&](POVMS_Object& options)
    {
        if (!finished.empty())
            options.SetIntVector(kPOVAttrib_PixelBlockList, finished);
    });
    rendered = receiver.blocks;
    return error;
}

/// Renders a small picture of a scene.
const int kSmall = 16;

void RenderSmall(const std::string& scene, Picture& picture)
{
    bool parsed = false;
    const pov_tests::Outcome outcome = pov_tests::Parse(pov_tests::kVersion + "global_settings { assumed_gamma 1 }\n" + scene, pov_tests::Files(),
                                                        [&](pov::Scene& parsedScene, void *context)
    {
        parsed = true;
        PictureReceiver receiver(context, picture);
        const BlockSettings settings = { kSmall, kSmall, 8, 0, 0, 1, 1, kSmall, kSmall };
        BOOST_CHECK_EQUAL(Render(parsedScene, context, settings, [](POVMS_Object&) {}), "");
    });
    BOOST_CHECK_MESSAGE(parsed, "the scene has been parsed: " << outcome.error);
}

}

BOOST_FIXTURE_TEST_SUITE( PauseRender, FrontendFixture )

    BOOST_AUTO_TEST_CASE( ReplyInTime )
    {
        backend->SendBlocks(frontAddress, 3);
        BOOST_CHECK_NO_THROW(frontend->Pause());
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Paused));
        BOOST_CHECK(backend->paused);

        BOOST_CHECK_NO_THROW(frontend->Resume());
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendering));
        BOOST_CHECK(!backend->paused);
    }

    BOOST_AUTO_TEST_CASE( ReplyTooLate )
    {
        // each request comes with more unhandled blocks in front of its reply than can be handled in time
        backend->SendBlocks(frontAddress, kTimeLimit + 5);
        BOOST_CHECK_NO_THROW(frontend->Pause());
        BOOST_CHECK(backend->paused);
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Paused));

        // the late reply itself changes nothing
        frontend->HandleBacklog();
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Paused));

        backend->SendBlocks(frontAddress, kTimeLimit + 5);
        BOOST_CHECK_NO_THROW(frontend->Resume());
        BOOST_CHECK(!backend->paused);
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendering));

        frontend->HandleBacklog();
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendering));
    }

    BOOST_AUTO_TEST_CASE( DoneHandledDuringTheWait )
    {
        // the render is finished already, but the front end finds that out only during the wait: the reply that
        // follows ("not now") is in time in the first case, and too late in the second
        for (int blocksAfter : { 0, kTimeLimit + 5 })
        {
            BOOST_TEST_CONTEXT(blocksAfter << " blocks between the \"done\" and the reply")
            {
                frontend->view.state = ViewData::View_Rendering;
                backend->SendBlocks(frontAddress, 3);
                backend->SendDone(frontAddress);
                backend->SendBlocks(frontAddress, blocksAfter);
                BOOST_CHECK_NO_THROW(frontend->Pause());
                BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendered));
                frontend->HandleBacklog();
                BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendered));
            }
        }
    }

    BOOST_AUTO_TEST_CASE( DoneHandledAfterTheWait )
    {
        // the render is finished already, and the pause is given up before the front end gets to know that
        backend->SendBlocks(frontAddress, kTimeLimit + 5);
        backend->SendDone(frontAddress);
        BOOST_CHECK_NO_THROW(frontend->Pause());
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Paused));

        // The resume finds the "done" in the queue while it waits. If it were to set the view back to rendering,
        // the job would wait for ever for a message that has been used up.
        BOOST_CHECK_NO_THROW(frontend->Resume());
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendered));
    }

    BOOST_AUTO_TEST_CASE( OtherErrorsAreReported )
    {
        backend->error = kOutOfMemoryErr;
        BOOST_CHECK_THROW(frontend->Pause(), pov_base::Exception);
        BOOST_CHECK_EQUAL(State(), int(ViewData::View_Rendering));
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE( ContinueRender, OpenContext )

    BOOST_AUTO_TEST_CASE( SameSettings )
    {
        // block 3 was still being rendered when block 4 was finished
        for (bool v37 : { false, true })
        {
            BOOST_TEST_CONTEXT((v37 ? "file of v3.7" : "file of this version"))
            {
                StateFile file(v37);
                file.Add(Block(0, 0, 3, 3, 0.1f), 0).Add(Block(4, 0, 7, 3, 0.2f), 1).Add(Block(8, 0, 9, 3, 0.3f), 2).Add(Block(4, 4, 7, 5, 0.5f), 4);
                const ContinuedRender render(file);
                BOOST_CHECK_EQUAL(render.error, "");
                BOOST_CHECK_EQUAL(render.Finished(), "3+ 4");
                BOOST_CHECK_EQUAL(render.Places(), "0: 0,0 3,3  1: 4,0 7,3  2: 8,0 9,3  4: 4,4 7,5");
                BOOST_CHECK_EQUAL(render.picture, "1111222233\n1111222233\n1111222233\n1111222233\n....5555..\n....5555..\n");
                BOOST_CHECK(render.stateFile == file.bytes);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( SameSettingsWithPreview )
    {
        // a pixel of the preview is as large as a block, so those at the rim reach over it; the last pass leaves out the pixel that is in its place already
        for (bool v37 : { false, true })
        {
            BOOST_TEST_CONTEXT((v37 ? "file of v3.7" : "file of this version"))
            {
                StateFile file(v37);
                file.Add(Pixels({ 0, 0, 4, 0, 8, 0, 0, 4, 4, 4, 8, 4 }, 0.7f, 4));
                file.Add(Pixels({ 9, 0, 8, 1, 9, 1, 8, 2, 9, 2, 8, 3, 9, 3 }, 0.3f), 2);
                const ContinuedRender render(file);
                BOOST_CHECK_EQUAL(render.error, "");
                BOOST_CHECK_EQUAL(render.Finished(), "0+ 2");
                BOOST_CHECK_EQUAL(render.Places(), "2: 8,0 9,3");
                BOOST_CHECK_EQUAL(render.picture, "7777777773\n7777777733\n7777777733\n7777777733\n7777777777\n7777777777\n");
            }
        }
    }

    BOOST_AUTO_TEST_CASE( LargerPicture )
    {
        struct { const char *what; POVMS_Message msg; int number; } others[] = {
            { "a block that reaches over the right edge",  Block(8, 0, 11, 3, 0.3f), 2 },
            { "a block that reaches over the lower edge",  Block(0, 4, 3, 7, 0.4f), 3 },
            { "a block to the right of the picture",       Block(12, 0, 15, 3, 0.4f), 3 },
            { "a block below the picture",                 Block(0, 8, 3, 11, 0.4f), 6 },
            { "a pixel to the right of the picture",       Pixels({ 9, 0, 10, 0 }, 0.3f), 2 },
            { "a pixel below the picture",                 Pixels({ 1, 5, 1, 6 }, 0.4f), 3 },
            { "a pixel of the preview outside the picture", Pixels({ 8, 0, 12, 0 }, 0.7f, 4), -1 }
        };
        for (auto& other : others)
        {
            BOOST_TEST_CONTEXT(other.what)
            {
                StateFile file;
                file.Add(Block(0, 0, 3, 3, 0.1f), 0).Add(other.msg, other.number).Add(Block(4, 0, 7, 3, 0.2f), 1);
                const ContinuedRender render(file);
                BOOST_CHECK_EQUAL(render.Finished(), "not started");
                BOOST_CHECK_MESSAGE(render.error.find(render.stateFileName) != std::string::npos, "the error names the state file: " << render.error);
                BOOST_CHECK_MESSAGE(render.error.find("10 x 6") != std::string::npos, "the error names the size of the picture: " << render.error);
                // it may be the size that is wrong, and the file may hold hours of work
                BOOST_CHECK(render.stateFile == file.bytes);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( SizeInTheHeader )
    {
        // the finished block would fit into a picture of any of these sizes
        const struct { unsigned int width, height; } sizes[] = { { 10, 6 }, { 10, 7 }, { 10, 5 }, { 11, 6 }, { 9, 6 }, { 6, 10 }, { 10, 6 + 256 }, { 10 + 65536, 6 } };
        for (const auto& size : sizes)
        {
            BOOST_TEST_CONTEXT(size.width << " x " << size.height)
            {
                StateFile file;
                file.Size(size.width, size.height).Add(Block(0, 0, 3, 3, 0.1f), 0);
                const ContinuedRender render(file);
                const bool same = (size.width == 10) && (size.height == 6);
                BOOST_CHECK_EQUAL(render.error.empty(), same);
                BOOST_CHECK_EQUAL(render.Finished(), same ? "1+" : "not started");
                BOOST_CHECK(render.stateFile == file.bytes);
                if (!same)
                {
                    const std::string text = std::to_string(size.width) + " x " + std::to_string(size.height) + ", not 10 x 6";
                    BOOST_CHECK_MESSAGE(render.error.find(text) != std::string::npos, "the error names both sizes: " << render.error);
                    BOOST_CHECK_MESSAGE(render.error.find(render.stateFileName) != std::string::npos, "the error names the state file: " << render.error);
                }
            }
        }
    }

    BOOST_AUTO_TEST_CASE( NothingRenderedYet )
    {
        // then there is nothing to lose, and the size may be another one
        StateFile other, expected;
        other.Size(320, 240);
        expected.Size(kWidth, kHeight);
        for (const StateFile& file : { other, expected, StateFile() })
        {
            const ContinuedRender render(file);
            BOOST_CHECK_EQUAL(render.error, "");
            BOOST_CHECK_EQUAL(render.Finished(), "0+");
            BOOST_CHECK(render.stateFile == expected.bytes);
        }
    }

#ifndef _WIN32
    BOOST_AUTO_TEST_CASE( LengthUnknown )
    {
        // A file can be too long for the functions that tell its length. It must not be taken for one in which nothing has been rendered yet, as
        // that is replaced by a new one. A pipe has no length either.
        StateFile file;
        file.Size(kWidth, kHeight).Add(Block(0, 0, 3, 3, 0.1f), 0);
        const ContinuedRender render(file, false, true, true);
        BOOST_CHECK_EQUAL(render.stateFile.size(), file.bytes.size());
        BOOST_CHECK(render.stateFile == file.bytes);
        BOOST_CHECK_MESSAGE(render.start == nullptr, "the render is not started");
        BOOST_CHECK_MESSAGE(render.error.find("length") != std::string::npos, "the error says what is wrong: " << render.error);
        BOOST_CHECK_MESSAGE(render.error.find(render.stateFileName) != std::string::npos, "the error names the state file: " << render.error);
    }
#endif

    BOOST_AUTO_TEST_CASE( HeaderWithoutSize )
    {
        // versions that do not know of it leave what was in memory
        StateFile file;
        for (size_t i = 32; i < 512; ++i)
            file.bytes[i] = char(i * 7 + 1);
        file.Add(Block(0, 0, 3, 3, 0.1f), 0);
        const ContinuedRender render(file);
        BOOST_CHECK_EQUAL(render.error, "");
        BOOST_CHECK_EQUAL(render.Finished(), "1+");
    }

    BOOST_AUTO_TEST_CASE( NewStateFile )
    {
        StateFile expected;
        expected.Size(kWidth, kHeight);
        BOOST_CHECK_EQUAL(expected.bytes.size(), 512);
        const ContinuedRender render(expected, false, false);
        BOOST_CHECK_EQUAL(render.error, "");
        BOOST_CHECK_EQUAL(render.Finished(), "0+");
        BOOST_CHECK(render.stateFile == expected.bytes);
    }

    BOOST_AUTO_TEST_CASE( DamagedFile )
    {
        // what stands before the damage is used, and the damaged block is rendered again
        struct { const char *what; POVMS_Message msg; } damaged[] = {
            { "a pixel too few",            Block(4, 0, 7, 3, 0.2f, 1, 1) },
            { "no pixels",                  Block(4, 0, 7, 3, 0.2f, 1, 16) },
            { "right edge left of the left one", Block(7, 0, 4, 3, 0.2f) },
            { "lower edge above the upper one",  Block(4, 3, 7, 0, 0.2f) },
            { "left edge below zero",       Block(-4, 0, 3, 3, 0.2f) },
            { "pixel size 0",               Block(4, 0, 7, 3, 0.2f, 0) },
            { "single pixels of size 0",    Pixels({ 4, 0, 5, 0 }, 0.2f, 0) }
        };
        for (auto& block : damaged)
        {
            BOOST_TEST_CONTEXT(block.what)
            {
                StateFile file;
                file.Add(Block(0, 0, 3, 3, 0.1f), 0).Add(block.msg, 1).Add(Block(8, 0, 9, 3, 0.3f), 2);
                const ContinuedRender render(file);
                BOOST_CHECK_EQUAL(render.error, "");
                BOOST_CHECK_EQUAL(render.Finished(), "1+");
                BOOST_CHECK_EQUAL(render.picture, "1111......\n1111......\n1111......\n1111......\n..........\n..........\n");
            }
        }
    }

    BOOST_AUTO_TEST_CASE( BlocksOfAnotherRender )
    {
        const BlockSettings settings[] = {
            { 40, 24,  8, 0, 0,   1,     1,    40,    24    },
            { 48, 24,  8, 0, 0,   1,     1,    48,    24    },
            { 37, 24,  8, 0, 0,   1,     1,    37,    24    },  // as many blocks as the first, but narrower ones at the end of a row
            { 40, 21,  8, 0, 0,   1,     1,    40,    21    },
            { 40, 24, 10, 0, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 1, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 2, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 3, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 4, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 5, 0,   1,     1,    40,    24    },
            { 40, 24,  8, 0, 7,   1,     1,    40,    24    },
            { 40, 24,  8, 2, 7,   1,     1,    40,    24    },
            { 40, 24,  8, 0, 0,   0.1f,  0.1f,  0.9f,  0.9f },
            { 40, 24,  8, 0, 0,   1,     1,    33,    24    }   // the last column of blocks is one pixel wide
        };
        const size_t count = sizeof(settings) / sizeof(settings[0]);
        bool parsed = false;

        pov_tests::Parse(pov_tests::kVersion + pov_tests::kObject, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            std::vector<Ints> blocks(count);
            Ints again;
            for (size_t i = 0; i < count; ++i)
            {
                BOOST_CHECK_EQUAL(Render(scene, context, settings[i], Ints(), blocks[i]), "");
                BOOST_CHECK_GE(blocks[i].size(), 5 * 12);
            }
            for (size_t i = 0; i < count; ++i)
            {
                for (size_t j = 0; j < count; ++j)
                {
                    const std::string error = Render(scene, context, settings[i], blocks[j], again);
                    BOOST_CHECK_MESSAGE(error.empty() == (i == j), "blocks of render " << j << " in render " << i << ": \"" << error << "\"");
                }
            }

            // what a render has finished before it was stopped fits as well: a part of the blocks, in any order
            Ints part;
            for (size_t block : { 3, 0, 7 })
                part.insert(part.end(), blocks[6].begin() + 5 * block, blocks[6].begin() + 5 * block + 5);
            BOOST_CHECK_EQUAL(Render(scene, context, settings[6], part, again), "");

            // a pixel at the edge of a block may have been drawn by an earlier pass of a preview, and so be missing in the last one:
            // that changes the rectangle only where a block has a single column or row
            Ints column(blocks[13].begin() + 5 * 4, blocks[13].begin() + 5 * 5);
            BOOST_REQUIRE_EQUAL(column[1], column[3]);
            column[2] += 1;
            BOOST_CHECK_EQUAL(Render(scene, context, settings[13], column, again), "");

            // a number that no block of the render has
            for (int number : { -1, 15 })
            {
                Ints odd(blocks[0].begin(), blocks[0].begin() + 5);
                odd[0] = number;
                BOOST_CHECK_NE(Render(scene, context, settings[0], odd, again), "");
            }

            // A height that is larger shows only when the last row of blocks has been reached.
            BlockSettings higher = settings[0];
            higher.height = 32;
            higher.bottom = 32;
            BOOST_CHECK_EQUAL(Render(scene, context, higher, Ints(blocks[0].begin(), blocks[0].begin() + 5 * 10), again), "");
        });
        BOOST_CHECK(parsed);
    }

    BOOST_AUTO_TEST_CASE( BlocksThatCannotBeDrawn )
    {
        // the function that draws a block relies on nobody else to have looked at it
        struct { const char *what; POVMS_Message msg; } blocks[] = {
            { "reaches over the right edge", Block(8, 0, 11, 3, 0.3f) },
            { "reaches over the lower edge", Block(0, 4, 3, 7, 0.4f) },
            { "a pixel too few",             Block(4, 0, 7, 3, 0.2f, 1, 1) },
            { "pixel size 0",                Block(4, 0, 7, 3, 0.2f, 0) },
            { "pixel size below 0",          Block(4, 0, 7, 3, 0.2f, -1) }
        };
        for (auto& block : blocks)
        {
            BOOST_TEST_CONTEXT(block.what)
            {
                SceneData scene;
                ViewData onlyImage, onlyDisplay;
                onlyImage.image = ImageProcessing(kWidth, kHeight).GetImage();
                std::shared_ptr<PictureDisplay> display(new PictureDisplay);
                onlyDisplay.display = display;
                onlyImage.greyscaleDisplay = onlyDisplay.greyscaleDisplay = false;
                BOOST_CHECK_THROW(ImageMessageHandler().HandleMessage(scene, onlyImage, block.msg.GetIdentifier(), block.msg), pov_base::Exception);
                BOOST_CHECK_THROW(ImageMessageHandler().HandleMessage(scene, onlyDisplay, block.msg.GetIdentifier(), block.msg), pov_base::Exception);
                BOOST_CHECK_EQUAL(Text(*onlyImage.image).find_first_not_of(".\n"), std::string::npos);
                BOOST_CHECK_EQUAL(display->drawn.find_first_not_of("."), std::string::npos);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( LargePixelsAtTheEdge )
    {
        SceneData scene;
        ViewData view;
        view.image = ImageProcessing(kWidth, kHeight).GetImage();
        view.greyscaleDisplay = false;
        POVMS_Message block = Block(0, 0, 9, 5, 0.6f, 4);
        BOOST_CHECK_NO_THROW(ImageMessageHandler().HandleMessage(scene, view, block.GetIdentifier(), block));
        BOOST_CHECK_EQUAL(Text(*view.image), "6666666666\n6666666666\n6666666666\n6666666666\n6666666666\n6666666666\n");
    }

    // Until the image has been written, the state file is all that is left of the render if something goes wrong.
    BOOST_AUTO_TEST_CASE( StateFileOfAFinishedRender )
    {
        const ContinuedRender render(StateFile(), true);
        BOOST_CHECK_EQUAL(render.error, "");
        BOOST_CHECK_EQUAL(render.stateFiles, "finished: yes no ");
        BOOST_CHECK_EQUAL(render.stateFile, "");
    }

    // The finished blocks are not rendered again, but the progress is that of the whole image.
    BOOST_AUTO_TEST_CASE( Progress )
    {
        const BlockSettings settings = { 40, 21, 8, 0, 0, 1, 1, 40, 21 }; // 5 x 3 blocks, those of the last row 5 pixels high
        bool parsed = false;
        pov_tests::Parse(pov_tests::kVersion + pov_tests::kObject, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            Ints blocks, finished;
            BOOST_CHECK_EQUAL(Render(scene, context, settings, Ints(), blocks), "");
            for (size_t i = 0; i < blocks.size(); i += 5)
                if ((blocks[i] < 5) || (blocks[i] == 7) || (blocks[i] == 11))
                    finished.insert(finished.end(), blocks.begin() + i, blocks.begin() + i + 5);
            const int finishedPixels = 6 * 8 * 8 + 8 * 5;

            for (bool continued : { false, true })
            {
                for (int preview : { 1, 8 })
                {
                    BOOST_TEST_CONTEXT((continued ? "continued" : "from the start") << ", largest square " << preview)
                    {
                        ProgressReceiver progress(context);
                        BOOST_CHECK_EQUAL(Render(scene, context, settings, [&](POVMS_Object& options)
                        {
                            options.SetInt(kPOVAttrib_PreviewStartSize, preview);
                            options.SetInt(kPOVAttrib_PreviewEndSize, 1);
                            if (continued)
                            {
                                Ints others = { 7, 11 };
                                options.SetInt(kPOVAttrib_PixelId, 5); // (all before this one)
                                options.SetIntVector(kPOVAttrib_PixelSkipList, others);
                                options.SetIntVector(kPOVAttrib_PixelBlockList, finished);
                            }
                        }), "");
                        const Ints& done = progress.done;
                        BOOST_REQUIRE(!done.empty());
                        BOOST_CHECK_EQUAL(std::count(progress.all.begin(), progress.all.end(), 40 * 21), done.size());
                        BOOST_CHECK_EQUAL(std::count(progress.restored.begin(), progress.restored.end(), continued ? finishedPixels : -1), done.size());
                        BOOST_CHECK_GT(*std::min_element(done.begin(), done.end()), continued ? finishedPixels : 0);
                        BOOST_CHECK_EQUAL(*std::max_element(done.begin(), done.end()), 40 * 21);

                        // each pass begins anew, and each gets to the end
                        int passes = 0;
                        for (size_t i = 0; i < done.size(); ++i)
                            passes += (done[i] == 40 * 21) && ((i + 1 == done.size()) || (done[i + 1] < done[i]));
                        BOOST_CHECK_EQUAL(passes, preview == 1 ? 1 : 4);
                    }
                }
            }
        });
        BOOST_CHECK(parsed);
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( RealTime )

    // The pixels of all frames together are soon more than an `int` can hold.
    BOOST_AUTO_TEST_CASE( PixelCount )
    {
        bool parsed = false;
        pov_tests::Parse(pov_tests::kVersion + pov_tests::kObject, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            FrameReceiver receiver(context);
            RenderFrames(scene, context, [&] { return receiver.counts.size() >= 3; });
            BOOST_REQUIRE_GE(receiver.counts.size(), 3);
            for (size_t i = 0; i < 3; ++i)
                BOOST_CHECK_EQUAL(receiver.counts[i], (long long)(i + 1) * kFrameSize * kFrameSize);
        });
        BOOST_CHECK(parsed);
    }

    // While the front end has not dealt with the last two frames, no other is sent.
    BOOST_AUTO_TEST_CASE( FramesLeftOut )
    {
        bool parsed = false;
        pov_tests::Parse(pov_tests::kVersion + pov_tests::kObject, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            const std::shared_ptr<FrameReceipt> receipt(new FrameReceipt);
            FrameReceipt::Register(kViewId, receipt);
            {
                FrameReceiver receiver(context);
                RenderFrames(scene, context, [&] { return !receiver.counts.empty() && (receiver.counts.back() >= 20 * kFrameSize * kFrameSize); });
                BOOST_CHECK_GE(receiver.counts.back(), 20 * kFrameSize * kFrameSize);
                BOOST_CHECK_EQUAL(receiver.frames, 2);
                receipt->Acknowledge();
                receipt->Acknowledge();
            }
            {
                FrameReceiver receiver(context);
                int handled = 0;
                RenderFrames(scene, context, [&]
                {
                    for (; handled < receiver.frames; ++handled)
                        receipt->Acknowledge();
                    return receiver.frames >= 10;
                });
                BOOST_CHECK_GE(receiver.frames, 10);
            }
            FrameReceipt::Unregister(kViewId);
            BOOST_CHECK(FrameReceipt::Find(kViewId) == nullptr);
            {
                FrameReceiver receiver(context);
                RenderFrames(scene, context, [&] { return receiver.counts.size() >= 20; });
                BOOST_CHECK_EQUAL(receiver.frames, receiver.counts.size());
            }
        });
        BOOST_CHECK(parsed);
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( MosaicPreview )

    BOOST_AUTO_TEST_CASE( SamePictureAsWithout )
    {
        // each pixel has a colour of its own
        const std::string colours = pov_tests::kVersion +
            "global_settings { assumed_gamma 1 } camera { orthographic location <0.5, 0.5, -1> direction z right x up y }\n"
            "plane { z, 0 finish { ambient 0 diffuse 0 emission 1 } pigment { average pigment_map {\n"
            "    [1 gradient x color_map { [0 rgb 0] [1 rgb x] }] [1 gradient y color_map { [0 rgb 0] [1 rgb y] }] } } }\n";
        const int width = 50, height = 36;
        const struct
        {
            float left, top, right, bottom; // of the part, as columns and rows from 1 or as fractions
            int size, pattern;              // of the blocks (pattern 3 begins with those at the lower right)
            int first, last;                // size of the squares
        } cases[] = {
            // the whole image, with blocks that the squares fit into, that are smaller, and that are not a multiple of them
            {  1,     1,     50,    36,     8, 0,  8, 1 },
            {  1,     1,     50,    36,     4, 3,  8, 1 },
            {  1,     1,     50,    36,    10, 0,  8, 1 },
            {  1,     1,     50,    36,    11, 3,  8, 1 },
            // parts that begin at an odd column and an even row, counted from 0, or at a multiple of 4 that is none of 8
            {  4,     7,     47,    31,     8, 0,  8, 1 },
            {  4,     7,     47,    31,    10, 3,  8, 1 },
            {  5,     5,     50,    36,     8, 0,  8, 1 },
            { 25,     2,     25,    35,     8, 0,  8, 1 },
            // the squares are on the display only
            {  0.2f,  0.25f,  0.8f,  0.75f, 8, 0,  8, 4 },
            {  4,     7,     47,    31,     4, 3,  8, 4 }
        };

        // of a render that is continued, every third block is finished
        Ints finished, unfinished;
        for (int i = 0; i < width * height; ++i)
            (i % 3 == 1 ? finished : unfinished).push_back(i);

        bool parsed = false;
        pov_tests::Parse(colours, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            for (const auto& c : cases)
            {
                BOOST_TEST_CONTEXT("part " << c.left << "," << c.top << " to " << c.right << "," << c.bottom << ", blocks of " << c.size << ", pattern " << c.pattern <<
                                   ", squares from " << c.first << " to " << c.last)
                {
                    const auto render = [&](Picture& picture, bool preview, Ints skip)
                    {
                        PictureReceiver receiver(context, picture);
                        const BlockSettings settings = { width, height, c.size, c.pattern, 0, c.left, c.top, c.right, c.bottom };
                        BOOST_CHECK_EQUAL(Render(scene, context, settings, [&](POVMS_Object& options)
                        {
                            options.SetInt(kPOVAttrib_PreviewStartSize, preview ? c.first : 1);
                            options.SetInt(kPOVAttrib_PreviewEndSize, preview ? c.last : 1);
                            if (!skip.empty())
                                options.SetIntVector(kPOVAttrib_PixelSkipList, skip);
                        }), "");
                    };

                    Picture plain(width, height), whole(width, height), continued(width, height);
                    render(plain, false, Ints());

                    render(whole, true, Ints());
                    BOOST_CHECK_EQUAL(whole.CountDifferent(plain), 0);
                    if (c.last == 1) // (then no pixel has to be traced twice)
                        BOOST_CHECK_EQUAL(whole.traced, plain.traced);

                    render(continued, false, unfinished);
                    render(continued, true, finished);
                    BOOST_CHECK_EQUAL(continued.CountDifferent(plain), 0);
                }
            }
        });
        BOOST_CHECK(parsed);
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( OldTextures )

    BOOST_AUTO_TEST_CASE( Turbulence )
    {
        // In scenes for versions below 3.0 a texture can have a pattern without a `pigment` statement. It has to look as with one. (The
        // noise generator has to be named, as scenes below 3.5 have another one.)
        const int width = 24, height = 18;
        const std::string start = pov_tests::kVersion + "global_settings { assumed_gamma 1 noise_generator 2 } camera { orthographic location <1, 1, -1> direction z right 4*x up 3*y }\n";
        const std::string map = " color_map { [0, 1 color red 0 color red 1] } ";
        const auto render = [&](const std::string& plane, Picture& picture)
        {
            const pov_tests::Outcome outcome = pov_tests::Parse(start + plane, pov_tests::Files(), [&](pov::Scene& scene, void *context)
            {
                PictureReceiver receiver(context, picture);
                const BlockSettings settings = { width, height, 8, 0, 0, 1, 1, float(width), float(height) };
                BOOST_CHECK_EQUAL(Render(scene, context, settings, [](POVMS_Object&) {}), "");
            });
            BOOST_CHECK_EQUAL(outcome.error, "");
        };
        for (const std::string& pattern : { "marble", "wood", "bozo", "agate" })
            BOOST_TEST_CONTEXT(pattern)
            {
                const std::string turbulent = pattern + " turbulence 0.5" + map;
                Picture withPigment(width, height), without(width, height), calm(width, height);
                render("plane { z, 0 texture { pigment { " + turbulent + " } finish { ambient 1 diffuse 0 } } }", withPigment);
                render("#version 1.0; plane { z, 0 texture { " + turbulent + " ambient 1 diffuse 0 } }", without);
                render("#version 1.0; plane { z, 0 texture { " + pattern + map + " ambient 1 diffuse 0 } }", calm);
                BOOST_CHECK_EQUAL(without.CountDifferent(withPigment), 0);
                BOOST_CHECK_GT(without.CountDifferent(calm), width * height / 2);
            }
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( RadiosityPreview )

    BOOST_AUTO_TEST_CASE( StaysInThePart )
    {
        // The pretrace is shown in squares. What they cover outside the part that is rendered would stay on the display, as nothing else is drawn there.
        const std::string wall = pov_tests::kVersion +
            "global_settings { assumed_gamma 1 radiosity { count 5 pretrace_start 0.2 pretrace_end 0.04 } }\n"
            "camera { orthographic location <0.5, 0.5, -1> direction z right x up y } light_source { <1, 2, -3>, 1 } plane { z, 0 pigment { rgb 1 } }\n";
        const int width = 50, height = 36;
        const struct { int left, top, right, bottom, size; } cases[] = {
            { 1, 1, 50, 36, 8 }, { 4, 7, 47, 31, 8 }, { 4, 7, 47, 31, 11 }, { 1, 1, 9, 8, 32 }, { 21, 3, 21, 30, 8 }
        };

        bool parsed = false;
        pov_tests::Parse(wall, pov_tests::Files(), [&](pov::Scene& scene, void *context)
        {
            parsed = true;
            for (const auto& c : cases)
            {
                Picture picture(width, height);
                PictureReceiver receiver(context, picture);
                const BlockSettings settings = { width, height, c.size, 0, 0, float(c.left), float(c.top), float(c.right), float(c.bottom) };
                BOOST_TEST_CONTEXT("part " << c.left << "," << c.top << " to " << c.right << "," << c.bottom << ", blocks of " << c.size)
                {
                    BOOST_CHECK_EQUAL(Render(scene, context, settings, [](POVMS_Object&) {}), "");
                    BOOST_CHECK_GT(picture.traced, (c.right - c.left + 1) * (c.bottom - c.top + 1)); // (there has been a pretrace)
                    BOOST_CHECK_EQUAL(picture.CountOutside(c.left - 1, c.top - 1, c.right - 1, c.bottom - 1), 0);
                }
            }
        });
        BOOST_CHECK(parsed);
    }

    BOOST_AUTO_TEST_CASE( NoneIfTooSmall )
    {
        // If even the first step of the pretrace would be much finer than the picture, there is none. The number of steps, as worked out, is negative then.
        const struct { const char *start; int width, height; bool pretrace; } cases[] = {
            { "", 1, 1, false }, { "", 2, 1, false }, { "", 2, 2, false }, { "", 3, 3, false }, { "", 1, 3, false }, { "", 16, 12, true },
            { "pretrace_start 0.01 pretrace_end 0.01", 25, 19, false }, { "pretrace_start 0.01 pretrace_end 0.01", 100, 2, true },
            { "pretrace_start 0.001 pretrace_end 0.001", 50, 36, false }
        };
        for (const auto& c : cases)
        {
            bool parsed = false;
            const std::string wall = pov_tests::kVersion + "global_settings { assumed_gamma 1 radiosity { count 5 " + c.start + " } }\n"
                "camera { orthographic location <0.5, 0.5, -1> direction z right x up y } light_source { <1, 2, -3>, 1 } plane { z, 0 pigment { rgb 1 } }\n";
            pov_tests::Parse(wall, pov_tests::Files(), [&](pov::Scene& scene, void *context)
            {
                parsed = true;
                for (bool reproducible : { false, true })
                    BOOST_TEST_CONTEXT(c.width << "x" << c.height << " " << c.start << (reproducible ? ", high reproducibility" : ""))
                    {
                        Picture picture(c.width, c.height);
                        PictureReceiver receiver(context, picture);
                        const BlockSettings settings = { c.width, c.height, 8, 0, 0, 1, 1, float(c.width), float(c.height) };
                        BOOST_CHECK_EQUAL(Render(scene, context, settings, [&](POVMS_Object& options)
                        {
                            options.SetBool(kPOVAttrib_HighReproducibility, reproducible);
                        }), "");
                        if (c.pretrace)
                            BOOST_CHECK_GT(picture.traced, c.width * c.height);
                        else
                            BOOST_CHECK_EQUAL(picture.traced, c.width * c.height);
                    }
            });
            BOOST_CHECK(parsed);
        }
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( SmallPictures )

    BOOST_AUTO_TEST_CASE( BokehWithoutColourMap )
    {
        // changes.txt: "A focal-blur camera whose `bokeh` pigment was a pattern without a colour map, e.g. `bokeh { pigment { bozo } }`, crashed
        // as soon as the render started." Without a map, most patterns go from black to white.
        const std::string scene = "light_source { <1, 2, -3>, 1 } sphere { 0, 1 pigment { rgb 1 } }\n"
            "camera { location -5*z look_at 0 focal_point -3*z aperture 0.7 blur_samples 30 bokeh { pigment { ";
        Picture without(kSmall, kSmall), with(kSmall, kSmall), even(kSmall, kSmall);
        RenderSmall(scene + "bozo } } }", without);
        RenderSmall(scene + "leopard scale 0.05 } } }", without);
        RenderSmall(scene + "leopard scale 0.05 color_map { [0 rgb 0] [1 rgb 1] } } } }", with);
        RenderSmall(scene + "rgb 1 } } }", even);
        BOOST_CHECK_EQUAL(without.CountDifferent(with), 0);
        BOOST_CHECK_GT(without.CountDifferent(even), 0);
    }

    BOOST_AUTO_TEST_CASE( SubsurfaceSettingsAfterTheObject )
    {
        // GitHub issue 122: an object with a `subsurface` finish that stood before the `subsurface` block of `global_settings` crashed the render.
        const std::string view = "camera { location -5*z direction 3*z } light_source { <1, 2, -3>, 1 }\n",
            settings = "global_settings { mm_per_unit 10 subsurface { samples 10, 5 } }\n", finish = "pigment { rgb 1 } finish { subsurface { translucency 0.2 } } ";
        for (const std::string& object : { "sphere { 0, 0.8 " + finish + "}\n",
                                           "union { sphere { -0.4*x, 0.4 } difference { box { <0, -0.4, -0.4>, 0.8 } sphere { <0.4, 0, -0.4>, 0.3 } } " + finish + "}\n" })
        {
            Picture settingsFirst(kSmall, kSmall), objectFirst(kSmall, kSmall), none(kSmall, kSmall);
            RenderSmall(view + settings + object, settingsFirst);
            RenderSmall(view + object + settings, objectFirst);
            RenderSmall(view + object, none);
            BOOST_CHECK_EQUAL(objectFirst.CountDifferent(settingsFirst), 0);
            BOOST_CHECK_GT(objectFirst.CountDifferent(none), 0);
        }
    }

BOOST_AUTO_TEST_SUITE_END()
