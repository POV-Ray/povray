//******************************************************************************
///
/// @file tests/source/parser_hooks.cpp
///
/// Stand-ins for what the Windows program supplies to the parser.
///
/// The parser needs some more of these than the other libraries, whose stand-ins are in
/// `windows_hooks.cpp`: it tells the Windows program when it starts and ends, so that this can
/// count the memory used, and a scene can ask for the picture of a video camera. The test program
/// keeps no statistics and has no camera: a scene that asks for one gets an error.
///
/// On other platforms, and in console builds, this file is empty.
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

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#if defined(_WIN32) && !defined(_CONSOLE)

#include SYS_IMAGE_HEADER

// this must be the last file included
#include "base/povdebug.h"

namespace povwin
{

bool WinMemReport(bool, unsigned __int64&, unsigned __int64&, __int64&,
                  unsigned __int64&, unsigned __int64&, unsigned __int64&) { return false; }
void WinMemStage(bool, void *)                              { }
void WinMemThreadStartup()                                  { }
void WinMemThreadCleanup()                                  { }

}

pov::VideoCaptureImpl::VideoCaptureImpl() : m_Capture(nullptr), m_WaitFrames(0) { }

pov_base::Image *pov::VideoCaptureImpl::Init(const char *, pov_base::Image::ReadOptions&, bool)
{
    throw POV_EXCEPTION_STRING("The test program has no video camera.");
}

#endif
