//******************************************************************************
///
/// @file core/bounding/bsptree.cpp
///
/// @todo   What's in here?
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2018 Persistence of Vision Raytracer Pty. Ltd.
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

// Unit header file must be the first file included within POV-Ray *.cpp files (pulls in config)
#include "core/bounding/bsptree.h"

#include <cmath>
#include <vector>
#include <list>

#include "base/pov_err.h"

#include "core/render/ray.h"
#include "core/shape/box.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov
{

#ifndef BSP_READNODES
    #define BSP_READNODES     0
#endif

#ifndef BSP_WRITEBOUNDS
    #define BSP_WRITEBOUNDS   0
#endif

#ifndef BSP_WRITETREE
    #define BSP_WRITETREE     0
#endif

#define MAX_BSP_TREE_LEVEL  128
#define OBJECT_ISECT_COST   150.0f
#define BASE_ACCESS_COST    1.0f
#define CHILD_ACCESS_COST   5.0f
#define MISS_CHANCE         0.2f
#define BSP_TOLERANCE       0.00001f

// Unless the user sets a maximum depth, the tree gets no deeper than
// AUTO_DEPTH_BASE + AUTO_DEPTH_FACTOR * log2(number of objects).
#define AUTO_DEPTH_BASE     2.0f
#define AUTO_DEPTH_FACTOR   1.2f

// The tree holds no more than this many references to objects per object.
#define MAX_OBJECT_REFS     32.0f

const unsigned int NODE_PROGRESS_INTERVAL = 1000;

// we allow the values to be set by users to promote experimentation with tree
// building. at a later date we may remove this facility since using compile-time
// constants is more efficient.
//
// we use 0.0f as defaults rather than making the defaults equal to the above
// #defines to avoid having to expose the above values to any code that wants
// to construct a BSPTree (e.g. if it only wanted to set mc, for example, it
// would have to know the other values).
//
// missChance is only ever used with 1.0f added to it, so we do that now as well
//
// NB all these values are declared const in the class definition
BSPTree::BSPTree(unsigned int md, float oic, float bac, float cac, float mc) :
    maxDepth(md > MAX_BSP_TREE_LEVEL ? MAX_BSP_TREE_LEVEL : md),
    objectIsectCost(oic == 0.0f ? OBJECT_ISECT_COST : oic),
    baseAccessCost(bac == 0.0f ? BASE_ACCESS_COST : bac),
    childAccessCost(cac == 0.0f ? CHILD_ACCESS_COST : cac),
    missChance(mc == 0.0f ? MISS_CHANCE + 1.0f : mc + 1.0f)
{
    depthLimit = (maxDepth == 0 ? MAX_BSP_TREE_LEVEL : maxDepth);
}

BSPTree::~BSPTree()
{
}

#if BSP_WRITETREE
static FILE *gFile = nullptr;
#endif

bool BSPTree::operator()(const BasicRay& ray, Intersect& isect, Mailbox& mailbox, double maxdist)
{
    TraceStack tstack[MAX_BSP_TREE_LEVEL];
    Vector3d rayorigin(ray.GetOrigin());
    Vector3d raydir(ray.GetDirection());
    Vector3d invraydir(Vector3d(1.0) / raydir);
    double rentry, rexit;
    int ignore1, ignore2;
    unsigned int tstackpos = 0;

    if (Box::Intersect(ray, nullptr, bmin, bmax, &rentry, &rexit, &ignore1, &ignore2) == false)
        return false; // no objects hit

    unsigned int inode = 0;

    while(rentry < maxdist)
    {
        // descend into child
        if(nodes[inode].type == Node::Split)
        {
            unsigned int axis = nodes[inode].data;
            unsigned int ileft = nodes[inode].index;
            unsigned int iright = ileft + 1;
            float plane = nodes[inode].plane;
            float rdist = (plane - rayorigin[axis]) * invraydir[axis];

            // decide which child to descend into
            if((rayorigin[axis] > plane) || ((rdist == 0.0f) && (raydir[axis] < 0)))
                std::swap(ileft, iright);

            // determine which child is next
            if((rdist < 0.0f) || (rdist > rexit))
                inode = ileft;
            else if(rdist < rentry)
                inode = iright;
            // if both children are intersected, remember one and continue with the other
            else
            {
                // remember right child
                tstack[tstackpos].inode = iright;
                tstack[tstackpos].rentry = rdist;
                tstack[tstackpos].rexit = rexit;
                tstackpos++;

                // continue with left child
                inode = ileft;
                rexit = rdist;
            }
        }
        else
        {
            // insert objects into mailbox
            switch(nodes[inode].data)
            {
                case Node::Empty:
                    // nothing to do
                    break;
                case Node::SingleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        isect(nodes[inode].index, maxdist);
                    break;
                case Node::DoubleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        isect(nodes[inode].index, maxdist);
                    if(mailbox.insert(nodes[inode].index2) == true)
                        isect(nodes[inode].index2, maxdist);
                    break;
                case Node::ObjectList:
                    for(unsigned int i = nodes[inode].index2, e = i + nodes[inode].index; i < e; i++)
                    {
                        if(mailbox.insert(lists[i]) == true)
                            isect(lists[i], maxdist);
                    }
                    break;
            }

            // see if there is another node to process
            if(tstackpos > 0)
            {
                tstackpos--;
                inode = tstack[tstackpos].inode;
                rentry = tstack[tstackpos].rentry;
                rexit = tstack[tstackpos].rexit;
            }
            // no nodes left, so terminate loop
            else
                break;
        }
    }

    return isect(); // see if any objects were hit
}

bool BSPTree::operator()(const Vector3d& origin, Inside& inside, Mailbox& mailbox, bool earlyExit)
{
    unsigned int tstackpos = 0;
    unsigned int tstack[MAX_BSP_TREE_LEVEL];

    // make sure the origin is within the bounded volume
    if ((origin[X] < bmin[X]) || (origin[Y] < bmin[Y]) || (origin[Z] < bmin[Z]) ||
        (origin[X] > bmax[X]) || (origin[Y] > bmax[Y]) || (origin[Z] > bmax[Z]))
        return false;

    tstack[tstackpos++] = 0;
    while(tstackpos > 0)
    {
        unsigned int inode = tstack[--tstackpos];
        if(nodes[inode].type == Node::Split)
        {
            if(origin[nodes[inode].data] <= nodes[inode].plane)
                tstack[tstackpos++] = nodes[inode].index;
            if(origin[nodes[inode].data] >= nodes[inode].plane)
                tstack[tstackpos++] = nodes[inode].index + 1;
        }
        else
        {
            // insert objects into mailbox
            switch(nodes[inode].data)
            {
                case Node::Empty:
                    // nothing to do
                    break;
                case Node::SingleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        inside(nodes[inode].index);
                    break;
                case Node::DoubleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        inside(nodes[inode].index);
                    if(mailbox.insert(nodes[inode].index2) == true)
                        inside(nodes[inode].index2);
                    break;
                case Node::ObjectList:
                    for(unsigned int i = nodes[inode].index2, e = i + nodes[inode].index; i < e; i++)
                        if(mailbox.insert(lists[i]) == true)
                            inside(lists[i]);
                    break;
            }
            if (earlyExit && inside())
                return true;
        }
    }

    return inside();
}

void BSPTree::build(const Progress& progress, const Objects& objects,
                    unsigned int& totalnodes, unsigned int& splitnodes, unsigned int& objectnodes, unsigned int& emptynodes,
                    unsigned int& maxobjects, float& averageobjects, unsigned int& maxdepth, float& averagedepth,
                    unsigned int& aborts, float& averageaborts, float& averageabortobjects, const UCS2String& inputFile)
{
    MinMaxBoundingBox bbox;

    lastProgressNodeCounter = 0;
    maxObjectsInNode = 0;
    maxTreeDepth = 0;
    maxTreeDepthNodes = 0;
    emptyNodeCounter = 0;
    objectNodeCounter = 0;
    objectsInTreeCounter = 0;
    objectsAtMaxDepthCounter = 0;
    treeDepthCounter = 0;

    progress(0);

    bbox.pmin[X] = BOUND_HUGE;
    bbox.pmin[Y] = BOUND_HUGE;
    bbox.pmin[Z] = BOUND_HUGE;

    bbox.pmax[X] = -BOUND_HUGE;
    bbox.pmax[Y] = -BOUND_HUGE;
    bbox.pmax[Z] = -BOUND_HUGE;

    // allocate memory that is going to be needed for building
    indices.reserve(objects.size() * 4); // can't tell what we need, but we'll start with object count * 4
    indices.resize(objects.size());
    sides.resize(objects.size());
    splits[X].reserve(objects.size() * 4); // two per object at the root, and about as many again further down
    splits[Y].reserve(objects.size() * 4);
    splits[Z].reserve(objects.size() * 4);

#if BSP_WRITEBOUNDS || BSP_READNODES || BSP_WRITETREE
    string tempstr = UCS2toASCIIString(inputFile);
    if (tempstr.empty() == true)
        tempstr = "default";
    string::size_type pos = tempstr.find_last_of('.');
    if (pos != string::npos)
        tempstr.erase(pos);
#endif

#if BSP_WRITEBOUNDS
    FILE *bb = fopen(string(tempstr + ".bounds").c_str(), "w");

    if (bb != nullptr)
        fprintf(bb, "%d\n", objects.size());
#endif

    // find bounding box containing all objects
    for(unsigned int i = 0; i < objects.size(); i++)
    {
        bbox.pmin[X] = min(bbox.pmin[X], objects.GetMin(X, i));
        bbox.pmin[Y] = min(bbox.pmin[Y], objects.GetMin(Y, i));
        bbox.pmin[Z] = min(bbox.pmin[Z], objects.GetMin(Z, i));

        bbox.pmax[X] = max(bbox.pmax[X], objects.GetMax(X, i));
        bbox.pmax[Y] = max(bbox.pmax[Y], objects.GetMax(Y, i));
        bbox.pmax[Z] = max(bbox.pmax[Z], objects.GetMax(Z, i));

        indices[i] = i;

#if BSP_WRITEBOUNDS
        if (bb != nullptr)
            fprintf(bb, "%f %f %f %f %f %f\n",
                    objects.GetMin(X, i), objects.GetMin(Y, i), objects.GetMin(Z, i),
                    objects.GetMax(X, i), objects.GetMax(Y, i), objects.GetMax(Z, i));
#endif
    }

#if BSP_WRITEBOUNDS
    if (bb != nullptr)
    {
        fprintf(bb, "%f %f %f %f %f %f\n",
                bbox.pmin[X], bbox.pmin[Y], bbox.pmin[Z], bbox.pmax[X], bbox.pmax[Y], bbox.pmax[Z]);
        fflush(bb);
        fclose(bb);
    }
#endif

    // remember bounding box for intersection testing
    bmin = Vector3d(bbox.pmin[X], bbox.pmin[Y], bbox.pmin[Z]);
    bmax = Vector3d(bbox.pmax[X], bbox.pmax[Y], bbox.pmax[Z]);

#if BSP_WRITETREE
    gFile = fopen(string(tempstr + ".tree").c_str(), "w");

    if (gFile != nullptr)
    {
        fprintf(gFile, "> %f %f %f %f %f %f\n", bbox.pmin[X], bbox.pmin[Y], bbox.pmin[Z], bbox.pmax[X], bbox.pmax[Y], bbox.pmax[Z]);
        fprintf(gFile, "T %d\n", objects.size());
    }
#endif

    // recursively build BSP tree
    nodes.push_back(Node());

#if BSP_READNODES
    FILE *infile = fopen(string(tempstr + ".nodes").c_str(), "r");
    if (infile == nullptr)
        throw POV_EXCEPTION(kCannotOpenFileErr, "Cannot open BSP nodes file (BSP_READNODES == true, tree generation disabled)");
    try
    {
        ValidateBounds(infile, objects);
    }
    catch(pov_base::Exception& e)
    {
#if BSP_WRITETREE
        if (gFile != nullptr)
            fclose (gFile);
#endif
        if ((e.codevalid() != false) && (e.code() == kFileDataErr))
        {
            int line = 0;
            char str[1024];
            long pos = ftell(infile);
            fseek(infile, 0, SEEK_SET);
            while (fgets(str, sizeof(str) - 1, infile) != nullptr)
            {
                line++;
                if (ftell(infile) >= pos)
                {
                    fclose (infile);
                    sprintf (str, "%s.nodes line %d: %s", tempstr.c_str(), line, e.what());
                    throw POV_EXCEPTION(e.code(), str);
                }
            }
        }
        fclose (infile);
        throw;
    }
    ReadRecursive(progress, infile, 0, 0, objects.size() - 1);
    fclose(infile);
#else
    // Create the splits of all objects and sort them, once. BuildRecursive hands every child node
    // the splits of its objects in the same order, so no node ever needs to sort again.
    size_t splitbegin[3];
    size_t splitend[3];

    for(unsigned int axis = 0; axis < 3; axis++)
    {
        for(unsigned int i = 0; i < objects.size(); i++)
        {
            float omin = objects.GetMin(axis, i);
            float omax = objects.GetMax(axis, i);

            // Far from the origin single precision cannot hold the tolerance. There the
            // next representable number is taken instead, so that every object reaches
            // beyond its own bounds and none is thinner than nothing. Every object then
            // overlaps the cell of the root node, and of each node it is put into.
            float smin = min(omin - BSP_TOLERANCE, nextafterf(omin, float(-BOUND_HUGE)));
            float smax = max(omax + BSP_TOLERANCE, nextafterf(omax, float(BOUND_HUGE)));

            splits[axis].push_back(Split(Split::Min, i, smin));
            splits[axis].push_back(Split(Split::Max, i, smax));
        }

        sort(splits[axis].begin(), splits[axis].end());

        splitbegin[axis] = 0;
        splitend[axis] = splits[axis].size();
    }

    // Unless the user sets a maximum depth, let it follow the number of objects. A tree that
    // divides its objects evenly needs log2(objects) levels; the factor leaves room for the
    // uneven divisions a good tree makes, and for cutting off empty space.
    depthLimit = maxDepth;
    if(depthLimit == 0)
    {
        float levels = AUTO_DEPTH_BASE + AUTO_DEPTH_FACTOR * (log(float(max(objects.size(), 1u))) / log(2.0f));

        depthLimit = min((unsigned int) MAX_BSP_TREE_LEVEL, (unsigned int) ceil(levels));
    }

    BuildRecursive(progress, 0, 0, (unsigned int) indices.size(), splitbegin, splitend, bbox, depthLimit,
                   double(MAX_OBJECT_REFS) * double(indices.size()));
#endif

#if BSP_WRITETREE
    if (gFile != nullptr)
    {
        fflush(gFile);
        fclose(gFile);
    }
#endif

    // memory was only needed for building
    // (swap rather than clear, as clear does not release the allocation)
    vector<Split>().swap(splits[X]);
    vector<Split>().swap(splits[Y]);
    vector<Split>().swap(splits[Z]);
    vector<unsigned char>().swap(sides);

    progress((unsigned int) nodes.size());

    unsigned int nodesoftypeobject = emptyNodeCounter + objectNodeCounter; // number of terminal nodes

    totalnodes = (unsigned int) nodes.size();
    splitnodes = totalnodes - nodesoftypeobject;
    objectnodes = objectNodeCounter;
    emptynodes = emptyNodeCounter;
    maxobjects = maxObjectsInNode;
    averageobjects = float(double(objectsInTreeCounter) / double(nodesoftypeobject));
    maxdepth = maxTreeDepth;
    averagedepth = float(double(treeDepthCounter) / double(nodesoftypeobject));
    aborts = maxTreeDepthNodes;
    if(aborts > 0)
    {
        averageaborts = float(double(aborts) / double(nodesoftypeobject));
        averageabortobjects = float(double(objectsAtMaxDepthCounter) / double(aborts));
    }
    else
    {
        averageaborts = 0.0f;
        averageabortobjects = 0.0f;
    }

    // free up unused allocation in lists and nodes
    vector<unsigned int> tmplists;
    tmplists.swap(lists);
    lists = tmplists;

    vector<Node> tmpnodes;
    tmpnodes.swap(nodes);
    nodes = tmpnodes;

    vector<unsigned int>().swap(indices);
}

void BSPTree::clear()
{
    nodes.clear();
    lists.clear();
}

// Build the subtree of a node.
//
// The node's objects are indices[indexbegin..indexend), in ascending order. For each axis,
// splits[axis][splitbegin[axis]..splitend[axis]) holds the splits (the minimum and the maximum
// side) of the node's objects, sorted. Every object of the node overlaps the node's cell on all
// three axes: the splits are padded, and an object is only put into a child it reaches into.
//
// budget is the number of references to objects the subtree may hold. Splitting a node puts
// the objects that cross the plane into both children; a plane is only a candidate if the node
// can afford that, and the children share the node's budget in proportion to their objects.
// Together with the depth limit this bounds the tree where objects overlap heavily: there the
// cost function alone keeps finding a split worth making, down to cells that no ray is likely
// to visit, and the tree outgrows the scene by orders of magnitude.
//
// The node's ranges are consumed: the left child's lists are formed in place and the right
// child's lists are pushed onto the ends of the vectors, which thus work as stacks.
void BSPTree::BuildRecursive(const Progress& progress, unsigned int inode, unsigned int indexbegin, unsigned int indexend, const size_t *splitbegin, const size_t *splitend, MinMaxBoundingBox& cell, unsigned int maxlevel, double budget)
{
    maxTreeDepth = max(maxTreeDepth, depthLimit - maxlevel);

    if((nodes.size() - lastProgressNodeCounter) > NODE_PROGRESS_INTERVAL)
    {
        lastProgressNodeCounter = (unsigned int) nodes.size();
        progress(lastProgressNodeCounter);
    }

#if BSP_WRITETREE
    if (gFile != nullptr)
        fprintf(gFile, "%*s", (depthLimit - maxlevel) * 2, "");
#endif

    unsigned int cnt = indexend - indexbegin; // number of objects

    // stop if there are no more objects
    if(cnt == 0)
    {
#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "*\n");
#endif

        nodes[inode].type = Node::Object;
        nodes[inode].data = Node::Empty;
        nodes[inode].index = 0;

        emptyNodeCounter++;
        treeDepthCounter += (depthLimit - maxlevel);
        return;
    }

    // stop if maximum split recursion level reached or we only have one object
    if((maxlevel == 0) || (cnt == 1))
    {
        SetObjectNode(inode, indexbegin, indexend);

        if(maxlevel == 0)
        {
            maxTreeDepthNodes++;
            objectsAtMaxDepthCounter += cnt;
        }
        treeDepthCounter += (depthLimit - maxlevel);
        return;
    }

    unsigned int bestaxis = Node::NoAxis;
    size_t bestsplit = 0;

    // baseAccessCost is TK1 in Eric's article
    // objectIsectCost is TP in Eric's article
    // childAccessCost is TK3 in Eric's article

    // set bestcost to estimated time for processing unsplit node
    float bestcost = baseAccessCost + (cnt * objectIsectCost);

    // find best split axis and plane
    {
        float cellsize[5];

        cellsize[X] = cellsize[X + 3] = cell.pmax[X] - cell.pmin[X];
        cellsize[Y] = cellsize[Y + 3] = cell.pmax[Y] - cell.pmin[Y];
        cellsize[Z] =                   cell.pmax[Z] - cell.pmin[Z];

        // enh is node hit expectance
        float enh = cellsize[X] * cellsize[Y] + cellsize[X] * cellsize[Z] + cellsize[Y] * cellsize[Z];
        float enhinv = 1.0f / enh;

        // try every axis
        for(unsigned int axis = 0; axis < 3; axis++)
        {
            unsigned int pa = 0; // objects only in left side
            unsigned int pb = cnt; // objects only in right side
            unsigned int pab = 0; // objects in both
            float bmin = cell.pmin[axis];
            float bmax = cell.pmax[axis];

            // eph is plane hit expectance
            float eph = cellsize[axis + 1] * cellsize[axis + 2];

            // cph is plane hit relative chance (eph / enh)
            float cph = eph * enhinv;

            // relmul is used to calculate 'r' given the offset into the node
            float relmul = 1.0f / cellsize[axis];

            // chmul is used to calculate cah and cbh once we know r
            float chmul = cellsize[axis] * (cellsize[axis + 1] + cellsize[axis + 2]) * enhinv;

            // constcost is TK1 + TK2 + (1 + CPH) * TK3 in Eric's article
            float constcost = baseAccessCost + ((1.0f + cph) * childAccessCost);

            // since cph/2 is used in the main cost calculation we do the division here to avoid
            // doing it multiple times in the below loop.
            cph *= 0.5;

            const Split *s = splits[axis].data();
            size_t i = splitbegin[axis];
            size_t e = splitend[axis];

            // Every object of the node overlaps the cell, so all splits up to the near side of
            // the cell are minimum sides: these objects are in the cell from its near side on.
            // NB each is counted once. The previous implementation counted an object that began
            // before the cell twice, which made every split look dearer than it is and so held
            // the tree back; the limits on depth and on references now do that deliberately.
            for(; (i < e) && (s[i].plane <= bmin); i++)
            {
                pab++;
                pb--;
            }

            // the splits inside the cell; none beyond the far side of the cell can be a candidate
            for(; (i < e) && (s[i].plane < bmax); i++)
            {
                float plane = s[i].plane;

                if(s[i].se == Split::Max) // leaving object
                {
                    pa++;
                    pab--;
                }

                float r = (plane - cell.pmin[axis]) * relmul; // range 0.0 (close boundary) to 1.0 (far boundary)
                float cah = r * chmul;                        // chance of 'a' hit
                float cbh = (1.0f - r) * chmul;               // chance of 'b' hit

                // cost function as presented in Ray Tracing News Vol. 17 No. 1 by Eric Haines [trf]
                // NB cph has been pre-divided by 2 and missChance has had 1.0 added to it.
                float cost = constcost + (objectIsectCost * (pab + (cph  * ((missChance * pa) + (missChance * pb))) + (cah * pa) + (cbh * pb)));

                // the node must be able to afford the objects that go into both children
                if((cost < bestcost) && ((double(cnt) + double(pab)) <= budget))
                {
                    bestcost = cost;
                    bestsplit = i;
                    bestaxis = axis;
                }

                if(s[i].se == Split::Min) // entering object
                {
                    pab++;
                    pb--;
                }
            }
        }
    }

    if(bestaxis == Node::NoAxis) // no better split found, so stop at this node
    {
        SetObjectNode(inode, indexbegin, indexend);

        treeDepthCounter += (depthLimit - maxlevel);
    }
    else // better split found, so create child nodes
    {
        unsigned int ichild = (unsigned int) nodes.size(); // child node position
        float bestplane = splits[bestaxis][bestsplit].plane;
        float ptemp = 0.0f;

        // create child nodes
        nodes.push_back(Node());
        nodes.push_back(Node());

        // set current node
        nodes[inode].type = Node::Split;
        nodes[inode].data = bestaxis;
        nodes[inode].index = ichild;
        nodes[inode].plane = bestplane;

        // if the best split is at the maximum side, the split goes
        // into the left child, otherwise it goes into the right side
        // and thus the mid-point for sorting has to be moved [trf]
        if(splits[bestaxis][bestsplit].se == Split::Max)
            bestsplit++;

        // Find the side of each object from where its splits are: the splits before the mid-point
        // belong to the left child, the others to the right child.
        //
        // The mid-point goes between the maximum sides and the minimum sides at the split plane
        // (in sorted order the maximum sides come first). An object that ends at the plane thus
        // goes into the left child only and one that starts there into the right child only,
        // whichever of them the best split happened to be found at.
        {
            const Split *s = splits[bestaxis].data();

            while((bestsplit < splitend[bestaxis]) && (s[bestsplit].plane == bestplane) && (s[bestsplit].se == Split::Max))
                bestsplit++;
            while((bestsplit > splitbegin[bestaxis]) && (s[bestsplit - 1].plane == bestplane) && (s[bestsplit - 1].se == Split::Min))
                bestsplit--;

            for(unsigned int i = indexbegin; i < indexend; i++)
                sides[indices[i]] = 0;
            for(size_t i = splitbegin[bestaxis]; i < bestsplit; i++)
                sides[s[i].index] |= InLeft;
            for(size_t i = bestsplit, e = splitend[bestaxis]; i < e; i++)
                sides[s[i].index] |= InRight;
        }

#if BSP_WRITETREE
        if (gFile != nullptr)
        {
            fprintf(gFile, "| %c = %g ", (int)('x' + bestaxis), bestplane);
            fprintf(gFile, "[%g,%g,%g -> %g,%g,%g]\n",
                    cell.pmin[0], cell.pmin[1], cell.pmin[2],
                    cell.pmax[0], cell.pmax[1], cell.pmax[2]);
        }
#endif

        // Divide the objects: the left child's list replaces this node's list in place, the right
        // child's list goes onto the end. Both stay in ascending order.
        // NB push_back may move the vector, so no pointers or iterators are kept here.
        unsigned int leftend = indexbegin;
        unsigned int rightbegin = (unsigned int) indices.size();
        for(unsigned int i = indexbegin; i < indexend; i++)
        {
            unsigned int index = indices[i];
            unsigned int side = sides[index];

            if((side & InRight) != 0)
                indices.push_back(index);
            if((side & InLeft) != 0)
                indices[leftend++] = index;
        }
        unsigned int rightend = (unsigned int) indices.size();

        // Divide the splits of each axis the same way. A list that is filtered stays sorted.
        size_t leftsplitend[3];
        size_t rightsplitbegin[3];
        size_t rightsplitend[3];

        for(unsigned int axis = 0; axis < 3; axis++)
        {
            vector<Split>& sp = splits[axis];
            size_t lend = splitbegin[axis];

            rightsplitbegin[axis] = sp.size();
            for(size_t i = splitbegin[axis], e = splitend[axis]; i < e; i++)
            {
                Split s = sp[i];
                unsigned int side = sides[s.index];

                if((side & InRight) != 0)
                    sp.push_back(s);
                if((side & InLeft) != 0)
                    sp[lend++] = s;
            }
            leftsplitend[axis] = lend;
            rightsplitend[axis] = sp.size();
        }

        // the children share the budget in proportion to their objects
        double leftcount = double(leftend - indexbegin);
        double rightcount = double(rightend - rightbegin);
        double leftbudget = budget * (leftcount / (leftcount + rightcount));
        double rightbudget = budget - leftbudget;

        // split left cell
        ptemp = cell.pmax[bestaxis];
        cell.pmax[bestaxis] = bestplane;
        BuildRecursive(progress, ichild, indexbegin, leftend, splitbegin, leftsplitend, cell, maxlevel - 1, leftbudget);
        cell.pmax[bestaxis] = ptemp;

        // split right cell
        ptemp = cell.pmin[bestaxis];
        cell.pmin[bestaxis] = bestplane;
        BuildRecursive(progress, ichild + 1, rightbegin, rightend, rightsplitbegin, rightsplitend, cell, maxlevel - 1, rightbudget);
        cell.pmin[bestaxis] = ptemp;

        // the efficiency of this code depends on the assumption that resize() does not
        // de-allocate memory when truncating a vector.
        indices.resize(rightbegin);
        splits[X].resize(rightsplitbegin[X]);
        splits[Y].resize(rightsplitbegin[Y]);
        splits[Z].resize(rightsplitbegin[Z]);
    }
}

void BSPTree::SetObjectNode(unsigned int inode, unsigned int indexbegin, unsigned int indexend)
{
    unsigned int count = indexend - indexbegin;

#if BSP_WRITETREE
    if (gFile != nullptr)
    {
        fprintf(gFile, "# (%d) ", count);
        for(unsigned int i = indexbegin; i < indexend; i++)
            fprintf(gFile, " %d", indices[i]);
        fprintf(gFile, "\n");
    }
#endif

    objectNodeCounter++;

    // single object
    if(count == 1)
    {
        nodes[inode].type = Node::Object;
        nodes[inode].data = Node::SingleObject;
        nodes[inode].index = indices[indexbegin];

        maxObjectsInNode = max(maxObjectsInNode, (unsigned int)1);
        objectsInTreeCounter += 1;
    }
    // double object
    else if(count == 2)
    {
        nodes[inode].type = Node::Object;
        nodes[inode].data = Node::DoubleObject;
        nodes[inode].index = indices[indexbegin];
        nodes[inode].index2 = indices[indexbegin + 1];

        maxObjectsInNode = max(maxObjectsInNode, (unsigned int)2);
        objectsInTreeCounter += 2;
    }
    // object list
    else
    {
        unsigned int s((unsigned int) lists.size());

        nodes[inode].type = Node::Object;
        nodes[inode].data = Node::ObjectList;
        nodes[inode].index = count; // length of list
        nodes[inode].index2 = s; // list offset

        // Note: It is actually *much* faster with the Microsoft STL for large trees to not call lists.reserve() here! [cjc] Need to check this for other STL implementations... [trf]
        // lists.reserve(s + c);

        // Note: This could first search for an already existing sequence of the same objects
        // and then adjust the value of index2 accordingly, which would reduce memory consumption [trf]
        lists.insert(lists.end(), indices.begin() + indexbegin, indices.begin() + indexend);

        maxObjectsInNode = max(maxObjectsInNode, count);
        objectsInTreeCounter += count;
    }
}

char *BSPTree::GetLine(char *str, int len, FILE *infile)
{
    char *s;

    while ((s = fgets(str, len, infile)) != nullptr)
    {
        while(isspace(*s))
            s++;
        if(*s == '\0')
            continue;
        if(*s != '/')
            break;
        if(*++s != '/')
            throw POV_EXCEPTION(kFileDataErr, "Invalid character in node file");
    }
    if (s == nullptr)
        throw POV_EXCEPTION(kFileDataErr, "Unexpected EOF in node file");
    return s;
}

void BSPTree::ValidateBounds(FILE *infile, const Objects& objects)
{
    int count;
    char str[1024];

    if(sscanf(GetLine(str, sizeof(str), infile), "%d\n", &count) != 1)
        throw POV_EXCEPTION(kFileDataErr, "Expected count of objects at start of node file");
    if(count != objects.size())
        throw POV_EXCEPTION(kFileDataErr, "Object count in node file does not match parsed file");
    for(unsigned int i = 0; i < objects.size(); i++)
    {
        // since runtime libraries use double internally when dealing with float
        // types, we scan in and compare as double rather than float to avoid
        // additional float->double->float conversions, which make comparison
        // less precise.
        double llx1, lly1, llz1, urx1, ury1, urz1;
        if (sscanf(GetLine(str, sizeof(str), infile), "%lf %lf %lf %lf %lf %lf\n", &llx1, &lly1, &llz1, &urx1, &ury1, &urz1) != 6)
            throw POV_EXCEPTION(kFileDataErr, "Failed to parse bounds line in node file");

        double llx2, lly2, llz2, urx2, ury2, urz2;
        llx2 = objects.GetMin(X, i);
        lly2 = objects.GetMin(Y, i);
        llz2 = objects.GetMin(Z, i);
        urx2 = objects.GetMax(X, i);
        ury2 = objects.GetMax(Y, i);
        urz2 = objects.GetMax(Z, i);

        if ((fabs (llx1 - llx2) > 0.00001) ||
            (fabs (lly1 - lly2) > 0.00001) ||
            (fabs (llz1 - llz2) > 0.00001) ||
            (fabs (urx1 - urx2) > 0.00001) ||
            (fabs (ury1 - ury2) > 0.00001) ||
            (fabs (urz1 - urz2) > 0.00001))
            throw POV_EXCEPTION(kFileDataErr, "Node file bounds do not match that of parsed file");
    }
    GetLine(str, sizeof(str), infile);
    if (*GetLine(str, sizeof(str), infile) != '-')
        throw POV_EXCEPTION(kFileDataErr, "Invalid separator line in node file");
}

void BSPTree::ReadRecursive(const Progress& progress, FILE *infile, unsigned int inode, unsigned int level, unsigned int maxIndex)
{
    if (level == MAX_BSP_TREE_LEVEL)
        throw POV_EXCEPTION(kFileDataErr, "Depth in node file exceeded MAX_BSP_TREE_LEVEL");

    if((nodes.size() - lastProgressNodeCounter) > NODE_PROGRESS_INTERVAL)
    {
        lastProgressNodeCounter = (unsigned int) nodes.size();
        progress(lastProgressNodeCounter);
    }

    maxTreeDepth = max(maxTreeDepth, level);
    int c = fgetc(infile); // read node type

    if(c == '|') // split node
    {
        unsigned int ichild = (unsigned int) nodes.size(); // child node position
        unsigned int bestaxis = 0;
        float bestplane = 0.0f;

        if(fscanf(infile, " %u %f\n", &bestaxis, &bestplane) != 2) // read axis and plane
            throw POV_EXCEPTION(kFileDataErr, "Expected axis and plane whilst reading node file");

#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "%*s| %c = %g\n", level * 2, "", 'x' + bestaxis, bestplane);
#endif

        // create child nodes
        nodes.push_back(Node());
        nodes.push_back(Node());

        // set current node
        nodes[inode].type = Node::Split;
        nodes[inode].data = bestaxis;
        nodes[inode].index = ichild;
        nodes[inode].plane = bestplane;

        // left cell
        ReadRecursive(progress, infile, ichild, level + 1, maxIndex);

        // right cell
        ReadRecursive(progress, infile, ichild + 1, level + 1, maxIndex);
    }
    else if(c == '#') // object node
    {
        unsigned int cnt = 0;

        if(fscanf(infile, " %u", &cnt) != 1) // read number of objects
            throw POV_EXCEPTION(kFileDataErr, "Expected number of objects whilst reading node file");

        vector<unsigned int> ind(cnt);

        treeDepthCounter += level;

        if (cnt == 0)
        {
#if BSP_WRITETREE
            if (gFile != nullptr)
                fprintf(gFile, "%*s*\n", level * 2, "");
#endif
            nodes[inode].type = Node::Object;
            nodes[inode].data = Node::Empty;
            nodes[inode].index = 0;
            emptyNodeCounter++;
            fscanf(infile, "\n");
            return;
        }

        if(level == MAX_BSP_TREE_LEVEL - 1)
        {
            maxTreeDepthNodes++;
            objectsAtMaxDepthCounter += cnt;
        }

        for(unsigned int i = 0; i < cnt; i++)
        {
            if(fscanf(infile, " %u", &ind[i]) != 1) // read object index
                throw POV_EXCEPTION(kFileDataErr, "Expected object index whilst reading node file");
            if(ind[i] > maxIndex)
                throw POV_EXCEPTION(kFileDataErr, "Invalid object index in node file");
        }

        fscanf(infile, "\n");

#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "%*s", level * 2, "");
#endif

        SetObjectNode(inode, 0, (unsigned int) ind.size());
    }
    else
    {
        throw POV_EXCEPTION(kFileDataErr, "Unexpected character in node file");
    }
}


BSPIntersectFunctor::BSPIntersectFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t) :
    found(false),
    bestisect(bi),
    ray(r),
    objects(objs),
    traceThreadData(t)
{
    Vector3d tmp(1.0 / ray.GetDirection()[X], 1.0 / ray.GetDirection()[Y], 1.0 /ray.GetDirection()[Z]);
    origin = BBoxVector3d(ray.Origin);
    invdir = BBoxVector3d(tmp);
    variant = (BBoxDirection)((int(invdir[X] < 0.0) << 2) | (int(invdir[Y] < 0.0) << 1) | int(invdir[Z] < 0.0));
}

bool BSPIntersectFunctor::operator()(unsigned int index, double& maxdist)
{
    ObjectPtr object = objects[index];
    Intersection isect;

    if(Find_Intersection(&isect, object, ray, variant, origin, invdir, traceThreadData) && (isect.Depth <= maxdist))
    {
        if(isect.Depth < bestisect.Depth)
        {
            bestisect = isect;
            found = true;
            maxdist = bestisect.Depth;
        }
    }

    return found;
}

bool BSPIntersectFunctor::operator()() const
{
    return found;
}


BSPIntersectCondFunctor::BSPIntersectCondFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t,
                                                 const RayObjectCondition& prec, const RayObjectCondition& postc) :
    found(false),
    bestisect(bi),
    ray(r),
    objects(objs),
    traceThreadData(t),
    precondition(prec),
    postcondition(postc)
{
    Vector3d tmp(1.0 / ray.GetDirection()[X], 1.0 / ray.GetDirection()[Y], 1.0 /ray.GetDirection()[Z]);
    origin = BBoxVector3d(ray.Origin);
    invdir = BBoxVector3d(tmp);
    variant = (BBoxDirection)((int(invdir[X] < 0.0) << 2) | (int(invdir[Y] < 0.0) << 1) | int(invdir[Z] < 0.0));
}

bool BSPIntersectCondFunctor::operator()(unsigned int index, double& maxdist)
{
    ObjectPtr object = objects[index];

    if(precondition(ray, object, 0.0) == true)
    {
        Intersection isect;

        if(Find_Intersection(&isect, object, ray, variant, origin, invdir, postcondition, traceThreadData) && (isect.Depth <= maxdist))
        {
            if(isect.Depth < bestisect.Depth)
            {
                bestisect = isect;
                found = true;
                maxdist = bestisect.Depth;
            }
        }
    }

    return found;
}

bool BSPIntersectCondFunctor::operator()() const
{
    return found;
}


BSPInsideCondFunctor::BSPInsideCondFunctor(Vector3d o, vector<ObjectPtr>& objs, TraceThreadData *t,
                                           const PointObjectCondition& prec, const PointObjectCondition& postc) :
    found(false),
    origin(o),
    objects(objs),
    precondition(prec),
    postcondition(postc),
    threadData(t)
{
}

bool BSPInsideCondFunctor::operator()(unsigned int index)
{
    ObjectPtr object = objects[index];
    if(precondition(origin, object))
        if(Inside_BBox(origin, object->BBox) && object->Inside(origin, threadData))
            if(postcondition(origin, object))
                found = true;
    return found;
}

bool BSPInsideCondFunctor::operator()() const
{
    return found;
}

}
