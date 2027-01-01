//******************************************************************************
///
/// @file unix/disp_window.cpp
///
/// Render preview in a window, whichever window system provides it.
///
/// The scaled-down preview follows the SDL display by Christoph Hormann.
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

#include "config.h"

#include "disp_window.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <thread>

#include "xpovicon_argb.h" /* the colour POV icon in several sizes */

// this must be the last file included
#include "syspovdebug.h"


namespace pov_frontend
{
    const unsigned int *PreviewIcon(std::size_t& count)
    {
        count = sizeof(xpovicon_argb) / sizeof(xpovicon_argb[0]);
        return xpovicon_argb;
    }

    const unsigned int *PreviewIconPixels(unsigned int size)
    {
        std::size_t count;
        const unsigned int *icon = PreviewIcon(count);

        // each icon is its width, its height and that many pixels
        for (std::size_t i = 0; (i + 2 <= count) && (icon[i] != 0) && (icon[i + 1] != 0); i += 2 + std::size_t(icon[i]) * icon[i + 1])
            if ((icon[i] == size) && (icon[i + 1] == size) && (i + 2 + std::size_t(size) * size <= count))
                return icon + i + 2;
        return nullptr;
    }

    using namespace vfe;
    using namespace vfePlatform;

    const UnixOptionsProcessor::Option_Info UnixWindowDisplay::Options[] =
    {
        // section name, option name, default, has_param, command line parameter, environment variable name, help text
        UnixOptionsProcessor::Option_Info("display", "scaled", "on", false, "", "POV_DISPLAY_SCALED", "scale render view to fit screen"),
        UnixOptionsProcessor::Option_Info("display", "preview", "", true, "--preview", "POV_DISPLAY_PREVIEW", "preview window to use: x11, sdl or text (no window)"),
        UnixOptionsProcessor::Option_Info("", "", "", false, "", "", "") // has to be last
    };

    PreviewBackend *UnixWindowDisplay::sBackend = nullptr;
    bool UnixWindowDisplay::sScaled = true;
    bool UnixWindowDisplay::sScreenKnown = false;
    unsigned int UnixWindowDisplay::sScreenWidth = 0;
    unsigned int UnixWindowDisplay::sScreenHeight = 0;
    bool UnixWindowDisplay::sWindowOpen = false;
    bool UnixWindowDisplay::sWindowFailed = false;
    unsigned int UnixWindowDisplay::sWindowWidth = 0;
    unsigned int UnixWindowDisplay::sWindowHeight = 0;
    unsigned long UnixWindowDisplay::sShownSerial = 0;
    std::string UnixWindowDisplay::sTitle;
    std::atomic<unsigned long> UnixWindowDisplay::sNextSerial(1);
    std::atomic<bool> UnixWindowDisplay::sRealTime(false);
    std::mutex UnixWindowDisplay::sFrameMutex;
    std::condition_variable UnixWindowDisplay::sFrameEvent;
    bool UnixWindowDisplay::sFrameFinished = false;
    std::chrono::steady_clock::time_point UnixWindowDisplay::sFrameTaken;

    /// While the frames of a real-time render come in: the longest the window is left alone,
    /// frame or none, as its keys, its close button and the signals are served between the waits;
    /// and the shortest time from one frame taken to the next, which keeps the main thread and
    /// the window system from being busy with more frames than anyone could see (125 a second)
    /// when the render is not limited to fewer. Both in milliseconds.
    const int kRealTimeLongestWait = 15;
    const int kRealTimeShortestFrame = 8;

    int UnixWindowDisplay::PollInterval()
    {
        return Connected() ? 50 : 200;
    }

    // The mailbox's notify function. It is called on a render thread, with the mailbox locked and
    // the other render threads waiting, each time a frame has been finished, and once more when
    // the mailbox is closed. So it only wakes the main thread, which then takes the frame. The
    // lock taken here is never held while the mailbox is called.
    void UnixWindowDisplay::FrameFinished(void *)
    {
        {
            std::lock_guard<std::mutex> lock(sFrameMutex);
            sFrameFinished = true;
        }
        sFrameEvent.notify_one();
    }

    void UnixWindowDisplay::WaitForFrame()
    {
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point earliest = sFrameTaken + std::chrono::milliseconds(kRealTimeShortestFrame);

        {
            std::unique_lock<std::mutex> lock(sFrameMutex);
            sFrameEvent.wait_until(lock, start + std::chrono::milliseconds(kRealTimeLongestWait), [] { return sFrameFinished; });
            sFrameFinished = false;
        }

        // (the mailbox keeps only the newest frame, so one that is finished meanwhile is not lost
        // but shown in place of this one)
        if (std::chrono::steady_clock::now() < earliest)
            std::this_thread::sleep_until(earliest);
    }

    bool UnixWindowDisplay::Register(vfeUnixSession *session)
    {
        session->GetUnixOptions()->Register(Options);
        return true;
    }

    void UnixWindowDisplay::NoPreview(const std::string& why)
    {
        fprintf(stderr, "%s: no preview window: %s. Rendering continues without it.\n", PACKAGE, why.c_str());
    }

    bool UnixWindowDisplay::Connect(PreviewBackend *backend, bool scaled, std::string& error)
    {
        if (!backend->Connect(error))
        {
            delete backend;
            return false;
        }

        sScaled = scaled;
        sScreenKnown = backend->ScreenSize(sScreenWidth, sScreenHeight);
        sWindowOpen = false;
        sWindowFailed = false;
        sShownSerial = 0;
        sTitle.clear();
        sBackend = backend;
        return true;
    }

    void UnixWindowDisplay::Disconnect()
    {
        PreviewBackend *backend = sBackend;
        sBackend = nullptr;
        sWindowOpen = false;
        delete backend;
    }

    UnixWindowDisplay::UnixWindowDisplay(unsigned int w, unsigned int h, vfeSession *session, bool visible) :
        UnixDisplay(w, h, session, visible),
        m_Serial(sNextSerial++),
        m_PictureWidth(w),
        m_PictureHeight(h),
        m_Scaled(false),
        m_ScaleX(1.0f),
        m_ScaleY(1.0f),
        m_Shown(false),
        m_Paused(false),
        m_Dirty(false),
        m_DirtyX1(0), m_DirtyY1(0), m_DirtyX2(0), m_DirtyY2(0),
        m_SharedOpen(false)
    {
        if ((sBackend == nullptr) || (w == 0) || (h == 0))
            return;

        // A picture larger than the screen is scaled down to fit, keeping its proportions. The
        // margins leave room for a window frame and title bar of ordinary size.
        if (sScaled && sScreenKnown && (sScreenWidth > 100) && (sScreenHeight > 160))
        {
            unsigned int width = std::min(sScreenWidth - 10, w);
            unsigned int height = std::min(sScreenHeight - 80, h);
            float aspect = float(width) / float(height);
            float aspectFull = float(w) / float(h);

            if (aspect > aspectFull)
                width = (unsigned int)(aspectFull * float(height));
            else if (aspect != aspectFull)
                height = (unsigned int)(float(width) / aspectFull);

            m_PictureWidth = std::max(width, 1u);
            m_PictureHeight = std::max(height, 1u);
        }

        if ((m_PictureWidth != w) || (m_PictureHeight != h))
        {
            m_Scaled = true;
            // one factor for each direction, so that the image fills the picture both ways
            m_ScaleX = float(m_PictureWidth) / float(w);
            m_ScaleY = float(m_PictureHeight) / float(h);
        }

        try
        {
            if (m_Scaled)
                m_Count.assign(size_t(m_PictureWidth) * m_PictureHeight, 0);
            m_Picture.assign(size_t(m_PictureWidth) * m_PictureHeight * 4, 0);
        }
        catch (std::bad_alloc&)
        {
            // a picture too large to keep a copy of (scaling off, or no screen size): render without the window
            std::vector<unsigned char>().swap(m_Picture);
            std::vector<unsigned short>().swap(m_Count);
            NoPreview("not enough memory for a picture of this size");
        }
    }

    UnixWindowDisplay::~UnixWindowDisplay()
    {
        // The window is the backend's, not ours: there is nothing to close here, on whichever
        // thread the last reference to this display happens to go.
        if (m_Mailbox != nullptr)
        {
            m_Mailbox->SetNotify(nullptr, nullptr);
            sRealTime = false;
        }
    }

    void UnixWindowDisplay::Initialise()
    {
        InitialiseSharedBuffer();
        {
            std::lock_guard<std::mutex> lock(m_SharedMutex);
            m_SharedOpen = HasSharedBuffer();
        }
        if (m_VisibleOnCreation)
            Show();
    }

    bool UnixWindowDisplay::WantsFrameMailbox()
    {
        // only where there is a window to show the frames in
        return (sBackend != nullptr) && !m_Picture.empty();
    }

    void UnixWindowDisplay::AttachFrameMailbox(const std::shared_ptr<pov_base::FrameMailbox>& mailbox)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Mailbox = mailbox;
            sRealTime = (mailbox != nullptr);
        }
        // From here on the main thread is woken for each frame (see WaitForFrame()). A frame that
        // was finished before this is found when that wait next gives up, which is soon.
        if (mailbox != nullptr)
            mailbox->SetNotify(&FrameFinished, nullptr);
    }

    void UnixWindowDisplay::SharedBufferUnmapping()
    {
        // The frontend thread unmaps the +SM buffer as soon as this returns, while the main
        // thread may be about to write a frame into it: from here on it may not.
        std::lock_guard<std::mutex> lock(m_SharedMutex);
        m_SharedOpen = false;
    }

    void UnixWindowDisplay::Close()
    {
    }

    void UnixWindowDisplay::Show()
    {
        if (GetRenderWindow().get() != this)
            SetRenderWindow(m_Session->GetDisplay());
        m_Shown = true;
    }

    void UnixWindowDisplay::Hide()
    {
        m_Shown = false;
    }

    bool UnixWindowDisplay::TakeOver(UnixDisplay *display)
    {
        UnixWindowDisplay *p = dynamic_cast<UnixWindowDisplay *>(display);

        if ((p == nullptr) || (p == this))
            return false;
        if ((GetWidth() != p->GetWidth()) || (GetHeight() != p->GetHeight()))
            return false;
        if ((m_PictureWidth != p->m_PictureWidth) || (m_PictureHeight != p->m_PictureHeight))
            return false;

        // Start from the previous frame's picture, so that the window keeps showing it until
        // this frame draws over it. The main thread may be showing that picture right now.
        std::lock_guard<std::mutex> theirs(p->m_Mutex);
        std::lock_guard<std::mutex> ours(m_Mutex);
        if (m_Picture.size() == p->m_Picture.size())
            m_Picture = p->m_Picture;
        return true;
    }

    inline unsigned int UnixWindowDisplay::ToPictureX(unsigned int x) const
    {
        return m_Scaled ? std::min((unsigned int)(x * m_ScaleX), m_PictureWidth - 1) : x;
    }

    inline unsigned int UnixWindowDisplay::ToPictureY(unsigned int y) const
    {
        return m_Scaled ? std::min((unsigned int)(y * m_ScaleY), m_PictureHeight - 1) : y;
    }

    inline void UnixWindowDisplay::Put(unsigned int x, unsigned int y, const RGBA8& colour)
    {
        if (m_Scaled)
        {
            // several image pixels land on one picture pixel: keep their average
            size_t ofs = size_t(ToPictureY(y)) * m_PictureWidth + ToPictureX(x);
            unsigned char *p = &m_Picture[ofs * 4];
            unsigned int n = m_Count[ofs];

            p[0] = (unsigned char)((p[0] * n + colour.red)   / (n + 1));
            p[1] = (unsigned char)((p[1] * n + colour.green) / (n + 1));
            p[2] = (unsigned char)((p[2] * n + colour.blue)  / (n + 1));
            p[3] = (unsigned char)((p[3] * n + colour.alpha) / (n + 1));
            if (n < 65535)
                m_Count[ofs] = (unsigned short)(n + 1);
        }
        else
        {
            unsigned char *p = &m_Picture[(size_t(y) * m_PictureWidth + x) * 4];

            p[0] = colour.red;
            p[1] = colour.green;
            p[2] = colour.blue;
            p[3] = colour.alpha;
        }
    }

    inline void UnixWindowDisplay::Touch(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2)
    {
        x1 = ToPictureX(x1);
        y1 = ToPictureY(y1);
        x2 = ToPictureX(x2);
        y2 = ToPictureY(y2);

        if (m_Dirty)
        {
            m_DirtyX1 = std::min(m_DirtyX1, x1);
            m_DirtyY1 = std::min(m_DirtyY1, y1);
            m_DirtyX2 = std::max(m_DirtyX2, x2);
            m_DirtyY2 = std::max(m_DirtyY2, y2);
        }
        else
        {
            m_DirtyX1 = x1;
            m_DirtyY1 = y1;
            m_DirtyX2 = x2;
            m_DirtyY2 = y2;
            m_Dirty = true;
        }
    }

    void UnixWindowDisplay::DrawPixel(unsigned int x, unsigned int y, const RGBA8& colour)
    {
        SharedBufferDrawPixel(x, y, colour);
        if (m_Picture.empty() || (x >= GetWidth()) || (y >= GetHeight()))
            return;

        std::lock_guard<std::mutex> lock(m_Mutex);
        Put(x, y, colour);
        Touch(x, y, x, y);
    }

    void UnixWindowDisplay::DrawRectangleFrame(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour)
    {
        if (m_Picture.empty() || (x1 >= GetWidth()) || (y1 >= GetHeight()) || (x2 < x1) || (y2 < y1))
            return;

        x2 = std::min(x2, GetWidth() - 1);
        y2 = std::min(y2, GetHeight() - 1);

        std::lock_guard<std::mutex> lock(m_Mutex);
        for (unsigned int x = x1; x <= x2; x++)
        {
            Put(x, y1, colour);
            Put(x, y2, colour);
        }
        for (unsigned int y = y1; y <= y2; y++)
        {
            Put(x1, y, colour);
            Put(x2, y, colour);
        }
        Touch(x1, y1, x2, y2);
    }

    void UnixWindowDisplay::DrawFilledRectangle(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour)
    {
        SharedBufferDrawFilledRectangle(x1, y1, x2, y2, colour);
        if (m_Picture.empty() || (x1 >= GetWidth()) || (y1 >= GetHeight()) || (x2 < x1) || (y2 < y1))
            return;

        x2 = std::min(x2, GetWidth() - 1);
        y2 = std::min(y2, GetHeight() - 1);

        std::lock_guard<std::mutex> lock(m_Mutex);
        unsigned int px1 = ToPictureX(x1), py1 = ToPictureY(y1), px2 = ToPictureX(x2), py2 = ToPictureY(y2);

        // one colour for the whole rectangle: fill the picture directly, and let whatever is
        // drawn there next replace it rather than be averaged with it
        for (unsigned int py = py1; py <= py2; py++)
        {
            size_t ofs = size_t(py) * m_PictureWidth + px1;
            unsigned char *p = &m_Picture[ofs * 4];

            for (unsigned int px = px1; px <= px2; px++, p += 4)
            {
                p[0] = colour.red;
                p[1] = colour.green;
                p[2] = colour.blue;
                p[3] = colour.alpha;
            }
            if (m_Scaled)
                std::fill(m_Count.begin() + ofs, m_Count.begin() + ofs + (px2 - px1 + 1), 0);
        }
        Touch(x1, y1, x2, y2);
    }

    void UnixWindowDisplay::DrawPixelBlock(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8 *colour)
    {
        SharedBufferDrawPixelBlock(x1, y1, x2, y2, colour);
        if (m_Picture.empty() || (x1 >= GetWidth()) || (y1 >= GetHeight()) || (x2 < x1) || (y2 < y1))
            return;

        // the block is as wide as the caller says, also where it reaches beyond the image
        unsigned int stride = x2 - x1 + 1;
        unsigned int cx2 = std::min(x2, GetWidth() - 1);
        unsigned int cy2 = std::min(y2, GetHeight() - 1);

        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Scaled)
        {
            // a block drawn again replaces what it drew before
            unsigned int px1 = ToPictureX(x1), py1 = ToPictureY(y1), px2 = ToPictureX(cx2), py2 = ToPictureY(cy2);

            for (unsigned int py = py1; py <= py2; py++)
                std::fill(m_Count.begin() + size_t(py) * m_PictureWidth + px1, m_Count.begin() + size_t(py) * m_PictureWidth + px2 + 1, 0);
        }
        for (unsigned int y = y1; y <= cy2; y++)
        {
            const RGBA8 *row = colour + size_t(y - y1) * stride;

            for (unsigned int x = x1; x <= cx2; x++)
                Put(x, y, row[x - x1]);
        }
        Touch(x1, y1, cx2, cy2);
    }

    void UnixWindowDisplay::Clear()
    {
        SharedBufferClear();
        if (m_Picture.empty())
            return;

        std::lock_guard<std::mutex> lock(m_Mutex);
        std::fill(m_Picture.begin(), m_Picture.end(), 0);
        std::fill(m_Count.begin(), m_Count.end(), 0);
        Touch(0, 0, GetWidth() - 1, GetHeight() - 1);
    }

    bool UnixWindowDisplay::HasWindow()
    {
        return (sBackend != nullptr) && !sWindowFailed && !m_Picture.empty();
    }

    bool UnixWindowDisplay::RealTime()
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Mailbox != nullptr;
    }

    bool UnixWindowDisplay::TakeFrame()
    {
        std::shared_ptr<pov_base::FrameMailbox> mailbox;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            mailbox = m_Mailbox;
        }
        if (mailbox == nullptr)
            return false;

        // Once the mailbox is closed no frame follows, but the last one may not have been taken
        // yet: take once more, then let the mailbox go.
        bool closed = mailbox->IsClosed();
        const pov_base::RGBAFloat *frame = mailbox->TakeFrame();
        bool taken = false;

        if ((frame != nullptr) && (mailbox->GetWidth() == GetWidth()) && (mailbox->GetHeight() == GetHeight()))
        {
            size_t size = size_t(GetWidth()) * GetHeight() * 4;

            if (m_Frame.size() != size)
            {
                try
                {
                    m_Frame.assign(size, 0);
                }
                catch (std::bad_alloc&)
                {
                    std::vector<unsigned char>().swap(m_Frame);
                }
            }
            if (!m_Frame.empty())
            {
                // the pixels the draw calls would have brought: the same gamma and dithering
                mailbox->EncodeRGBA8(frame, m_Frame.data());
                {
                    std::lock_guard<std::mutex> lock(m_SharedMutex);
                    if (m_SharedOpen)
                        SharedBufferDrawPixelBlock(0, 0, GetWidth() - 1, GetHeight() - 1, reinterpret_cast<const RGBA8 *>(m_Frame.data()));
                }
                std::lock_guard<std::mutex> lock(m_Mutex);
                PutFrame();
                taken = true;
            }
        }

        if (closed)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_Mailbox == mailbox)
            {
                m_Mailbox.reset();
                sRealTime = false;
            }
        }
        return taken;
    }

    void UnixWindowDisplay::PutFrame()
    {
        if (m_Picture.empty())
            return;

        const unsigned int w = GetWidth(), h = GetHeight();
        const unsigned char *s = m_Frame.data();

        if (!m_Scaled)
        {
            // the picture is at image size, in the same layout
            std::memcpy(m_Picture.data(), s, m_Picture.size());
        }
        else
        {
            // Each picture pixel gets the average of the image pixels that land on it, as Put()
            // gives it pixel by pixel; the counts are kept for any draw call that follows.
            const size_t n = size_t(m_PictureWidth) * m_PictureHeight;

            try
            {
                m_Sum.assign(n * 5, 0);
            }
            catch (std::bad_alloc&)
            {
                std::vector<unsigned int>().swap(m_Sum);
                return;
            }

            std::vector<unsigned int> column(w);

            for (unsigned int x = 0; x < w; x++)
                column[x] = ToPictureX(x);
            for (unsigned int y = 0; y < h; y++)
            {
                unsigned int *row = &m_Sum[size_t(ToPictureY(y)) * m_PictureWidth * 5];

                for (unsigned int x = 0; x < w; x++, s += 4)
                {
                    unsigned int *t = row + size_t(column[x]) * 5;

                    t[0] += s[0];
                    t[1] += s[1];
                    t[2] += s[2];
                    t[3] += s[3];
                    t[4]++;
                }
            }

            unsigned char *p = m_Picture.data();
            const unsigned int *t = m_Sum.data();

            for (size_t i = 0; i < n; i++, p += 4, t += 5)
            {
                unsigned int count = t[4];

                if (count == 0)
                    continue;
                p[0] = (unsigned char)((t[0] + count / 2) / count);
                p[1] = (unsigned char)((t[1] + count / 2) / count);
                p[2] = (unsigned char)((t[2] + count / 2) / count);
                p[3] = (unsigned char)((t[3] + count / 2) / count);
                m_Count[i] = (unsigned short)std::min(count, 65535u);
            }
        }
        Touch(0, 0, w - 1, h - 1);
    }

    bool UnixWindowDisplay::EnsureWindow()
    {
        if (!HasWindow() || !m_Shown)
            return false;

        if (!sBackend->Alive())
        {
            // The X server has gone, or the window was destroyed from outside. No key will come
            // from it any more, so nothing may wait for one: from here on there is no window.
            sWindowFailed = true;
            sWindowOpen = false;
            return false;
        }

        if (!sWindowOpen || (sWindowWidth != m_PictureWidth) || (sWindowHeight != m_PictureHeight))
        {
            std::string error;

            if (!sBackend->OpenWindow(m_PictureWidth, m_PictureHeight, error))
            {
                NoPreview(error);
                sWindowFailed = true;
                sWindowOpen = false;
                return false;
            }
            sWindowOpen = true;
            sWindowWidth = m_PictureWidth;
            sWindowHeight = m_PictureHeight;
            sShownSerial = 0;
            sTitle.clear();
        }
        return true;
    }

    void UnixWindowDisplay::SetTitle(bool paused)
    {
        char scale[40] = "";

        if (m_Scaled)
            snprintf(scale, sizeof(scale), " (scaled at %.0f%%)", std::max(m_ScaleX, m_ScaleY) * 100); // (the longer side is rounded less)

        std::string title = std::string(PACKAGE_NAME " " VERSION_BASE " ") + sBackend->Name() + " display" + scale + (paused ? " [paused]" : "");

        m_Paused = paused;
        if (title != sTitle)
        {
            sBackend->SetTitle(title);
            sTitle = title;
        }
    }

    void UnixWindowDisplay::Present(bool all)
    {
        unsigned int x1 = 0, y1 = 0, x2 = m_PictureWidth - 1, y2 = m_PictureHeight - 1;

        // a window that has been showing another display needs the whole of this one
        if (sShownSerial != m_Serial)
            all = true;

        {
            // Only the copy into the window's own picture is done with the lock held: showing it
            // can take as long as the window system likes, and must not hold up the render.
            std::lock_guard<std::mutex> lock(m_Mutex);

            if (!all)
            {
                if (!m_Dirty)
                    return;
                x1 = m_DirtyX1;
                y1 = m_DirtyY1;
                x2 = m_DirtyX2;
                y2 = m_DirtyY2;
            }
            m_Dirty = false;
            sBackend->Store(m_Picture.data(), m_PictureWidth, x1, y1, x2 - x1 + 1, y2 - y1 + 1);
        }

        sShownSerial = m_Serial;
        sBackend->Show(x1, y1, x2 - x1 + 1, y2 - y1 + 1);
    }

    void UnixWindowDisplay::UpdateScreen(bool Force)
    {
        // A frame counts as taken at the time before the work on it. Turning its values into the
        // window's pixels takes far longer than showing them, and the shortest time from one frame
        // to the next (see WaitForFrame()) is to include that work, not to follow it as a pause.
        std::chrono::steady_clock::time_point before = std::chrono::steady_clock::now();
        // a frame is taken also when the window has gone, for the +SM buffer
        bool frame = TakeFrame();

        if (frame)
            sFrameTaken = before;
        if (!EnsureWindow())
            return;
        SetTitle(m_Paused);
        Present(false);
        // Send the next frame only once the window system has dealt with this one. Over a
        // network the frames would otherwise pile up in the connection, and the keys with them.
        if (frame)
            sBackend->Sync();
    }

    bool UnixWindowDisplay::HandleEvents()
    {
        if (!EnsureWindow())
        {
            // A real-time render goes on until it is stopped, and it is stopped from the window.
            // Once the window has gone, stop the render, rather than leave it running unseen.
            if (sWindowFailed && RealTime())
            {
                fprintf(stderr, "%s: the preview window is gone; stopping the real-time render.\n", PACKAGE);
                return true;
            }
            return false;
        }

        for (;;)
        {
            switch (sBackend->NextEvent())
            {
                case PreviewBackend::kNoEvent:
                    return false;

                case PreviewBackend::kQuit:
                    return true;

                case PreviewBackend::kPauseKey:
                    if (!m_Session->IsPausable())
                        break;
                    if (m_Session->Paused())
                        m_Session->Resume();
                    else
                        m_Session->Pause();
                    // Either call can give up waiting for its answer although the request went
                    // through, so the title follows the state the session reports, not the result.
                    SetTitle(m_Session->Paused());
                    break;

                default:
                    break;
            }
        }
    }

    void UnixWindowDisplay::PauseWhenDoneNotifyStart()
    {
        if (!EnsureWindow())
            return;
        Present(false);
        fprintf(stderr, "Press p, q, enter or click the display to continue...");
        SetTitle(true);
    }

    void UnixWindowDisplay::PauseWhenDoneNotifyEnd()
    {
        if (!EnsureWindow())
            return;
        SetTitle(false);
        fprintf(stderr, "\n\n");
    }

    bool UnixWindowDisplay::PauseWhenDoneResumeIsRequested()
    {
        if (!EnsureWindow())
            return true;

        for (;;)
        {
            switch (sBackend->NextEvent())
            {
                case PreviewBackend::kNoEvent:
                    return false;

                case PreviewBackend::kQuit:
                case PreviewBackend::kPauseKey:
                case PreviewBackend::kContinue:
                    return true;

                default:
                    break;
            }
        }
    }
}
// end of namespace pov_frontend
