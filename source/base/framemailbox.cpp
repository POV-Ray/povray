//******************************************************************************
///
/// @file base/framemailbox.cpp
///
/// Implementations related to handing finished frames to a display without a
/// message queue.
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
//------------------------------------------------------------------------------
// SPDX-License-Identifier: AGPL-3.0-or-later
//******************************************************************************

// Unit header file must be the first file included within POV-Ray *.cpp files (pulls in config)
#include "base/framemailbox.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <map>
#include <memory>
#include <mutex>
#include <utility>

// POV-Ray header files (base module)
#include "base/image/dither.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

//******************************************************************************

namespace
{

typedef std::map<int, std::weak_ptr<FrameMailbox>> MailboxRegistry;

std::mutex& RegistryMutex()
{
    static std::mutex theMutex;
    return theMutex;
}

MailboxRegistry& Registry()
{
    static MailboxRegistry theRegistry;
    return theRegistry;
}

}
// end of anonymous namespace

//******************************************************************************

FrameMailbox::FrameMailbox(unsigned int width, unsigned int height, const GammaCurvePtr& workingGamma, const GammaCurvePtr& displayGamma, bool greyscale) :
    mWidth(width),
    mHeight(height),
    mWorkingGamma(workingGamma),
    mDisplayGamma(displayGamma),
    mGreyscale(greyscale),
    mWriteBuffer(nullptr),
    mWriteIndex(0),
    mReadyIndex(1),
    mReadIndex(2),
    mFresh(false),
    mFrameCount(0),
    mReadySerial(0),
    mClosed(false),
    mNotifyFunction(nullptr),
    mNotifyContext(nullptr)
{
    // opaque black, which is what a pixel that is never rendered has always been shown as
    RGBAFloat black;
    black.red = black.green = black.blue = 0.0f;
    black.alpha = 1.0f;

    for (int i = 0; i < 3; i++)
        mBuffers[i].assign(size_t(width) * size_t(height), black);

    mWriteBuffer.store(mBuffers[mWriteIndex].data(), std::memory_order_release);
}

FrameMailbox::~FrameMailbox()
{
    // nothing to do
}

const RGBAFloat *FrameMailbox::TakeFrame(unsigned int *serial)
{
    std::lock_guard<std::mutex> lock(mMutex);

    if (mFresh == false)
        return nullptr;

    std::swap(mReadIndex, mReadyIndex);
    mFresh = false;

    if (serial != nullptr)
        *serial = mReadySerial;

    return mBuffers[mReadIndex].data();
}

void FrameMailbox::SetNotify(NotifyFunction *function, void *context)
{
    std::lock_guard<std::mutex> lock(mMutex);

    mNotifyFunction = function;
    mNotifyContext = context;
}

bool FrameMailbox::IsClosed() const
{
    std::lock_guard<std::mutex> lock(mMutex);

    return mClosed;
}

unsigned int FrameMailbox::GetFrameCount() const
{
    std::lock_guard<std::mutex> lock(mMutex);

    return mFrameCount;
}

void FrameMailbox::EncodeRGBA8(const RGBAFloat *frame, unsigned char *rgba8) const
{
    // The 8-bit display path encodes the values as the back end delivers them, so the working
    // gamma is applied again first: the values are then quantized and dithered just as there.
    // (Greyscale has been dealt with when the frame was written.)
    const float* table = (GammaCurve::IsNeutral(mDisplayGamma) ? nullptr : mDisplayGamma->GetLookupTable(255));

    for (unsigned int y = 0; y < mHeight; y++)
    {
        for (unsigned int x = 0; x < mWidth; x++, frame++, rgba8 += 4)
        {
            float dither = GetDitherOffset(x, y);

            rgba8[0] = static_cast<unsigned char>(IntEncode(mDisplayGamma, table, GammaCurve::Encode(mWorkingGamma, frame->red),   255, dither));
            rgba8[1] = static_cast<unsigned char>(IntEncode(mDisplayGamma, table, GammaCurve::Encode(mWorkingGamma, frame->green), 255, dither));
            rgba8[2] = static_cast<unsigned char>(IntEncode(mDisplayGamma, table, GammaCurve::Encode(mWorkingGamma, frame->blue),  255, dither));
            rgba8[3] = static_cast<unsigned char>(IntEncode(frame->alpha, 255, dither));
        }
    }
}

void FrameMailbox::Open()
{
    std::lock_guard<std::mutex> lock(mMutex);

    mClosed = false;
}

void FrameMailbox::Publish()
{
    std::lock_guard<std::mutex> lock(mMutex);

    // the frame the display may be reading is never touched: the frame just finished replaces
    // the newest finished frame, whether or not that has been taken, and its buffer is written next
    std::swap(mWriteIndex, mReadyIndex);
    mReadySerial = ++mFrameCount;
    mFresh = true;
    mWriteBuffer.store(mBuffers[mWriteIndex].data(), std::memory_order_release);

    if (mNotifyFunction != nullptr)
        mNotifyFunction(mNotifyContext);
}

void FrameMailbox::Close()
{
    std::lock_guard<std::mutex> lock(mMutex);

    if (mClosed == false)
    {
        mClosed = true;

        if (mNotifyFunction != nullptr)
            mNotifyFunction(mNotifyContext);
    }
}

void FrameMailbox::Register(int viewId, const std::shared_ptr<FrameMailbox>& mailbox)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    MailboxRegistry& registry = Registry();

    // forget the mailboxes that are no longer in use
    for (MailboxRegistry::iterator i = registry.begin(); i != registry.end(); )
    {
        if (i->second.expired())
            registry.erase(i++);
        else
            ++i;
    }

    registry[viewId] = mailbox;
}

void FrameMailbox::Unregister(int viewId)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());

    Registry().erase(viewId);
}

std::shared_ptr<FrameMailbox> FrameMailbox::Find(int viewId)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    MailboxRegistry& registry = Registry();

    MailboxRegistry::iterator i = registry.find(viewId);
    if (i == registry.end())
        return std::shared_ptr<FrameMailbox>();

    return i->second.lock();
}

//******************************************************************************

}
// end of namespace pov_base
