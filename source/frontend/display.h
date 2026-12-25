//******************************************************************************
///
/// @file frontend/display.h
///
/// @todo   What's in here?
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2019 Persistence of Vision Raytracer Pty. Ltd.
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

#ifndef POVRAY_FRONTEND_DISPLAY_H
#define POVRAY_FRONTEND_DISPLAY_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "frontend/configfrontend.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <memory>

// POV-Ray header files (base module)
#include "base/framemailbox.h"
#include "base/image/encoding.h"

// POV-Ray header files (POVMS module)
// POV-Ray header files (frontend module)
//  (none at the moment)

namespace pov_frontend
{

class Display
{
    public:
        struct RGBA8 final
        {
            unsigned char red, green, blue, alpha;
        };

        Display(unsigned int w, unsigned int h);
        virtual ~Display();

        virtual void Initialise() = 0;

        unsigned int GetWidth();
        unsigned int GetHeight();

        virtual void DrawPixel(unsigned int x, unsigned int y, const RGBA8& colour) = 0;

        virtual void DrawRectangleFrame(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour);
        virtual void DrawFilledRectangle(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8& colour);

        virtual void DrawPixelBlock(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBA8 *colour);

        virtual void Clear();

        /// @name Pixels for a display that can show more than 8 bits per channel
        ///
        /// A display that overrides @ref WantsFloatPixels() to return `true` is also given
        /// every pixel as an @ref RGBAFloat: linear, relative to the same white as the 8-bit
        /// calls (1.0 is 255 there) and not clipped. The calls below for a set of pixels come
        /// first, and are followed by the corresponding 8-bit calls for the same pixels
        /// (@ref DrawPixel(), @ref DrawFilledRectangle(), @ref DrawPixelBlock()), which are
        /// always made, so a display may change its mind at any time. They are made on the
        /// thread that makes the 8-bit calls.
        ///
        /// @{

        /// A pixel as given to the calls below; see @ref pov_base::RGBAFloat for what the values mean.
        typedef pov_base::RGBAFloat RGBAFloat;

        /// Tells whether the display wants the calls below. Asked before each set of pixels.
        virtual bool WantsFloatPixels();

        virtual void DrawPixelFloat(unsigned int x, unsigned int y, const RGBAFloat& colour);
        virtual void DrawFilledRectangleFloat(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBAFloat& colour);
        virtual void DrawPixelBlockFloat(unsigned int x1, unsigned int y1, unsigned int x2, unsigned int y2, const RGBAFloat *colour);

        /// @}

        /// @name Real-time raytracing frames from a mailbox
        ///
        /// A display that overrides @ref WantsFrameMailbox() to return `true` is given a
        /// @ref pov_base::FrameMailbox for each real-time render, and takes the newest finished
        /// frame from it whenever it is ready to show one. No draw call, 8-bit or other, is
        /// made for the frames of that render, so whatever depends on the 8-bit calls is up
        /// to the display: a derived class's own copy of the picture, for instance, or the
        /// shared display buffer of `+SM` (@ref pov_base::FrameMailbox::EncodeRGBA8() gives
        /// the 8-bit pixels of a frame). Any other display is given each frame by
        /// @ref DrawPixelBlock().
        ///
        /// @{

        /// Tells whether the display takes the frames of a real-time render from a mailbox.
        /// Asked once for each such render, after @ref Initialise().
        virtual bool WantsFrameMailbox();

        /// Gives the display the mailbox of the real-time render about to start. The display
        /// keeps the pointer for as long as it shows frames taken from the mailbox. Should
        /// this not be called although the display wants a mailbox (there was no memory for
        /// one), the frames are drawn with @ref DrawPixelBlock() after all.
        virtual void AttachFrameMailbox(const std::shared_ptr<pov_base::FrameMailbox>& mailbox);

        /// @}

    private:
        /// display width
        unsigned int width;
        /// display height
        unsigned int height;

        Display() = delete;
};

}
// end of namespace pov_frontend

#endif // POVRAY_FRONTEND_DISPLAY_H
