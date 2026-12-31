//******************************************************************************
///
/// @file tests/source/parsing.h
///
/// Parsing of scenes inside a unit test.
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

#ifndef POVRAY_TESTS_PARSING_H
#define POVRAY_TESTS_PARSING_H

#include <functional>
#include <map>
#include <string>

class POVMS_Object;

namespace pov
{
class Scene;
}

class POVMS_Object;

namespace pov_tests
{

/// Files for a scene: names as in the scene, and what is in them.
typedef std::map<std::string, std::string> Files;

/// What a scene has said while it was parsed.
struct Outcome
{
    bool ended = false;     ///< whether the parser has said that it is done, or that it has failed
    std::string debug;      ///< the text of `#debug`
    std::string error;      ///< the error that has ended the parsing; empty if there was none
    std::string warnings;
};

/// What stands in front of the statements of a test scene, and an object behind them, as a scene has to have one.
extern const std::string kVersion, kObject;

/// Parses a scene the way POV-Ray does it, in a thread of its own, and waits for it to end.
///
/// @param  scene   The scene.
/// @param  files   Files for it.
/// @param  then    Gets the scene, once it has been parsed, and the context that all its messages go to.
/// @param  more    Sets further options for the parser and the bounding.
/// @param  name    The name that is given for the scene. Its file is `scene.pov`.
///
Outcome Parse(const std::string& scene, Files files = Files(), const std::function<void(pov::Scene&, void *)>& then = nullptr,
              const std::function<void(POVMS_Object&)>& more = nullptr, const std::string& name = "scene.pov");

/// What a scene prints with `#debug`, or `error: ` and the message.
std::string Debug(const std::string& statements, const Files& files = Files(), const std::string& version = kVersion);

/// Whether a scene ends with an error whose text contains the given one.
void CheckError(const std::string& statements, const std::string& text, const Files& files = Files());

}

#endif // POVRAY_TESTS_PARSING_H
