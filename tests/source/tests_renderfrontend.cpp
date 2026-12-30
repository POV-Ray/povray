//******************************************************************************
///
/// @file tests/source/tests_renderfrontend.cpp
///
/// POV-Ray unit tests for what a pause or a resume does to the state of a view
/// (@ref pov_frontend::RenderFrontendBase) when the front end is behind with its messages.
///
/// The rule is the one stated in `RenderFrontendBase::PauseRender()`: the back end acts on the
/// request at once, so a reply that comes too late, because it is queued behind finished blocks of
/// the picture, does not make the request a failure; and a "done" that is handled while the reply is
/// awaited stands. The back end here is a stand-in that knows only whether it renders and whether it
/// is paused, and the clock is the tests' own (`povms_hooks.h`): no test here waits.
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

#include <functional>
#include <memory>
#include <string>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "povms_hooks.h"

#include "base/pov_err.h"
#include "frontend/console.h"
#include "frontend/display.h"
#include "frontend/renderfrontend.h"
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
