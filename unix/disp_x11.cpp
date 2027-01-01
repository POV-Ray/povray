//******************************************************************************
///
/// @file unix/disp_x11.cpp
///
/// Render preview window on the X Window System, by way of Xlib alone.
///
/// The window set-up (size, class and window manager hints, the icon) follows
/// the X11 display that Jerome Grimbert wrote for his hgpovray38, as carried
/// and maintained in William F. Pokorny's povr. Everything is done on one
/// thread here, and the picture comes from UnixWindowDisplay.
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

#ifdef HAVE_LIBX11

#include "disp_x11.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

// Xlib comes last of the headers that declare anything: it defines common words as macros.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>

#include "xpovicon.xbm" /* the black & white POV icon */
#include "xpovmask.xbm" /* the transparency mask of the icon */

// this must be the last file included
#include "syspovdebug.h"


namespace pov_frontend
{
    namespace
    {
        /// How long to wait for the X server to answer the first connection, and after how long
        /// to say that we are waiting. Starting an X server on demand (XQuartz) can take a while.
        const int kConnectSeconds = 20;
        const int kConnectQuietSeconds = 2;

        /// Set when the connection to the X server breaks. Xlib reports that through a handler
        /// that gets no context, and there is one connection per process.
        bool gConnectionLost = false;

        int OnXIOError(::Display *)
        {
            if (!gConnectionLost)
#ifdef HAVE_XSETIOERROREXITHANDLER
                fprintf(stderr, "\n%s: the connection to the X server is lost, and the preview window with it.%s\n", PACKAGE,
                        UnixWindowDisplay::RealTimeRender() ? "" : " Rendering continues.");
#else
                // this Xlib (before 1.7.0) ends the program once we return, and offers no way round it
                fprintf(stderr, "\n%s: the connection to the X server is lost; the X library in use ends the program now.\n", PACKAGE);
#endif
            gConnectionLost = true;
            return 0;
        }

#ifdef HAVE_XSETIOERROREXITHANDLER
        void OnXIOErrorExit(::Display *, void *)
        {
            // Returning from here is what keeps Xlib from ending the program: a render is
            // worth more than its preview.
        }
#endif

        int OnXError(::Display *display, XErrorEvent *event)
        {
            static int said = 0;
            char text[128] = "";

            // an error that comes with every picture shown would otherwise fill the terminal
            if (++said > 3)
                return 0;
            XGetErrorText(display, event->error_code, text, sizeof(text));
            fprintf(stderr, "\n%s: X error in the preview window (%s, request %d); carrying on.\n", PACKAGE, text, int(event->request_code));
            return 0;
        }

        /// What the helper thread of OpenDisplay() and its caller share.
        struct Opening
        {
            std::mutex mutex;
            std::condition_variable done;
            bool finished;
            ::Display *display;

            Opening() : finished(false), display(nullptr) {}
        };

        /// Opens the display named by the DISPLAY variable, but gives up waiting after a while.
        ///
        /// XOpenDisplay() has no time limit of its own, and a display on a host that drops the
        /// packets (a firewall, a wrong address) can take minutes to fail, or never do. The
        /// call is therefore made on a helper thread. If the time runs out that thread is left
        /// behind, still waiting; it holds nothing the rest of the program uses.
        ::Display *OpenDisplay(const char *name, bool& timedOut)
        {
            std::shared_ptr<Opening> state(new Opening);

            std::thread([state]()
            {
                ::Display *display = XOpenDisplay(nullptr);
                std::lock_guard<std::mutex> lock(state->mutex);
                state->display = display;
                state->finished = true;
                state->done.notify_one();
            }).detach();

            std::unique_lock<std::mutex> lock(state->mutex);
            if (!state->done.wait_for(lock, std::chrono::seconds(kConnectQuietSeconds), [&state]() { return state->finished; }))
            {
                fprintf(stderr, "%s: waiting for the X server \"%s\" (for the preview window) ...\n", PACKAGE, name);
                state->done.wait_for(lock, std::chrono::seconds(kConnectSeconds - kConnectQuietSeconds), [&state]() { return state->finished; });
            }
            timedOut = !state->finished;
            return timedOut ? nullptr : state->display;
        }

        /// Position of the lowest set bit of a colour mask, and the number of bits set.
        void MaskLayout(unsigned long mask, int& shift, int& bits)
        {
            shift = 0;
            bits = 0;
            if (mask == 0)
                return;
            while ((mask & 1) == 0)
            {
                mask >>= 1;
                shift++;
            }
            while ((mask & 1) != 0)
            {
                mask >>= 1;
                bits++;
            }
        }

        /// One 8-bit colour component as a field of `bits` bits.
        inline unsigned long Component(unsigned int value, int bits)
        {
            if (bits == 8)
                return value;
            if (bits > 8)
                return ((unsigned long) value << (bits - 8)) | (value >> (16 - bits > 0 ? 16 - bits : 0));
            return value >> (8 - bits);
        }
    }

    struct X11PreviewBackend::Data
    {
        ::Display *display;
        int screen;
        Window window;
        GC gc;
        XImage *image;
        Pixmap icon, iconMask;
        Atom wmProtocols, wmDeleteWindow, netWmName, utf8String;
        int redShift, redBits, greenShift, greenBits, blueShift, blueBits;
        bool direct32;  ///< 32 bits per pixel in our own byte order with 8 bits per colour: pixels are written directly
        unsigned long opaque;  ///< bits to set in every pixel besides the colours: the alpha of a 32-bit visual
        bool windowGone;  ///< the window was destroyed from outside

        Data() :
            display(nullptr), screen(0), window(0), gc(nullptr), image(nullptr), icon(0), iconMask(0),
            wmProtocols(0), wmDeleteWindow(0), netWmName(0), utf8String(0),
            redShift(0), redBits(0), greenShift(0), greenBits(0), blueShift(0), blueBits(0), direct32(false),
            opaque(0), windowGone(false)
        {}

        bool Usable() const { return (display != nullptr) && !gConnectionLost; }
    };

    X11PreviewBackend::X11PreviewBackend() :
        m(new Data)
    {
    }

    X11PreviewBackend::~X11PreviewBackend()
    {
        if (m->Usable())
        {
            CloseWindow();
            XCloseDisplay(m->display);
        }
        delete m;
    }

    bool X11PreviewBackend::Connect(std::string& error)
    {
        const char *name = std::getenv("DISPLAY");
        bool timedOut = false;

        if ((name == nullptr) || (*name == 0))
        {
            error = "the DISPLAY variable is not set";
            return false;
        }

        m->display = OpenDisplay(name, timedOut);
        if (m->display == nullptr)
        {
            if (timedOut)
                error = std::string("the X server \"") + name + "\" did not answer within " + std::to_string(kConnectSeconds) + " seconds";
            else
                error = std::string("cannot connect to the X server \"") + name + "\"";
            return false;
        }

        XSetErrorHandler(OnXError);
        XSetIOErrorHandler(OnXIOError);
#ifdef HAVE_XSETIOERROREXITHANDLER
        XSetIOErrorExitHandler(m->display, OnXIOErrorExit, nullptr);
#endif

        m->screen = DefaultScreen(m->display);
        m->wmProtocols = XInternAtom(m->display, "WM_PROTOCOLS", False);
        m->wmDeleteWindow = XInternAtom(m->display, "WM_DELETE_WINDOW", False);
        m->netWmName = XInternAtom(m->display, "_NET_WM_NAME", False);
        m->utf8String = XInternAtom(m->display, "UTF8_STRING", False);
        return true;
    }

    bool X11PreviewBackend::Alive()
    {
        return m->Usable() && !m->windowGone;
    }

    bool X11PreviewBackend::ScreenSize(unsigned int& width, unsigned int& height)
    {
        if (!m->Usable())
            return false;
        width = DisplayWidth(m->display, m->screen);
        height = DisplayHeight(m->display, m->screen);
        return (width > 0) && (height > 0);
    }

    void X11PreviewBackend::CloseWindow()
    {
        if (m->image != nullptr)
        {
            XDestroyImage(m->image);  // frees the pixels with it
            m->image = nullptr;
        }
        if (m->window != 0)
        {
            XFreeGC(m->display, m->gc);
            XDestroyWindow(m->display, m->window);
            m->window = 0;
        }
        if (m->icon != 0)
        {
            XFreePixmap(m->display, m->icon);
            XFreePixmap(m->display, m->iconMask);
            m->icon = 0;
        }
    }

    bool X11PreviewBackend::OpenWindow(unsigned int width, unsigned int height, std::string& error)
    {
        if (!m->Usable())
        {
            error = "the connection to the X server is lost";
            return false;
        }

        CloseWindow();

        Visual *visual = DefaultVisual(m->display, m->screen);
        int depth = DefaultDepth(m->display, m->screen);

        // Colours are composed from the three masks of the visual. That covers every screen of
        // 15 bits and more in use today; a screen with a colour table would need a palette.
        if ((visual->c_class != TrueColor) && (visual->c_class != DirectColor))
        {
            error = "the X screen is not a true-colour screen";
            return false;
        }
        MaskLayout(visual->red_mask, m->redShift, m->redBits);
        MaskLayout(visual->green_mask, m->greenShift, m->greenBits);
        MaskLayout(visual->blue_mask, m->blueShift, m->blueBits);
        // On a 32-bit visual the bits beside the colours are alpha, which a compositing window
        // manager honours: leave them clear and the window is see-through.
        m->opaque = (depth == 32) ? (0xFFFFFFFFul & ~(visual->red_mask | visual->green_mask | visual->blue_mask)) : 0;

        // The picture is kept on our side and sent again whenever a part of the window is
        // uncovered, so the window needs no backing store from the server.
        XSetWindowAttributes attributes;

        attributes.background_pixel = BlackPixel(m->display, m->screen);
        attributes.border_pixel = BlackPixel(m->display, m->screen);
        attributes.bit_gravity = NorthWestGravity;
        attributes.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | StructureNotifyMask;
        m->window = XCreateWindow(m->display, RootWindow(m->display, m->screen), 0, 0, width, height, 0,
                                  depth, InputOutput, visual,
                                  CWBackPixel | CWBorderPixel | CWBitGravity | CWEventMask, &attributes);
        if (m->window == 0)
        {
            error = "cannot create a window on the X server";
            return false;
        }

        // the window is as large as the picture, no more and no less
        XSizeHints sizeHints;

        sizeHints.flags = PSize | PMinSize | PMaxSize | PBaseSize;
        sizeHints.width = sizeHints.base_width = sizeHints.min_width = sizeHints.max_width = width;
        sizeHints.height = sizeHints.base_height = sizeHints.min_height = sizeHints.max_height = height;
        XSetWMNormalHints(m->display, m->window, &sizeHints);

        // the name of the application to the window manager, for its defaults and its task list
        static char resName[] = "povray", resClass[] = "Povray";
        XClassHint classHint;

        classHint.res_name = resName;
        classHint.res_class = resClass;
        XSetClassHint(m->display, m->window, &classHint);

        m->icon = XCreateBitmapFromData(m->display, m->window, reinterpret_cast<const char *>(xpovicon_bits), xpovicon_width, xpovicon_height);
        m->iconMask = XCreateBitmapFromData(m->display, m->window, reinterpret_cast<const char *>(xpovmask_bits), xpovmask_width, xpovmask_height);

        XWMHints wmHints;

        wmHints.flags = InputHint | StateHint | IconPixmapHint | IconMaskHint;
        wmHints.input = True;
        wmHints.initial_state = NormalState;
        wmHints.icon_pixmap = m->icon;
        wmHints.icon_mask = m->iconMask;
        XSetWMHints(m->display, m->window, &wmHints);
        XSetIconName(m->display, m->window, PACKAGE_NAME);

        // The icon in colour and in several sizes, for the desktops that take a window's icon
        // from this property (most do, for their task lists and window switchers). Xlib wants
        // the 32-bit values of a property as longs, whatever the size of a long.
        std::size_t iconCount;
        const unsigned int *iconValues = PreviewIcon(iconCount);
        std::vector<unsigned long> iconLongs(iconValues, iconValues + iconCount);

        XChangeProperty(m->display, m->window, XInternAtom(m->display, "_NET_WM_ICON", False), XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char *>(iconLongs.data()), int(iconLongs.size()));

        // ask to be told when the user closes the window, rather than have the connection cut
        XSetWMProtocols(m->display, m->window, &m->wmDeleteWindow, 1);

        m->gc = XCreateGC(m->display, m->window, 0, nullptr);

        // rows padded to 32 bits, whatever the server prefers for bitmaps: Store() relies on it
        m->image = XCreateImage(m->display, visual, depth, ZPixmap, 0, nullptr, width, height, 32, 0);
        if (m->image != nullptr)
            m->image->data = static_cast<char *>(std::calloc(size_t(m->image->bytes_per_line), height));
        if ((m->image == nullptr) || (m->image->data == nullptr))
        {
            CloseWindow();
            error = "not enough memory for the picture of the preview window";
            return false;
        }

        const int one = 1;
        bool hostIsLSBFirst = (*reinterpret_cast<const char *>(&one) == 1);

        m->direct32 = (m->image->bits_per_pixel == 32) && (m->redBits == 8) && (m->greenBits == 8) && (m->blueBits == 8) &&
                      ((m->image->byte_order == LSBFirst) == hostIsLSBFirst);

        XMapWindow(m->display, m->window);
        XFlush(m->display);
        if (gConnectionLost)
        {
            error = "the connection to the X server is lost";
            return false;
        }
        return true;
    }

    void X11PreviewBackend::Store(const unsigned char *rgba, unsigned int width, unsigned int x, unsigned int y, unsigned int w, unsigned int h)
    {
        if (m->image == nullptr)
            return;

        unsigned int x2 = std::min(x + w, (unsigned int) m->image->width);
        unsigned int y2 = std::min(y + h, (unsigned int) m->image->height);

        for (unsigned int row = y; row < y2; row++)
        {
            const unsigned char *s = rgba + (size_t(row) * width + x) * 4;

            if (m->direct32)
            {
                // every row of a 32-bit image starts on a 4-byte boundary
                uint32_t *p = reinterpret_cast<uint32_t *>(m->image->data + size_t(row) * m->image->bytes_per_line) + x;

                for (unsigned int col = x; col < x2; col++, s += 4)
                    *p++ = (uint32_t(s[0]) << m->redShift) | (uint32_t(s[1]) << m->greenShift) | (uint32_t(s[2]) << m->blueShift) | uint32_t(m->opaque);
            }
            else
            {
                for (unsigned int col = x; col < x2; col++, s += 4)
                    XPutPixel(m->image, col, row,
                              (Component(s[0], m->redBits) << m->redShift) |
                              (Component(s[1], m->greenBits) << m->greenShift) |
                              (Component(s[2], m->blueBits) << m->blueShift) | m->opaque);
            }
        }
    }

    void X11PreviewBackend::Show(unsigned int x, unsigned int y, unsigned int w, unsigned int h)
    {
        if (!m->Usable() || (m->image == nullptr) || (m->window == 0))
            return;
        if ((x >= (unsigned int) m->image->width) || (y >= (unsigned int) m->image->height))
            return;

        w = std::min(w, (unsigned int) m->image->width - x);
        h = std::min(h, (unsigned int) m->image->height - y);
        XPutImage(m->display, m->window, m->gc, m->image, x, y, x, y, w, h);
        XFlush(m->display);
    }

    void X11PreviewBackend::Sync()
    {
        // one round trip: the server has taken the picture before the next one is sent
        if (m->Usable())
            XSync(m->display, False);
    }

    PreviewBackend::Event X11PreviewBackend::NextEvent()
    {
        while (m->Usable() && (m->window != 0) && (XPending(m->display) > 0))
        {
            XEvent event;

            XNextEvent(m->display, &event);
            switch (event.type)
            {
                case Expose:
                    // a part of the window was uncovered: send that part of the picture again
                    Show(event.xexpose.x, event.xexpose.y, event.xexpose.width, event.xexpose.height);
                    if (event.xexpose.count == 0)
                        return kRedraw;
                    break;

                case KeyPress:
                {
                    // What the key stands for in the keyboard layout in use. If that has no Latin letter
                    // there (the symbols up to 0xFF are those of Latin-1), take the first layout.
                    char text[16];
                    KeySym symbol = NoSymbol;
                    XLookupString(&event.xkey, text, sizeof(text), &symbol, nullptr);
                    if ((symbol == NoSymbol) || ((symbol > 0xFF) && (symbol != XK_Return) && (symbol != XK_KP_Enter)))
                        symbol = XLookupKeysym(&event.xkey, 0);
                    switch (symbol)
                    {
                        case XK_q:
                        case XK_Q:
                            return kQuit;
                        case XK_p:
                        case XK_P:
                            return kPauseKey;
                        case XK_Return:
                        case XK_KP_Enter:
                            return kContinue;
                    }
                    break;
                }

                case ButtonPress:
                    // any button; the wheel counts as buttons 4 to 7 and is left out
                    if (event.xbutton.button <= Button3)
                        return kContinue;
                    break;

                case ClientMessage:
                    // the close button of the window frame, or the window manager's "close" entry
                    if ((event.xclient.message_type == m->wmProtocols) && (Atom(event.xclient.data.l[0]) == m->wmDeleteWindow))
                        return kQuit;
                    break;

                case DestroyNotify:
                    // somebody destroyed the window without asking
                    if (event.xdestroywindow.window == m->window)
                    {
                        m->window = 0;
                        m->windowGone = true;
                        return kQuit;
                    }
                    break;

                case MappingNotify:
                    XRefreshKeyboardMapping(&event.xmapping);
                    break;
            }
        }
        return kNoEvent;
    }

    void X11PreviewBackend::SetTitle(const std::string& title)
    {
        if (!m->Usable() || (m->window == 0))
            return;
        XStoreName(m->display, m->window, title.c_str());
        XChangeProperty(m->display, m->window, m->netWmName, m->utf8String, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char *>(title.c_str()), int(title.size()));
        XFlush(m->display);
    }
}
// end of namespace pov_frontend

#endif /* HAVE_LIBX11 */
