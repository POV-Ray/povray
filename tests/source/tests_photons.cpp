//******************************************************************************
///
/// @file tests/source/tests_photons.cpp
///
/// Unit tests for the search for photons.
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

#include <algorithm>
#include <cmath>
#include <vector>

// configbase.h must always be the first POV file included within base *.cpp files
#include "base/configbase.h"
#include "tests.h"

#include "core/lighting/photons.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

/// Lets a task go on.
class GoOn : public Trace::CooperateFunctor
{
public:
    void operator()() override {}
};

/// Photons at random places in a cube with sides of 1, or on a square with such sides.
class Photons
{
public:
    Photons(int count, bool flat, unsigned int& number) : mFlat(flat), mNumber(number)
    {
        for (int i = 0; i < count; ++i)
        {
            const Vector3d place = Place();
            Photon *photon = map.AllocatePhoton();
            for (int axis = 0; axis < 3; ++axis)
                photon->Loc[axis] = float(place[axis]);
        }
        GoOn cooperate;
        map.buildTree(cooperate);
    }

    /// A place among the photons.
    Vector3d Place() { return Vector3d(Random(), mFlat ? 0.0 : Random(), Random()); }

    /// How far the photons are from a place, squared; the nearest one first.
    std::vector<double> Distances(const Vector3d& place) const
    {
        std::vector<double> distances;
        for (int i = 0; i < map.numPhotons; ++i)
            distances.push_back((Vector3d(map.GetPhoton(i).Loc) - place).lengthSqr());
        std::sort(distances.begin(), distances.end());
        return distances;
    }

    PhotonMap map;

private:
    double Random()
    {
        mNumber = mNumber * 1103515245u + 12345u;
        return double((mNumber >> 8) & 0xffff) / 65536.0;
    }

    const bool mFlat;
    unsigned int& mNumber;
};

}

BOOST_AUTO_TEST_SUITE( PhotonSearch )

    BOOST_AUTO_TEST_CASE( FindsAllOfThem )
    {
        // What photons light is as bright as the number of photons near a point and their distance tell. So the search must not leave any out.
        ScenePhotonSettings settings;
        unsigned int number = 1;
        for (bool flat : { true, false })
            for (int count : { 1, 2, 3, 4, 5, 6, 7, 8, 15, 16, 17, 100, 1000, 5000 })
                for (int wanted : { 5000, 20 })
                    BOOST_TEST_CONTEXT(count << " photons " << (flat ? "on a square" : "in a cube") << ", up to " << wanted << " of them wanted")
                    {
                        settings.maxGatherCount = wanted;
                        int searches = 0, wrongNumber = 0, wrongRadius = 0;
                        for (int maps = 0; maps < 1 + 200 / count; ++maps)
                        {
                            Photons photons(count, flat, number);
                            PhotonGatherer gatherer(&photons.map, settings);
                            for (int i = 0; i < 20; ++i, ++searches)
                            {
                                // all of them within the radius, but if there are more than wanted, the nearest ones and the distance of the last one
                                const Vector3d place = photons.Place();
                                const double radius = 0.3;
                                const std::vector<double> distances = photons.Distances(place);
                                const size_t inside = std::lower_bound(distances.begin(), distances.end(), radius * radius) - distances.begin();
                                const size_t expected = std::min(inside, size_t(wanted));
                                DBL used = 0.0;
                                wrongNumber += (size_t(gatherer.gatherPhotons(&place, radius, &used, nullptr, false)) != expected);
                                wrongRadius += (std::fabs(used - (inside > expected ? std::sqrt(distances[expected - 1]) : radius)) > 1e-9);
                            }
                        }
                        BOOST_CHECK_MESSAGE(wrongNumber == 0, wrongNumber << " of " << searches << " searches find another number of photons");
                        BOOST_CHECK_MESSAGE(wrongRadius == 0, wrongRadius << " of " << searches << " searches end with another radius");
                    }
    }

BOOST_AUTO_TEST_SUITE_END()
