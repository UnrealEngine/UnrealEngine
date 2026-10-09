// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FJouleCache;
	struct FFieldLattice;

	static constexpr double GStiffnessCapRatio = 1e4;
	
	struct FEdge
	{
		int32 U = -1;
		int32 V = -1;

		friend bool operator<(const FEdge& A, const FEdge& B)
		{
			return A.U != B.U ? A.U < B.U : A.V < B.V;
		}

		friend bool operator==(const FEdge& A, const FEdge& B)
		{
			return A.U == B.U && A.V == B.V;
		}
	};

	inline uint64 PackUndirectedEdge(int32 A, int32 B)
	{
		return (static_cast<uint64>(std::min(A, B)) << 32) | static_cast<uint32>(std::max(A, B));
	}

	inline int32 UnpackEdgeLo(uint64 Key)
	{
		return static_cast<int32>(Key >> 32);
	}

	inline int32 UnpackEdgeHi(uint64 Key)
	{
		return static_cast<int32>(Key & 0xFFFFFFFFu);
	}

	enum class EFieldInvalidate : uint8
	{
		CutsChanged,
		CutsWithRefine,
		GridRefined,
		MeshDerived,
		TopologyChanged,
		UvChanged,
		SnapshotRestored,
	};

	struct FFieldState
	{
		/** Drop the derived field state */
		void Invalidate(EFieldInvalidate Reason);

		/** Voxel resolution
		 *  TODO: REMOVE!*/
		int32 Res = 4;

		/** Decoupled grid faces */
		FCutSet Cuts;

		/** All mesh-space (non-grid) cuts */
		std::vector<std::array<Vec3, 2>> OffGridCutSegments;

		/** The coarse mesh's boundary edges right after RepairAndReduce */
		std::vector<std::array<Vec3, 2>> SourceBoundaryEdges;

		/** Vertex -> voxel ijk (per-vertex grid snap) */
		std::map<int32, std::array<int32, 3>> VoxOverride;

		/** Active blend-schedule K */
		double SchedBlend = -1.0;

		/** Active spring coefficient, negative until a solve installs one */
		double SpringMu = -1.0;

		/** Volumetric terms currently target the map's own frame rather than a conformal one */
		bool bExtension = false;

		/** If true, inherits parent grid */
		bool bGridFrozen = false;
		
		Vec3 GridPMin = Vec3::Zero();
		
		double GridScale = 0.0;

		/** All leaves */
		std::vector<std::array<int32, 4>> Leaves;

		Vec3 LeavesPMin = Vec3::Zero();
		double LeavesScale = 0.0;
		int32 LeavesRes = 0;

		double LeavesArea = -1.0;
		double LeavesTau = -1.0;
		double LeavesFloor = -1.0;
		double LeavesNormDeg = -1.0;
		int32 LeavesPatience = -1;
		int32 LeavesMaxDepth = -1;
		int32 LeavesMinTri = -1;
		int32 LeavesForceDepth = -2;
		int32 LeavesSampleTotal = -1;
		int32 LeavesRefineCount = -1;
		bool bLeavesBalanced = false;

		/** Map-residual based refinement cells */
		std::vector<std::array<int32, 4>> RefineCells;

		/** Refinement attempts consumed this solve (capped by RefineMaxRounds) */
		int32 RefineRounds = 0;

		/** Per-triangle symmetric Dirichlet the moment the field went live */
		VecX RefSD;

		/** The structural lattice, without bindings */
		std::shared_ptr<const FFieldLattice> Lattice;

		/** Lazy fit, rebuilt on invalidations */
		std::shared_ptr<FJouleCache> Cache;

		/** Carried U, co-developed with field */
		MatX UState;

		/** Shared context */
		const FBuildContext* Build = nullptr;
	};

	struct FMesh
	{
		/** NumVerts x 3 rest positions (define the voxel grid) */
		MatX VRest;

		/** NumVerts x 2 UV being optimized */
		MatX V;

		/** NumFaces x 3 triangles */
		MatXi F;

		/** Provenance of duplicated verts */
		VecXi Origin;

		/** Directed edge -> incident */
		std::map<FEdge, int32> Edge2Tri;

		/** Per-vertex boundary flag */
		std::vector<char> BoundaryVert;

		struct FVertexNeighbors
		{
			/** NumVerts + 1 range offsets into Data */
			std::vector<int32> Start;

			/** Concatenated sorted-unique neighbour ids */
			std::vector<int32> Data;

			struct FRange
			{
				const int32* RangeBegin;
				const int32* RangeEnd;
				const int32* begin() const { return RangeBegin; }
				const int32* end() const { return RangeEnd; }
			};

			FRange operator[](int32 Vert) const
			{
				return {Data.data() + Start[Vert], Data.data() + Start[Vert + 1]};
			}
		};

		/** The packed adjacency itself */
		FVertexNeighbors VNeighbor;

		/** Pinned DOFs (remove null space) */
		std::set<int32> FixedVerts{0};

		/** If true, conditions the features used in SD-terms */
		bool bConditionFeatures = false;

		/** Rest features for SD-terms */
		VecX TriArea;
		VecX TriAreaSq;
		VecX E0SqLen;
		VecX E1SqLen;
		VecX E0DotE1;

		/** Area weights, sum to 1 */
		VecX TriWeight;

		/** Total rest area */
		double SurfaceArea = 0.0;

		/** JOULE field state */
		FFieldState Field;

		/** Vertex count */
		int32 NumVerts() const
		{
			return static_cast<int32>(VRest.rows());
		}

		/** Triangle count */
		int32 NumFaces() const
		{
			return static_cast<int32>(F.rows());
		}

		/** Rest and connectivity */
		void ComputeFeatures();
		void ComputeFeaturesEps(double Eps);

		/** Check if any inverted */
		bool CheckInversion() const;
	};

	struct FComponentFaces
	{
		std::vector<int32> Faces;
	};

	FMesh ExtractSubmesh(const FMesh& Mesh, const std::vector<int32>& Faces);

	std::vector<FMesh> SplitIntoComponents(const FMesh& Mesh, std::vector<FComponentFaces>* OutFaceGroups = nullptr);
	
	FMesh CopyMesh(const FMesh& Mesh);
}
