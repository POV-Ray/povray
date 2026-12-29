//******************************************************************************
///
/// @file frontend/parsermessagehandler.h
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

#ifndef POVRAY_FRONTEND_PARSERMESSAGEHANDLER_H
#define POVRAY_FRONTEND_PARSERMESSAGEHANDLER_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "frontend/configfrontend.h"

// C++ variants of C standard header files
// C++ standard header files
#include <string>
#include <vector>

// POV-Ray header files (POVMS module)
#include "povms/povmscpp.h"

// POV-Ray header files (frontend module)
#include "frontend/console_fwd.h"
#include "frontend/renderfrontend_fwd.h"

namespace pov_frontend
{

class ParserMessageHandler
{
    public:
        ParserMessageHandler();
        virtual ~ParserMessageHandler();

        void HandleMessage(const SceneData&, POVMSType, POVMS_Object&);
    protected:
        virtual void Options(Console *, POVMS_Object&, bool);
        virtual void Statistics(Console *, POVMS_Object&, bool);
        virtual void Progress(Console *, POVMS_Object&, bool);
        virtual void Warning(Console *, POVMS_Object&, bool);
        virtual void Error(Console *, POVMS_Object&, bool);
        virtual void FatalError(Console *, POVMS_Object&, bool);
        virtual void DebugInfo(Console *, POVMS_Object&, bool);

        /// The files that settings have been read from, to be listed with the parser options; `nullptr` if they are not
        /// to be listed, which is the default.
        virtual const std::vector<std::string> *GetSettingsFiles() const { return nullptr; }
};

}
// end of namespace pov_frontend

#endif // POVRAY_FRONTEND_PARSERMESSAGEHANDLER_H
