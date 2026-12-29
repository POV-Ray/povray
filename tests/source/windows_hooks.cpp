//******************************************************************************
///
/// @file tests/source/windows_hooks.cpp
///
/// Stand-ins for what the Windows program supplies to the libraries.
///
/// Except in console builds, the libraries take their memory functions from POV-Ray for
/// Windows (`windows/pvmem.cpp`), and an image can be the picture of a video camera
/// (`windows/rtrsupport/vidcapimpl.cpp`). Linking those into the test program would pull in
/// the user interface. The memory functions here do the same as the originals; no test uses a
/// camera, so there is nothing to do when an image without one is deleted.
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

#include <cstdlib>
#include <cstring>
#include <new>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#if defined(_WIN32) && !defined(_CONSOLE)

#include SYS_IMAGE_HEADER

// this must be the last file included
#include "base/povdebug.h"

namespace
{

template<typename T>
T *Checked(T *block)
{
    if (block == nullptr)
        throw std::bad_alloc();
    return block;
}

}

namespace povwin
{

void *win_malloc(size_t size)                               { return Checked(std::malloc(size)); }
void *win_malloc(size_t size, const void *, int)            { return Checked(std::malloc(size)); }
void *win_realloc(void *p, size_t size)                     { return Checked(std::realloc(p, size)); }
void *win_realloc(void *p, size_t size, const void *, int)  { return Checked(std::realloc(p, size)); }
void win_free(void *p)                                      { std::free(p); }
void win_free(void *p, const void *, int)                   { std::free(p); }
char *win_strdup(const char *s)                             { return Checked(_strdup(s)); }
char *win_strdup(const char *s, const void *, int)          { return Checked(_strdup(s)); }

}

pov::VideoCaptureImpl::~VideoCaptureImpl() { }

#endif
