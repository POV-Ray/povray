//******************************************************************************
///
/// @file tests/source/tests_camera.cpp
///
/// Tests for the rays that a mesh camera sends out.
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

#include <cmath>
#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "core/coretypes.h"
#include "core/render/ray.h"
#include "core/render/trace.h"
#include "core/render/tracepixel.h"
#include "core/scene/camera.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"
#include "core/shape/mesh.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

/// A row of separate triangles. The middle of triangle number i is at x = first + i, so that the start of a ray tells which one it
/// came from.
Mesh *MakeMesh(int first, int faces)
{
    Mesh *mesh = new Mesh();
    MESH_DATA *data = reinterpret_cast<MESH_DATA *>(POV_MALLOC(sizeof(MESH_DATA), "test mesh"));
    mesh->Data = data;
    data->References = 1;
    data->Tree = nullptr;
    data->UVCoords = nullptr;
    data->Vertices = reinterpret_cast<MeshVector *>(POV_MALLOC(3 * faces * sizeof(MeshVector), "test mesh"));
    data->Normals = reinterpret_cast<MeshVector *>(POV_MALLOC(sizeof(MeshVector), "test mesh"));
    data->Triangles = reinterpret_cast<MESH_TRIANGLE *>(POV_MALLOC(faces * sizeof(MESH_TRIANGLE), "test mesh"));
    data->Number_Of_UVCoords = 0;
    data->Number_Of_Vertices = 3 * faces;
    data->Number_Of_Normals = 1;
    data->Number_Of_Triangles = faces;
    data->Normals[0] = MeshVector(0.0, 0.0, 1.0);
    for (int i = 0; i < faces; i++)
    {
        data->Vertices[3 * i]     = MeshVector(first + i - 1.0, -1.0, 0.0);
        data->Vertices[3 * i + 1] = MeshVector(first + i + 1.0, -1.0, 0.0);
        data->Vertices[3 * i + 2] = MeshVector(first + i,        2.0, 0.0);
        MESH_TRIANGLE *triangle = &data->Triangles[i];
        mesh->Init_Mesh_Triangle(triangle);
        triangle->P1 = 3 * i;
        triangle->P2 = 3 * i + 1;
        triangle->P3 = 3 * i + 2;
        triangle->Normal_Ind = 0;
    }
    return mesh;
}

/// A mesh camera, as the parser sets it up.
class MeshCamera
{
    public:

        MeshCamera(int distribution, int raysPerPixel, const std::vector<int>& faces) :
            scene(new SceneData())
        {
            scene->numberOfWaves = 0; // setting up the sources of the waves pattern would need the noise tables
            thread.reset(new TraceThreadData(scene, 0));

            camera.Type = MESH_CAMERA;
            camera.Location = Vector3d(0.0, 0.0, 0.0);
            camera.Direction = Vector3d(0.0, 0.0, 1.0);
            camera.Face_Distribution_Method = distribution;
            camera.Rays_Per_Pixel = raysPerPixel;
            int all = 0;
            for (int n : faces)
            {
                camera.Meshes.push_back(MakeMesh(all, n));
                camera.Mesh_Index.push_back(all += n);
            }
            tracer.reset(new TracePixel(scene, &camera, thread.get(), 5, 0.0, QualityFlags(9), cooperate, media, radiosity));
        }

        /// The number of the face, counted through all meshes, that a ray of a pixel starts from; -1 if there is no such ray.
        int Face(int x, int y, int width, int height, int number)
        {
            TraceTicket ticket(5, 0.0);
            Ray ray(ticket);
            if (!tracer->CreateCameraRay(ray, x + 0.5, y + 0.5, width, height, number))
                return -1;
            BOOST_CHECK_SMALL((ray.Direction - Vector3d(0.0, 0.0, 1.0)).length(), 1e-6);
            return int(std::floor(ray.Origin[X] + 0.5));
        }

    private:

        std::shared_ptr<SceneData> scene;
        std::unique_ptr<TraceThreadData> thread;
        Camera camera;
        Trace::CooperateFunctor cooperate;
        Trace::MediaFunctor media;
        Trace::RadiosityFunctor radiosity;
        std::unique_ptr<TracePixel> tracer;
};

}

BOOST_AUTO_TEST_SUITE( MeshCameraRays )

    // What each ray starts from is laid down in the manual, "Mesh Camera", and for distribution 1 also in a comment in
    // TracePixel::CreateCameraRay: ray n of a pixel uses the face that lies n times all pixels further on.
    // changes.txt: "A `mesh_camera` with distribution method 1 and several rays per pixel now uses all of its rays."

    BOOST_AUTO_TEST_CASE( AllMeshesAsOne )
    {
        const int width = 4, height = 3;
        struct Row { int rays; std::vector<int> faces; };
        const Row rows[] = {
            // one ray per pixel: this worked before
            { 1, { 12 } }, { 1, { 5, 7 } }, { 1, { 5 } }, { 1, { 40 } },
            // several of them did not
            { 2, { 24 } }, { 3, { 36 } }, { 3, { 20, 10, 6 } }, { 4, { 1, 1, 1, 45 } },
            // too few faces for all rays, and more than enough
            { 3, { 30 } }, { 3, { 13, 1 } }, { 3, { 12 } }, { 2, { 100 } },
        };
        for (const Row& row : rows)
        {
            int all = 0;
            std::string name = std::to_string(row.rays) + " rays per pixel, faces:";
            for (int n : row.faces)
            {
                all += n;
                name += " " + std::to_string(n);
            }
            BOOST_TEST_CONTEXT(name)
            {
                MeshCamera camera(1, row.rays, row.faces);
                for (int number = 0; number < row.rays; number++)
                    for (int y = 0; y < height; y++)
                        for (int x = 0; x < width; x++)
                        {
                            const int face = number * width * height + y * width + x;
                            BOOST_CHECK_EQUAL(camera.Face(x, y, width, height, number), (face < all) ? face : -1);
                        }
            }
        }
    }

    BOOST_AUTO_TEST_CASE( OneMeshPerRay )
    {
        // Distribution 0: ray n of a pixel comes from mesh n, and the pixels are counted from the first face of each.
        const int width = 4, height = 3;
        const std::vector<int> faces = { 12, 10, 15 };
        MeshCamera camera(0, 3, faces);
        int before = 0;
        for (int number = 0; number < 3; number++)
        {
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++)
                {
                    const int face = y * width + x;
                    BOOST_TEST_CONTEXT("ray " << number << " of pixel " << x << "," << y)
                        BOOST_CHECK_EQUAL(camera.Face(x, y, width, height, number), (face < faces[number]) ? before + face : -1);
                }
            before += faces[number];
        }
    }

BOOST_AUTO_TEST_SUITE_END()
