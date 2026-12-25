//******************************************************************************
///
/// @file tests/source/povms_hooks.cpp
///
/// Stand-ins for the platform hooks of the POVMS message system.
///
/// The POVMS library calls a handful of system functions for its message queues and its
/// assertions, which the VFE layer normally supplies (see `vfe/vfeconf.h` and
/// `vfe/vfepovms.cpp`). Linking the VFE library into the test program would pull in the
/// whole render session, back end and all. The unit tests use POVMS objects, lists and
/// attributes only, never queues, so the queue functions here simply fail, and a POVMS
/// assertion throws an exception that fails the test case in which it happens.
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

#include <stdexcept>
#include <string>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "vfeconf.h"

// this must be the last file included
#include "base/povdebug.h"

namespace vfe
{

void *vfe_POVMS_Sys_QueueToAddress(SysQNode *)                      { return nullptr; }
SysQNode *vfe_POVMS_Sys_AddressToQueue(void *)                       { return nullptr; }
SysQNode *vfe_POVMS_Sys_QueueOpen()                                  { return nullptr; }
void vfe_POVMS_Sys_QueueClose(SysQNode *)                            { }
void *vfe_POVMS_Sys_QueueReceive(SysQNode *, int *, bool, bool)      { return nullptr; }
int vfe_POVMS_Sys_QueueSend(SysQNode *, void *, int)                 { return -1; }
POVMS_Sys_Thread_Type POVMS_GetCurrentThread()                       { return 0; }

void vfeAssert(const char *message, const char *filename, int line)
{
    throw std::logic_error(std::string("POVMS assertion failed: ") + message + " (" + filename + ":" + std::to_string(line) + ")");
}

}
