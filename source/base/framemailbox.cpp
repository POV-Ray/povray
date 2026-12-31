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

/// What has been registered under the identifiers of views.
template<typename T>
class Registry final
{
    public:

        void Register(int viewId, const std::shared_ptr<T>& item)
        {
            std::lock_guard<std::mutex> lock(mMutex);

            // forget what is no longer in use
            for (auto i = mItems.begin(); i != mItems.end(); )
            {
                if (i->second.expired())
                    i = mItems.erase(i);
                else
                    ++i;
            }

            mItems[viewId] = item;
        }

        void Unregister(int viewId)
        {
            std::lock_guard<std::mutex> lock(mMutex);

            mItems.erase(viewId);
        }

        std::shared_ptr<T> Find(int viewId)
        {
            std::lock_guard<std::mutex> lock(mMutex);

            const auto i = mItems.find(viewId);
            if (i == mItems.end())
                return std::shared_ptr<T>();

            return i->second.lock();
        }

    private:

        std::mutex                      mMutex;
        std::map<int, std::weak_ptr<T>> mItems;
};

Registry<FrameMailbox>& Mailboxes()
{
    static Registry<FrameMailbox> theRegistry;
    return theRegistry;
}

Registry<FrameReceipt>& Receipts()
{
    static Registry<FrameReceipt> theRegistry;
    return theRegistry;
}

/// Number of equal parts the level table divides the range from 0 to 1 into. A power of two, so
/// that multiplying by it is exact, and a value is always looked up in the part it lies in.
const unsigned int kLevelTableParts = 4096;

/// Makes the table that tells, for each part of the range from 0 to 1, the highest 8-bit level
/// that does not stand for more than the lowest value of that part. (There is one entry more
/// than there are parts, for the value 1.)
///
/// @param[in]  decoded     The value each of the 256 levels stands for, in ascending order.
///
std::vector<unsigned char> MakeLevelTable(const float* decoded)
{
    std::vector<unsigned char> levels(kLevelTableParts + 1);
    unsigned int level = 0;

    for (unsigned int part = 0; part <= kLevelTableParts; part++)
    {
        const float lowest = float(part) / float(kLevelTableParts);
        while ((level < 255) && (decoded[level + 1] <= lowest))
            level++;
        levels[part] = static_cast<unsigned char>(level);
    }
    return levels;
}

/// Encodes a value for an 8-bit display. The result is that of @ref IntEncode() with a table of
/// decoded values, which computes the level below the value with the transfer function, i.e.
/// (as a rule) with a power function for every value; here it is looked up.
///
/// @param[in]  decoded     The value each of the 256 levels stands for.
/// @param[in]  levels      The table made from it by @ref MakeLevelTable().
/// @param[in]  x           Value to encode.
/// @param[in]  qOff        Offset to add before quantization.
///
inline unsigned char EncodeWithLevelTable(const float* decoded, const unsigned char* levels, float x, float qOff)
{
    // (The comparisons are put so that something that is not a number becomes 0, not an index.)
    const float xEff = (x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f);

    // A part of the range can hold the values of several levels, if the display gamma is high.
    unsigned int v = levels[static_cast<unsigned int>(xEff * float(kLevelTableParts))];
    while ((v < 255) && (decoded[v + 1] <= xEff))
        v++;
    if (v == 255)
        return 255;

    const float threshold = (0.5 - qOff) * decoded[v] + (0.5 + qOff) * decoded[v + 1];
    return static_cast<unsigned char>(xEff > threshold ? v + 1 : v);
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

    if (GammaCurve::IsNeutral(mDisplayGamma) == false)
        mLevelTable = MakeLevelTable(mDisplayGamma->GetLookupTable(255));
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
    const GammaCurve* working = (GammaCurve::IsNeutral(mWorkingGamma) ? nullptr : mWorkingGamma.get());
    const float* decoded = (mLevelTable.empty() ? nullptr : mDisplayGamma->GetLookupTable(255));
    const unsigned char* levels = mLevelTable.data();

    for (unsigned int y = 0; y < mHeight; y++)
    {
        for (unsigned int x = 0; x < mWidth; x++, frame++, rgba8 += 4)
        {
            const float dither = GetDitherOffset(x, y);
            const float colour[3] = { frame->red, frame->green, frame->blue };

            for (int i = 0; i < 3; i++)
            {
                const float value = (working == nullptr ? colour[i] : working->Encode(colour[i]));

                if (decoded == nullptr)
                    rgba8[i] = static_cast<unsigned char>(IntEncode(mDisplayGamma, nullptr, value, 255, dither));
                else
                    rgba8[i] = EncodeWithLevelTable(decoded, levels, value, dither);
            }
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
    Mailboxes().Register(viewId, mailbox);
}

void FrameMailbox::Unregister(int viewId)
{
    Mailboxes().Unregister(viewId);
}

std::shared_ptr<FrameMailbox> FrameMailbox::Find(int viewId)
{
    return Mailboxes().Find(viewId);
}

//******************************************************************************

void FrameReceipt::Register(int viewId, const std::shared_ptr<FrameReceipt>& receipt)
{
    Receipts().Register(viewId, receipt);
}

void FrameReceipt::Unregister(int viewId)
{
    Receipts().Unregister(viewId);
}

std::shared_ptr<FrameReceipt> FrameReceipt::Find(int viewId)
{
    return Receipts().Find(viewId);
}

//******************************************************************************

}
// end of namespace pov_base
