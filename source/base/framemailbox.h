//******************************************************************************
///
/// @file base/framemailbox.h
///
/// Declarations related to handing finished frames to a display without a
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

#ifndef POVRAY_BASE_FRAMEMAILBOX_H
#define POVRAY_BASE_FRAMEMAILBOX_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "base/configbase.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

// POV-Ray header files (base module)
#include "base/image/colourspace.h"
#include "base/image/encoding.h"

namespace pov_base
{

//##############################################################################
///
/// @defgroup PovBaseFrameMailbox Frame Mailbox
/// @ingroup PovBase
///
/// @{

/// Hands finished frames from the render threads to a display, without a queue.
///
/// In real-time raytracing the back end can finish frames faster than a display
/// shows them. Sent as messages, the frames a display has not shown yet queue up
/// without limit, and are all still shown, one after another, when the render is
/// stopped. A mailbox holds three frame buffers instead: the one the render threads
/// write the frame in progress into, the newest finished frame, and the frame the
/// display has taken. Publishing a frame and taking one only exchange buffers, so
/// no pixel is copied and neither side waits for the other; a frame the display
/// does not take before the next is finished is dropped; and the memory used does
/// not depend on how fast frames are finished.
///
/// The front end creates a mailbox for a display that asks for one
/// (`pov_frontend::Display::WantsFrameMailbox()`), and registers it under the
/// view's identifier. The back end, which must be in the same process, looks for
/// it when a real-time render starts; where it finds none, it sends each frame as
/// a message, as it always has.
///
/// The pixels are of the kind a high dynamic range display is given (see
/// @ref RGBAFloat): linear, relative to the white of the 8-bit display path, not
/// clipped, alpha not premultiplied.
///
class FrameMailbox final
{
    public:

        /// Function called when a frame has been published and when the mailbox has been closed.
        typedef void NotifyFunction(void *context);

        /// @param[in]  width           Width of the frames in pixels.
        /// @param[in]  height          Height of the frames in pixels.
        /// @param[in]  workingGamma    Gamma curve the back end's pixel values are encoded with.
        /// @param[in]  displayGamma    Gamma curve the 8-bit display path encodes the back end's pixel
        ///                             values with, for @ref EncodeRGBA8().
        /// @param[in]  greyscale       Whether the display is to show shades of grey.
        FrameMailbox(unsigned int width, unsigned int height, const GammaCurvePtr& workingGamma, const GammaCurvePtr& displayGamma, bool greyscale);
        ~FrameMailbox();

        unsigned int GetWidth() const { return mWidth; }
        unsigned int GetHeight() const { return mHeight; }

        /// @name For the display
        ///
        /// These may be called from any thread, one thread at a time.
        ///
        /// @{

        /// Takes the newest finished frame, unless it has been taken already.
        ///
        /// @param[out] serial  If not `nullptr`, receives the number of the frame. Frames are
        ///                     numbered from 1 as they are finished, whether or not they are
        ///                     taken, so the numbers tell how many frames were dropped.
        /// @return             The frame, `GetWidth() * GetHeight()` pixels in rows from the top;
        ///                     it stays valid and unchanged until the next call that returns a
        ///                     frame, also after the mailbox has been closed. `nullptr` if no
        ///                     frame has been finished since the one last taken.
        ///
        const RGBAFloat *TakeFrame(unsigned int *serial = nullptr);

        /// Sets the function to call when a frame has been published and when the mailbox has
        /// been closed, or none (`nullptr`).
        ///
        /// For a published frame the function is called on a render thread, while the other
        /// render threads wait for it; for the closing of the mailbox, on the back end's thread
        /// that ends the render, for which the front end may be waiting at that moment. Either
        /// way the mailbox is locked: the function must return at once (set
        /// an event, post a message), must not call the mailbox and must not wait for another
        /// thread. Once SetNotify() has returned, the function set before is not running and
        /// will not be called again.
        ///
        void SetNotify(NotifyFunction *function, void *context);

        /// Tells whether the back end has finished with the mailbox: no more frames will be
        /// published. That is the case as soon as the render is stopped; after a render that
        /// has ended by a failure, not before its view is closed.
        bool IsClosed() const;

        /// Tells how many frames have been published so far.
        unsigned int GetFrameCount() const;

        /// Converts a frame into the pixels the 8-bit display path would have shown for it
        /// (the same gamma, quantization and dithering).
        ///
        /// @param[in]  frame   A frame of this mailbox, as returned by @ref TakeFrame().
        /// @param[out] rgba8   `GetWidth() * GetHeight()` pixels of four bytes each, in the order
        ///                     red, green, blue, alpha (the layout of
        ///                     `pov_frontend::Display::RGBA8`), in rows from the top.
        ///
        void EncodeRGBA8(const RGBAFloat *frame, unsigned char *rgba8) const;

        /// @}

        /// @name For the back end
        /// @{

        /// Tells the mailbox that a render is about to publish frames to it.
        void Open();

        /// Returns the buffer of the frame in progress, which the render threads write their
        /// pixels into; it changes with each call of @ref Publish().
        RGBAFloat *GetWriteBuffer() const { return mWriteBuffer.load(std::memory_order_acquire); }

        /// Makes the frame in progress the newest finished frame, and another buffer the frame
        /// in progress. To be called when no thread is writing to the frame.
        void Publish();

        /// Tells the mailbox that no more frames will be published.
        void Close();

        const GammaCurvePtr& GetWorkingGamma() const { return mWorkingGamma; }
        bool GetGreyscale() const { return mGreyscale; }

        /// @}

        /// @name Finding the mailbox of a view
        /// @{

        /// Makes a mailbox known as that of the view with the given identifier, in place of any
        /// registered for it before. The registry does not keep the mailbox alive.
        static void Register(int viewId, const std::shared_ptr<FrameMailbox>& mailbox);

        /// Removes the registration of the given view's mailbox, if any.
        static void Unregister(int viewId);

        /// Returns the mailbox registered for the given view, or `nullptr` if there is none.
        static std::shared_ptr<FrameMailbox> Find(int viewId);

        /// @}

    private:

        unsigned int            mWidth;
        unsigned int            mHeight;
        GammaCurvePtr           mWorkingGamma;
        GammaCurvePtr           mDisplayGamma;
        bool                    mGreyscale;

        /// For @ref EncodeRGBA8(): where in the display gamma's levels to look for a value; empty
        /// if the display gamma is neutral. See `MakeLevelTable()`.
        std::vector<unsigned char> mLevelTable;

        std::vector<RGBAFloat>  mBuffers[3];
        std::atomic<RGBAFloat*> mWriteBuffer;       ///< `mBuffers[mWriteIndex]`, for the render threads.

        mutable std::mutex      mMutex;             ///< Protects everything below.
        int                     mWriteIndex;        ///< Buffer of the frame in progress.
        int                     mReadyIndex;        ///< Buffer of the newest finished frame.
        int                     mReadIndex;         ///< Buffer of the frame the display has taken.
        bool                    mFresh;             ///< Whether the newest finished frame has not been taken yet.
        unsigned int            mFrameCount;        ///< Number of frames published.
        unsigned int            mReadySerial;       ///< Number of the newest finished frame.
        bool                    mClosed;
        NotifyFunction*         mNotifyFunction;
        void*                   mNotifyContext;

        FrameMailbox() = delete;
        FrameMailbox(const FrameMailbox&) = delete;
        FrameMailbox& operator=(const FrameMailbox&) = delete;
};

/// Keeps the frames of a real-time render that are sent as messages from queueing up.
///
/// Where a display takes no frames from a @ref FrameMailbox, the back end sends each of them as a
/// message. With this, it learns how many of them the front end has not dealt with yet, and
/// leaves out the frames that are finished while there are two: the one that the front end is
/// working on, and one for it to go on with, so that it need not wait for the next.
///
/// The front end creates it and registers it under the view's identifier. Where the back end finds
/// none when the render starts, it sends every frame.
///
class FrameReceipt final
{
    public:

        FrameReceipt() : mAwaited(0) {}

        /// For the back end: asks whether a frame may be sent. If so, it has to be sent. To be
        /// called by one thread at a time.
        bool MaySend()
        {
            if (mAwaited >= 2)
                return false;
            ++mAwaited;
            return true;
        }

        /// For the front end: tells that it has dealt with a frame that was sent.
        void Acknowledge() { --mAwaited; }

        /// Makes a receipt known as that of the view with the given identifier, in place of any
        /// registered for it before. The registry does not keep the receipt alive.
        static void Register(int viewId, const std::shared_ptr<FrameReceipt>& receipt);

        /// Removes the registration of the given view's receipt, if any.
        static void Unregister(int viewId);

        /// Returns the receipt registered for the given view, or `nullptr` if there is none.
        static std::shared_ptr<FrameReceipt> Find(int viewId);

    private:

        std::atomic<int> mAwaited;      ///< The number of frames that have been sent and not been dealt with.
};

/// @}
///
//##############################################################################

}
// end of namespace pov_base

#endif // POVRAY_BASE_FRAMEMAILBOX_H
