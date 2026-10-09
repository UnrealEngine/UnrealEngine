// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Voxel/Prolongation.h"
#include "JOULE/Core/JouleConfig.h"

#include "HAL/Platform.h"

#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline const FJOULEConfig& BuildConfig(const FMesh& Mesh)
	{
		if (!Mesh.Field.Build)
		{
			JOULE_LOG(Warning, Config, "No build on this mesh (%d verts, %d faces) -- falling back to the global settings", Mesh.NumVerts(), Mesh.NumFaces());
			return GetSettings();
		}

		return Mesh.Field.Build->Config;
	}

	struct FFieldLattice
	{
		static uint64 CellKey(int32 Depth, int32 X, int32 Y, int32 Z)
		{
			return (static_cast<uint64>(Depth) << 60) ^ (static_cast<uint64>(X) << 40)
			     ^ (static_cast<uint64>(Y) << 20) ^ static_cast<uint64>(Z);
		}

		static int32 LeafAtFineCell(const std::unordered_map<uint64, int32>& InCellLeaf, int32 FineDepth, int32 X, int32 Y, int32 Z)
		{
			if (X < 0 || Y < 0 || Z < 0 || X >= (1 << FineDepth) || Y >= (1 << FineDepth) || Z >= (1 << FineDepth))
			{
				return -1;
			}

			for (int32 Depth = FineDepth; Depth >= 0; --Depth)
			{
				const int32 Shift = FineDepth - Depth;
				const auto Found = InCellLeaf.find(CellKey(Depth, X >> Shift, Y >> Shift, Z >> Shift));
				if (Found != InCellLeaf.end())
				{
					return Found->second;
				}
			}

			return -1;
		}

		int32 LeafAtFineCell(int32 FineDepth, int32 X, int32 Y, int32 Z) const
		{
			return LeafAtFineCell(CellLeaf, FineDepth, X, Y, Z);
		}

		/** Grid frame (the padded-bbox fit the uniform grid used; global for the whole solve). */
		Vec3 PMin    = Vec3::Zero();
		double Scale = 0.0;
		int32 Res    = 0;

		/** Root box width = Res / Scale. */
		double RootWidth = 0.0;

		/** Number of leaves in the refined tree. */
		int32 NumLeaves = 0;

		/** Deepest leaf depth. The integer corner lattice may go deeper (cuts; see FineDepth). */
		int32 DeepestLeaf = 0;

		/** One {Depth, Ix, Iy, Iz} per leaf, in build (DFS) order. */
		std::vector<std::array<int32, 4>> Leaves;

		/** (Depth, cell) -> leaf index point location, keyed by CellKey. */
		std::unordered_map<uint64, int32> CellLeaf;

		/** Adaptive knobs the tree was refined with, RAW from settings (GetOrBuildLattice staleness key). */
		double Tau         = 0.0;
		double ErrFloor    = 0.0;
		double NormDeg     = 0.0;
		int32 Patience     = 0;
		int32 MaxDepthKnob = 0;
		int32 MinTri       = 0;
		int32 ForceDepth   = -1;
		int32 SampleTotal  = -1;
		bool bBalanced     = false;

		/** Map-residual refine requests baked into this skeleton (staleness key like the knobs). */
		int32 RefineCount = 0;
	};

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

	int32 RefineOnMapResidual(const FBuildContext& Ctx, FMesh& Mesh, const MatX& V);

	const FFieldLattice& GetOrBuildLattice(FMesh& Mesh);

	FAdaptiveGrid BuildAdaptiveGrid(FMesh& Mesh);
}
