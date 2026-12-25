//******************************************************************************
///
/// @file unix/disp_x11.h
///
/// Render preview window on the X Window System, by way of Xlib alone.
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

#ifndef POVRAY_UNIX_DISP_X11_H
#define POVRAY_UNIX_DISP_X11_H

#ifdef HAVE_LIBX11

#include <string>

#include "disp_window.h"

namespace pov_frontend
{
    /// The preview window on an X server.
    /// Every method is called on the main thread only (see PreviewBackend).
    ///
    /// This header names nothing of Xlib, whose headers define `Display`, `None`, `Status` and
    /// more as types and macros: only disp_x11.cpp includes them.
    class X11PreviewBackend final : public PreviewBackend
    {
        public:
            X11PreviewBackend();
            virtual ~X11PreviewBackend() override;

            virtual const char *Name() const override { return "X11"; }
            virtual bool Connect(std::string& error) override;
            virtual bool Alive() override;
            virtual bool ScreenSize(unsigned int& width, unsigned int& height) override;
            virtual bool OpenWindow(unsigned int width, unsigned int height, std::string& error) override;
            virtual void Store(const unsigned char *rgba, unsigned int width, unsigned int x, unsigned int y, unsigned int w, unsigned int h) override;
            virtual void Show(unsigned int x, unsigned int y, unsigned int w, unsigned int h) override;
            virtual void Sync() override;
            virtual Event NextEvent() override;
            virtual void SetTitle(const std::string& title) override;

        private:
            struct Data;
            Data *m;

            void CloseWindow();
    };
}
// end of namespace pov_frontend

#endif /* HAVE_LIBX11 */

#endif // POVRAY_UNIX_DISP_X11_H
