//******************************************************************************
///
/// @file tests/source/tests_povms.cpp
///
/// POV-Ray unit tests for how long a POVMS request waits for its reply (@ref POVMS_Send() in mode
/// `kPOVMSSendMode_WaitReply`).
///
/// The rule is the one stated in that function: the request is given up after the time limit, which
/// is counted in seconds seen to pass between two looks at the queue, so that the time for which the
/// whole process was stopped does not use it up. The clock is the tests' own (`povms_hooks.h`): no
/// test here waits.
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

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "povms_hooks.h"

#include "base/pov_err.h"
#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;
using pov_tests::gPovmsClock;
using pov_tests::gPovmsMeanwhile;

namespace
{

const int kTimeLimit = 10;

/// A message context that answers every request it finds in its queue with "done".
class Answerer : public POVMS_MessageReceiver
{
public:
    explicit Answerer(POVMSContext c) : POVMS_MessageReceiver(c), context(c)
    {
        InstallFront(kPOVMsgClass_ViewControl, kPOVMSType_WildCard, this, &Answerer::Answer);
    }

    void HandleRequests()
    {
        while (POVMS_ProcessMessages(context, false, false) == kFalseErr) {}
    }

private:
    POVMSContext context;

    void Answer(POVMS_Message&, POVMS_Message& result, int)
    {
        result = POVMS_Message(result, result.GetClass(), kPOVMsgIdent_Done);
    }
};

/// Two contexts: one asks, the other one answers when a test tells it to.
struct WaitFixture
{
    POVMSContext asking = nullptr;
    POVMSContext answering = nullptr;
    POVMSAddress address = POVMSInvalidAddress;

    WaitFixture()
    {
        gPovmsClock = 1000000;
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&asking), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&answering), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(answering, &address), kNoErr);
    }

    ~WaitFixture()
    {
        gPovmsMeanwhile = nullptr;
        POVMS_CloseContext(asking);
        POVMS_CloseContext(answering);
    }

    /// Send a request and wait for the reply; returns the error it fails with, or `kNoErr`.
    int Ask()
    {
        POVMS_Message request(kPOVObjectClass_ControlData, kPOVMsgClass_ViewControl, kPOVMsgIdent_PauseRender);
        POVMS_Message result(kPOVObjectClass_ResultData);
        request.SetDestinationAddress(address);
        request.SetInt(kPOVMSMessageTimeoutID, kTimeLimit);
        try
        {
            POVMS_SendMessage(asking, request, &result, kPOVMSSendMode_WaitReply);
        }
        catch (pov_base::Exception& e)
        {
            return e.code();
        }
        BOOST_CHECK_EQUAL(result.GetIdentifier(), POVMSType(kPOVMsgIdent_Done));
        return kNoErr;
    }
};

}

BOOST_FIXTURE_TEST_SUITE( MessageWait, WaitFixture )

    BOOST_AUTO_TEST_CASE( Answered )
    {
        Answerer answerer(answering);
        long long start = gPovmsClock;
        int looks = 0;

        // the answer comes in the ninth second
        gPovmsMeanwhile = [&] { ++looks; if (looks == 9) answerer.HandleRequests(); else ++gPovmsClock; };
        BOOST_CHECK_EQUAL(Ask(), kNoErr);
        BOOST_CHECK_EQUAL(gPovmsClock - start, 8);
    }

    BOOST_AUTO_TEST_CASE( AnsweredAfterTheProcessWasStopped )
    {
        Answerer answerer(answering);

        // The process stands still for a while, longer than the time limit, and that includes the thread that
        // answers. It gets to its work only after the thread that asks has looked at the clock again.
        for (int stopped : { 12, 3600 })
        {
            BOOST_TEST_CONTEXT("stopped for " << stopped << " s")
            {
                int looks = 0;
                gPovmsMeanwhile = [&] { if (++looks == 1) gPovmsClock += stopped; else answerer.HandleRequests(); };
                BOOST_CHECK_EQUAL(Ask(), kNoErr);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( GivenUpAfterTheTimeLimit )
    {
        // the real queues return from a look after a fraction of a second at the latest
        for (int looksPerSecond : { 1, 4, 20 })
        {
            BOOST_TEST_CONTEXT(looksPerSecond << " looks per second")
            {
                long long start = gPovmsClock;
                int looks = 0;
                gPovmsMeanwhile = [&] { if (++looks % looksPerSecond == 0) ++gPovmsClock; };
                BOOST_CHECK_EQUAL(Ask(), kTimeoutErr);
                BOOST_CHECK_EQUAL(gPovmsClock - start, kTimeLimit);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( GivenUpAlthoughTheClockWasSet )
    {
        // a clock that is set forward or back in the middle of the wait counts as a second either way
        for (int change : { -3600, 3600 })
        {
            BOOST_TEST_CONTEXT("clock set by " << change << " s")
            {
                int looks = 0;
                gPovmsMeanwhile = [&] { ++looks; gPovmsClock += (looks == 3) ? change : 1; };
                BOOST_CHECK_EQUAL(Ask(), kTimeoutErr);
                BOOST_CHECK_EQUAL(looks, kTimeLimit);
            }
        }
    }

BOOST_AUTO_TEST_SUITE_END()
