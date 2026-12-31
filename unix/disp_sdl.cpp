//******************************************************************************
///
/// @file unix/disp_sdl.cpp
///
/// SDL (Simple direct media layer) based render display system.
///
/// @author Christoph Hormann <chris_hormann@gmx.de>
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2018 Persistence of Vision Raytracer Pty. Ltd.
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
//*******************************************************************************

#include "config.h"

#ifdef HAVE_LIBSDL

#include "disp_sdl.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

// this must be the last file included
#include "syspovdebug.h"


namespace pov_frontend
{
    SDLPreviewBackend::SDLPreviewBackend() :
        m_Connected(false),
        m_screen(nullptr),
        m_display(nullptr)
    {
    }

    SDLPreviewBackend::~SDLPreviewBackend()
    {
        if (m_display != nullptr)
            SDL_FreeSurface(m_display);
        // the window surface is SDL's own and goes with SDL_Quit()
        if (m_Connected)
            SDL_Quit();
    }

    bool SDLPreviewBackend::Connect(std::string& error)
    {
        if (SDL_Init(SDL_INIT_VIDEO) != 0)
        {
            error = std::string("cannot initialise SDL (") + SDL_GetError() + ")";
            return false;
        }

        // Without a screen, SDL (through SDL 2) settles for a driver that draws nowhere. A window
        // nobody can see would still be waited on for its keys, so that is no preview, unless
        // the user asked for that driver by name.
        char driver[32] = "";

        if ((std::getenv("SDL_VIDEODRIVER") == nullptr) && (SDL_VideoDriverName(driver, sizeof(driver)) != nullptr) &&
            ((std::strcmp(driver, "dummy") == 0) || (std::strcmp(driver, "offscreen") == 0)))
        {
            SDL_Quit();
            error = "SDL finds no screen to open a window on";
            return false;
        }
        m_Connected = true;
        return true;
    }

    bool SDLPreviewBackend::ScreenSize(unsigned int& width, unsigned int& height)
    {
        SDL_Rect **modes = SDL_ListModes(nullptr, SDL_FULLSCREEN);

        // [JG] about testing vs ...(-1), have a look at SDL_ListModes API (the return is very ugly).
        if ((modes == nullptr) || (reinterpret_cast<SDL_Rect**>(-1) == modes) || (modes[0] == nullptr))
            return false;
        width = modes[0]->w;
        height = modes[0]->h;
        return true;
    }

    bool SDLPreviewBackend::OpenWindow(unsigned int width, unsigned int height, std::string& error)
    {
        if (m_display != nullptr)
        {
            SDL_FreeSurface(m_display);
            m_display = nullptr;
        }

        // The program icon, which SDL 1.2 takes only before the window is made. Its pixels are
        // 0xAARRGGBB words, and SDL makes its own copy of them.
        const unsigned int kIconSize = 32;
        const unsigned int *iconPixels = PreviewIconPixels(kIconSize);

        if ((m_screen == nullptr) && (iconPixels != nullptr))
        {
            SDL_Surface *icon = SDL_CreateRGBSurfaceFrom(const_cast<unsigned int *>(iconPixels), kIconSize, kIconSize, 32, kIconSize * 4,
                                                         0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
            if (icon != nullptr)
            {
                SDL_WM_SetIcon(icon, nullptr);
                SDL_FreeSurface(icon);
            }
        }

        m_screen = SDL_SetVideoMode(width, height, 0, 0);
        if (m_screen == nullptr)
        {
            error = std::string("cannot open a window (") + SDL_GetError() + ")";
            return false;
        }

        SDL_Surface *temp = SDL_CreateRGBSurface(SDL_SWSURFACE, width, height, 32, 0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);

        if (temp != nullptr)
        {
            m_display = SDL_DisplayFormat(temp);
            SDL_FreeSurface(temp);
        }
        if (m_display == nullptr)
        {
            error = std::string("cannot create the picture buffer (") + SDL_GetError() + ")";
            return false;
        }
        SDL_FillRect(m_display, nullptr, 0);
        return true;
    }

    void SDLPreviewBackend::Store(const unsigned char *rgba, unsigned int width, unsigned int x, unsigned int y, unsigned int w, unsigned int h)
    {
        if ((m_display == nullptr) || (SDL_MUSTLOCK(m_display) && (SDL_LockSurface(m_display) < 0)))
            return;

        int bpp = m_display->format->BytesPerPixel;

        for (unsigned int row = y; (row < y + h) && (row < (unsigned int) m_display->h); row++)
        {
            const unsigned char *s = rgba + (size_t(row) * width + x) * 4;
            Uint8 *p = (Uint8 *) m_display->pixels + row * m_display->pitch + x * bpp;

            for (unsigned int col = x; (col < x + w) && (col < (unsigned int) m_display->w); col++, s += 4, p += bpp)
            {
                Uint32 sdl_col = SDL_MapRGBA(m_display->format, s[0], s[1], s[2], s[3]);

                switch (bpp)
                {
                    case 1:
                        *p = sdl_col;
                        break;
                    case 2:
                        *(Uint16 *) p = sdl_col;
                        break;
                    case 3:
                        if (SDL_BYTEORDER == SDL_BIG_ENDIAN)
                        {
                            p[0] = (sdl_col >> 16) & 0xFF;
                            p[1] = (sdl_col >>  8) & 0xFF;
                            p[2] =  sdl_col        & 0xFF;
                        }
                        else
                        {
                            p[0] =  sdl_col        & 0xFF;
                            p[1] = (sdl_col >>  8) & 0xFF;
                            p[2] = (sdl_col >> 16) & 0xFF;
                        }
                        break;
                    case 4:
                        *(Uint32 *) p = sdl_col;
                        break;
                }
            }
        }

        if (SDL_MUSTLOCK(m_display))
            SDL_UnlockSurface(m_display);
    }

    void SDLPreviewBackend::Show(unsigned int x, unsigned int y, unsigned int w, unsigned int h)
    {
        if ((m_display == nullptr) || (m_screen == nullptr))
            return;

        // SDL writes the clipped rectangle back into the ones it is given
        SDL_Rect src, dst;

        src.x = x;
        src.y = y;
        src.w = w;
        src.h = h;
        dst = src;
        SDL_BlitSurface(m_display, &src, m_screen, &dst);
        SDL_UpdateRect(m_screen, dst.x, dst.y, dst.w, dst.h);
    }

    PreviewBackend::Event SDLPreviewBackend::NextEvent()
    {
        SDL_Event event;

        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
                case SDL_KEYDOWN:
                    if (event.key.keysym.sym == SDLK_q)
                        return kQuit;
                    if (event.key.keysym.sym == SDLK_p)
                        return kPauseKey;
                    if ((event.key.keysym.sym == SDLK_RETURN) || (event.key.keysym.sym == SDLK_KP_ENTER))
                        return kContinue;
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    // any button; the wheel counts as buttons 4 and up and is left out
                    if (event.button.button <= SDL_BUTTON_RIGHT)
                        return kContinue;
                    break;
                case SDL_VIDEOEXPOSE:
                    // the window was uncovered: draw the picture again
                    if (m_display != nullptr)
                        Show(0, 0, m_display->w, m_display->h);
                    return kRedraw;
                case SDL_QUIT:
                    return kQuit;
            }
        }
        return kNoEvent;
    }

    void SDLPreviewBackend::SetTitle(const std::string& title)
    {
        // The call was switched off in 2009 for locking up on some systems (FS#23). At that time
        // it was made from another thread than the one that reads SDL's events.
        SDL_WM_SetCaption(title.c_str(), PACKAGE_NAME);
    }
}
// end of namespace pov_frontend

#endif /* HAVE_LIBSDL */
