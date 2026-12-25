//******************************************************************************
///
/// @file unix/disp_window.h
///
/// Render preview in a window, whichever window system provides it.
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

#ifndef POVRAY_UNIX_DISP_WINDOW_H
#define POVRAY_UNIX_DISP_WINDOW_H

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "vfe.h"
#include "unixoptions.h"
#include "disp.h"

namespace pov_frontend
{
    using namespace vfe;
    using namespace vfePlatform;

    /// The window system behind the preview window (X11, SDL).
    ///
    /// There is one per process. It is made by the main thread and every method is called on
    /// the main thread only, so an implementation needs no locking and may use a library
    /// that is not thread-safe.
    class PreviewBackend
    {
        public:
            enum Event
            {
                kNoEvent,   ///< nothing is waiting
                kQuit,      ///< the `q` key, or the window was closed
                kPauseKey,  ///< the `p` key
                kContinue,  ///< Return, Enter or a mouse click
                kRedraw     ///< a part of the window was uncovered; Show() has been done
            };

            virtual ~PreviewBackend() {}

            /// Name used in messages and in the window title.
            virtual const char *Name() const = 0;

            /// Connects to the window system.
            /// @return false, with the reason in `error`, if there is none to connect to.
            virtual bool Connect(std::string& error) = 0;

            /// Whether the window system is still there. It is not once the connection to it has
            /// broken or the window has been destroyed from outside: no event will come after that.
            virtual bool Alive() = 0;

            /// Size of the screen in pixels.
            /// @return false if it cannot be told.
            virtual bool ScreenSize(unsigned int& width, unsigned int& height) = 0;

            /// Opens the window with the given picture size, or changes the size of the open one.
            /// @return false, with the reason in `error`, if there is no window afterwards.
            virtual bool OpenWindow(unsigned int width, unsigned int height, std::string& error) = 0;

            /// Takes a rectangle of a picture into the window's own copy, without showing it.
            /// @param rgba   the whole picture: 4 bytes per pixel (red, green, blue, alpha), rows from the top
            /// @param width  width of the picture, which is that of the window
            virtual void Store(const unsigned char *rgba, unsigned int width, unsigned int x, unsigned int y, unsigned int w, unsigned int h) = 0;

            /// Shows a rectangle of the window's own copy on the screen.
            virtual void Show(unsigned int x, unsigned int y, unsigned int w, unsigned int h) = 0;

            /// Takes the next waiting event, without waiting for one.
            virtual Event NextEvent() = 0;

            virtual void SetTitle(const std::string& title) = 0;
    };

    /// Render preview in a window.
    ///
    /// The render side (the vfe frontend thread) only ever writes to a picture in memory, kept
    /// at the size of the window. The main thread alone opens the window, shows the changed
    /// part of the picture, and reads the keys, through the one PreviewBackend of the process.
    /// The window belongs to that backend and not to a display, so it stays open while an
    /// animation makes a new display for every frame.
    ///
    /// Still to come, and allowed for here: frames of a real-time render taken from a frame
    /// mailbox on the main thread (they would enter through PutPicture()), and pixels wider
    /// than 8 bits.
    class UnixWindowDisplay final : public UnixDisplay
    {
        public:
            static const UnixOptionsProcessor::Option_Info Options[];
            static bool Register(vfeUnixSession *session);

            /// Takes over `backend` and connects it. To be called once, on the main thread, before
            /// the render starts. If there is no window system to connect to, deletes the backend
            /// and returns false with the reason in `error`; the caller may try another backend,
            /// and says so with NoPreview() when none is left.
            /// @param scaled  whether a picture larger than the screen is scaled down to fit
            static bool Connect(PreviewBackend *backend, bool scaled, std::string& error);

            /// Says in one line why there is no preview window, and that the render goes on.
            static void NoPreview(const std::string& why);

            /// Closes the window and the connection. To be called on the main thread.
            static void Disconnect();

            static bool Connected() { return sBackend != nullptr; }

            UnixWindowDisplay(unsigned int w, unsigned int h, vfeSession *session, bool visible);
            virtual ~UnixWindowDisplay() override;

            // called on the vfe frontend thread
            virtual void Initialise() override;
            virtual void Close() override;
            virtual void Show() override;
            virtual void Hide() override;
            virtual bool TakeOver(UnixDisplay *display) override;
            virtual void DrawPixel(unsigned int x, unsigned int y, const RGBA8& colour) override;
            virtual void DrawRectangleFrame(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour) override;
            virtual void DrawFilledRectangle(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour) override;
            virtual void DrawPixelBlock(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8 *colour) override;
            virtual void Clear() override;

            // called on the main thread
            virtual bool HasWindow() override;
            virtual bool HandleEvents() override;
            virtual void UpdateScreen(bool Force = false) override;
            virtual void PauseWhenDoneNotifyStart() override;
            virtual bool PauseWhenDoneResumeIsRequested() override;
            virtual void PauseWhenDoneNotifyEnd() override;

        private:
            /// Stores one pixel of the image in the picture. Call with `m_Mutex` held.
            void Put(unsigned int x, unsigned int y, const RGBA8& colour);
            /// Adds a rectangle of the image to the part of the picture still to be shown. Call with `m_Mutex` held.
            void Touch(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2);
            /// Image coordinate to picture coordinate.
            unsigned int ToPictureX(unsigned int x) const;
            unsigned int ToPictureY(unsigned int y) const;

            /// Makes sure the window is open and has this display's size. Main thread.
            bool EnsureWindow();
            /// Shows the changed part of the picture, or all of it. Main thread.
            void Present(bool all);
            void SetTitle(bool paused);

            static PreviewBackend *sBackend;        ///< set before the render starts, then only read
            static bool sScaled;                    ///< likewise
            static bool sScreenKnown;               ///< likewise
            static unsigned int sScreenWidth;       ///< likewise
            static unsigned int sScreenHeight;      ///< likewise
            static bool sWindowOpen;                ///< main thread only
            static bool sWindowFailed;              ///< main thread only
            static unsigned int sWindowWidth;       ///< main thread only
            static unsigned int sWindowHeight;      ///< main thread only
            static unsigned long sShownSerial;      ///< main thread only: the display last shown in the window
            static std::string sTitle;              ///< main thread only
            static std::atomic<unsigned long> sNextSerial;

            const unsigned long m_Serial;
            unsigned int m_PictureWidth;            ///< size of the picture and of the window
            unsigned int m_PictureHeight;
            bool m_Scaled;
            float m_Scale;
            std::atomic<bool> m_Shown;
            bool m_Paused;                          ///< main thread only

            std::mutex m_Mutex;                     ///< guards the members below
            std::vector<unsigned char> m_Picture;   ///< 4 bytes per pixel, rows from the top
            std::vector<unsigned short> m_Count;    ///< scaled picture only: image pixels averaged into each picture pixel
            bool m_Dirty;
            unsigned int m_DirtyX1, m_DirtyY1, m_DirtyX2, m_DirtyY2;  ///< inclusive, in picture coordinates
    };
}
// end of namespace pov_frontend

#endif // POVRAY_UNIX_DISP_WINDOW_H
