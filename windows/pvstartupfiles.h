//******************************************************************************
///
/// @file windows/pvstartupfiles.h
///
/// Helpers for the text files that are part of the program, and for the lists of
/// files that the editor keeps from one start to the next.
///
/// These functions need neither a window nor the registry, so that the unit
/// tests can use them (`tests/windows/tests_startupfiles.cpp`).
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

#ifndef POVRAY_WINDOWS_PVSTARTUPFILES_H
#define POVRAY_WINDOWS_PVSTARTUPFILES_H

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace povwin
{

/// A text with the line ends of Windows, whatever line ends it was built with.
inline std::string WithWindowsLineEnds (const char *text, size_t length)
{
  std::string           result ;

  result.reserve (length + length / 32) ;
  for (size_t i = 0 ; i < length ; i++)
  {
    if (text [i] == '\n' && (i == 0 || text [i - 1] != '\r'))
      result += '\r' ;
    result += text [i] ;
  }
  return result ;
}

/// The name of the file that an entry of one of the editor's lists stands for.
inline std::string FileOfListEntry (const std::string& entry)
{
  std::string           name = entry.substr (0, entry.find (',')) ;

  for (size_t pos = 0 ; (pos = name.find ("\\x2c", pos)) != std::string::npos ; pos++)
    name.replace (pos, 4, ",") ;
  return name ;
}

/// Whether two full names are those of the same file: neither case nor the kind of separator matters.
inline bool SameFileName (const std::string& a, const std::string& b)
{
  if (a.size () != b.size ())
    return false ;
  for (size_t i = 0 ; i < a.size () ; i++)
  {
    const char          ca = a [i] == '/' ? '\\' : a [i] ;
    const char          cb = b [i] == '/' ? '\\' : b [i] ;

    if (_strnicmp (&ca, &cb, 1) != 0)
      return false ;
  }
  return true ;
}

/// Takes files out of one of the editor's lists of files (the files that were open, or the recent ones).
///
/// @param  entries      The list as the editor keeps it: each entry is a file name with any comma written as `\x2c`, then
///                      a comma and further fields. An empty entry is a gap, which the editor passes over.
/// @param  unwanted     The files to take out, with their full names.
/// @param  currentTab   The tab that is in front once the list has been restored: 0 is the message window, 1 the first
///                      file. Changed so that the same file stays in front; if it is one of those taken out, then the
///                      one after it, or else the last one.
/// @return              Whether anything was taken out. If so, no gaps are left; if not, nothing is changed.
///
inline bool RemoveFromFileList (std::vector<std::string>& entries, const std::vector<std::string>& unwanted, unsigned& currentTab)
{
  std::vector<std::string>  kept ;
  unsigned                  tab = 0 ;
  unsigned                  newTab = currentTab ;
  bool                      removed = false ;

  for (size_t i = 0 ; i < entries.size () ; i++)
  {
    bool                    drop = false ;

    if (entries [i].empty ())
      continue ;
    tab++ ;
    for (size_t j = 0 ; j < unwanted.size () && !drop ; j++)
      drop = SameFileName (FileOfListEntry (entries [i]), unwanted [j]) ;
    if (!drop)
      kept.push_back (entries [i]) ;
    else
    {
      removed = true ;
      if (tab < currentTab)
        newTab-- ;
    }
  }
  if (!removed)
    return false ;
  entries.swap (kept) ;
  currentTab = newTab < entries.size () ? newTab : (unsigned) entries.size () ;
  return true ;
}

}
// end of namespace povwin

#endif // POVRAY_WINDOWS_PVSTARTUPFILES_H
