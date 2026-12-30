//******************************************************************************
///
/// @file base/version_build.h
///
/// Version information that depends on the particular build.
///
/// This file defines the full version of a build. It consists of the version of
/// the source code (see @ref base/version_info.h), the build identifier, and
/// information about the tools the build was made with.
///
/// @note
///     A build made between releases has the commit as its build identifier. Any
///     file that includes this one is therefore compiled again after each commit.
///     Include it only in source files that show or save the full version, and do
///     not include it in another header.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2026 Persistence of Vision Raytracer Pty. Ltd.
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

#ifndef POVRAY_BASE_VERSION_BUILD_H
#define POVRAY_BASE_VERSION_BUILD_H

#include "base/configbase.h"
#include "base/version_info.h"

// The build process generates this header. It defines POV_RAY_BUILD_ID, unless the builder has done so.
#ifdef POV_BUILD_ID_H
    #include POV_BUILD_ID_H
#endif

//##############################################################################
///
/// @addtogroup PovBase
///
/// @{

//******************************************************************************
///
/// @name Full Version Information
///
/// @{

/// @def POV_BUILD_IDENTIFIER
/// Full build identifier.
#if defined(POV_RAY_BUILD_ID) && defined(POV_BUILD_INFO)
    #define POV_BUILD_IDENTIFIER POV_RAY_BUILD_ID "." POV_BUILD_INFO
#elif defined(POV_RAY_BUILD_ID)
    #define POV_BUILD_IDENTIFIER POV_RAY_BUILD_ID
#elif defined(POV_BUILD_INFO)
    #define POV_BUILD_IDENTIFIER POV_BUILD_INFO
#else
    // leave POV_BUILD_IDENTIFIER undefined
#endif

/// @def POV_RAY_VERSION
/// Full version string.
#ifdef POV_BUILD_IDENTIFIER
    #define POV_RAY_VERSION POV_RAY_SOURCE_VERSION "+" POV_BUILD_IDENTIFIER
#else
    #define POV_RAY_VERSION POV_RAY_SOURCE_VERSION
#endif

/// @def POV_RAY_VERSION_INFO
/// Verbose version information.
#ifdef POV_COMPILER_INFO
    #define POV_RAY_VERSION_INFO POV_RAY_VERSION " (" POV_COMPILER_INFO ")"
#else
    #define POV_RAY_VERSION_INFO POV_RAY_VERSION
#endif

/// @}
///
//******************************************************************************

/// @}
///
//##############################################################################

#endif // POVRAY_BASE_VERSION_BUILD_H
