//******************************************************************************
///
/// @file windows/pvsections.cpp
///
/// The names of the sections of an INI file in a list (see pvsections.h).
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

#include "pvsections.h"

#include <vector>

namespace povwin
{

bool ChosenText (HWND List, char *Text, size_t Size)
{
  const LRESULT         chosen = SendMessage (List, CB_GETCURSEL, 0, 0) ;
  const LRESULT         length = chosen != CB_ERR ? SendMessage (List, CB_GETLBTEXTLEN, chosen, 0) : CB_ERR ;

  if (length == CB_ERR)
    return (false) ;

  std::vector<char>     whole (length + 1) ;

  if (SendMessage (List, CB_GETLBTEXT, chosen, (LPARAM) &whole [0]) == CB_ERR)
    return (false) ;
  lstrcpyn (Text, &whole [0], (int) Size) ;
  return (true) ;
}

}
