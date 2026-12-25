//******************************************************************************
///
/// @file unix/disp_sdl.h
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

#ifndef POVRAY_UNIX_DISP_SDL_H
#define POVRAY_UNIX_DISP_SDL_H

#ifdef HAVE_LIBSDL

#include <string>

#include "disp_window.h"

#include <SDL/SDL.h>

namespace pov_frontend
{
    /// The preview window by way of libSDL 1.2.
    /// Every method is called on the main thread only (see PreviewBackend).
    class SDLPreviewBackend final : public PreviewBackend
    {
        public:
            SDLPreviewBackend();
            virtual ~SDLPreviewBackend() override;

            virtual const char *Name() const override { return "SDL"; }
            virtual bool Connect(std::string& error) override;
            virtual bool Alive() override { return m_Connected; }
            virtual bool ScreenSize(unsigned int& width, unsigned int& height) override;
            virtual bool OpenWindow(unsigned int width, unsigned int height, std::string& error) override;
            virtual void Store(const unsigned char *rgba, unsigned int width, unsigned int x, unsigned int y, unsigned int w, unsigned int h) override;
            virtual void Show(unsigned int x, unsigned int y, unsigned int w, unsigned int h) override;
            virtual Event NextEvent() override;
            virtual void SetTitle(const std::string& title) override;

        private:
            bool m_Connected;
            SDL_Surface *m_screen;   ///< the window
            SDL_Surface *m_display;  ///< the window's own copy of the picture, in the screen's pixel format
    };
}
// end of namespace pov_frontend

#endif /* HAVE_LIBSDL */

#endif // POVRAY_UNIX_DISP_SDL_H
