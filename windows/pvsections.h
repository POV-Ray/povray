//******************************************************************************
///
/// @file windows/pvsections.h
///
/// The names of the sections of an INI file in a list.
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

#ifndef POVRAY_WINDOWS_PVSECTIONS_H
#define POVRAY_WINDOWS_PVSECTIONS_H

#include <windows.h>

namespace povwin
{

// The sizes in the list on the toolbar are the sections of an INI file: the list holds their names, with their brackets. A name can
// have as many characters as a line that extract_ini_sections reads, so everything that holds one has this size.
enum { SectionNameSize = 256 } ;

// Puts the text of the entry that is chosen in List, a combo box, into Text, which has Size bytes. A longer text is cut: Windows' own
// message, CB_GETLBTEXT, copies all of it, whatever room there is. False, and Text stays as it was, if nothing is chosen.
bool ChosenText (HWND List, char *Text, size_t Size) ;

}

#endif // POVRAY_WINDOWS_PVSECTIONS_H
