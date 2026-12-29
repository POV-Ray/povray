//******************************************************************************
///
/// @file windows/povconfig/syspovconfigfrontend.h
///
/// Windows-specific POV-Ray frontend compile-time configuration.
///
/// This header file configures aspects of POV-Ray's frontend module for running
/// properly on a Windows platform.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2017 Persistence of Vision Raytracer Pty. Ltd.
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

#ifndef POVRAY_WINDOWS_SYSPOVCONFIGFRONTEND_H
#define POVRAY_WINDOWS_SYSPOVCONFIGFRONTEND_H

#include "syspovconfig.h"

// File names reach the system in the ANSI code page, and an INI file may be written in that code page or in UTF-8.
// A name decoded from UTF-8 still reaches the system one byte per character, so its non-ASCII characters work
// only from U+00A0 to U+00FF, and only where the ANSI code page has them at those byte values, as Windows-1252
// does (see configfrontend.h).
#define POV_OPTION_FILE_NAMES_UTF8 1

// In an INI file, `%NAME%` in a file name stands for an environment variable, as in most other places on Windows.
#define POV_OPTION_PERCENT_VARIABLES 1

#endif // POVRAY_WINDOWS_SYSPOVCONFIGFRONTEND_H
