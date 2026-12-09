// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/Prolongation.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FFieldLattice;
	class FFieldTopology;
	struct FMesh;

	struct FAdaptiveGrid
	{
		/** Grid frame origin (the padded-bbox min the lattice was fit in). */
		Vec3 PMin = Vec3::Zero();

		/** s_global = Res / padded-extent (same as the uniform grid). */
		double Scale = 0.0;

		/** Corner-slot DOFs (CornerIdx/VDof range). */
		int32 NumSlots = 0;

		/** Real master DOFs (the field U dimension). */
		int32 NumMasters = 0;

		/** NumSlots -> NumMasters (identity iff the tree is fully conforming). */
		FProlongation Prolong;

		/** NumVerts x 3 per-vertex fractional coord in its leaf. */
		MatX FracVert;

		/** NumVerts x 8 corner slots of the leaf the vertex READS (VoxOverride-aware). */
		MatXi VDof;

		/** Vertex insulation */
		std::vector<char> VertLive;

		/** Leaf ids boxed out for off-grid tears (viz: drawn as insulation, field undefined inside). */
		std::vector<int32> InsulatedLeaves;

		/** NumElems x 8 corner slots of the leaf the element's quadrature point is in. */
		MatXi CornerIdx;

		/** NumElems per-elem 3x8 field-gradient op (global-logical). */
		Mat38Vec GMat;

		/** NumElems x 3 unit rest normal of the element's triangle. */
		MatX Nu;

		/** NumElems: the surface area this element represents. */
		VecX Area;

		/** NumElems: global 1/s^2. */
		VecX R;

		/** NumSlots x 3 world position of each corner slot (validation: linear reproduction). */
		MatX SlotPos;

		/** NumMasters x 3 world position of each master. */
		MatX MasterPos;

		/**
		 * TEMP (cut-decoupling study): leaf -> its 8 corner SLOT ids, local order a*4+b*2+c. Two leaves
		 * meeting at a position with DIFFERENT slot ids there is exactly what "the cut decoupled these
		 * DOFs" means, so the viz needs this mapping. Remove with the study.
		 */
		MatXi LeafCorner;

		/** NumLeaves x 6 world box lo(0..2)/hi(3..5) per leaf (viz voxel-grid overlay). */
		MatX LeafBox;

		/** NumLeaves: octree depth per leaf. */
		VecXi LeafDepth;

		/** NumLeaves x 3 INTEGER octree cell coords at that leaf's depth. */
		MatXi LeafI;

		/** Elements */
		int32 NumElems = 0;
		VecXi ElemTri;

		/** NumElems x 3 WORLD position of each quadrature point (viz: actual samples). */
		MatX ElemPos;

		/** Elements before this index sit on the surface, the rest are volume samples */
		int32 SurfaceElemCount = 0;

		/** NumElems x 3 fractional position of the element in its leaf */
		MatX ElemFrac;

		/** NumElems x 3 barycentrics of the element on its triangle */
		MatX ElemBary;

		/** Max depth*/
		int32 LatticeDepth = 0;
	};

	/** Bind the mesh and its cut decisions to the skeleton: corner slots, prolongation, quadrature and element operators */
	FAdaptiveGrid BuildAdaptiveGrid(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology, const FFieldLattice& Skeleton);
}
