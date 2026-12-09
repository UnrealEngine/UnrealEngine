// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	static constexpr double GStiffnessCapRatio = 1e4;

	enum class EMeshFeatures : uint8
	{
		Ok,
		DegenerateRestTriangle,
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

		/** Bumped by every feature rebuild; keys the derived caches of the chart owning this mesh */
		uint32 GeometryRevision = 0;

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

		/** Rest and connectivity; a zero-area rest triangle is reported as a status */
		EMeshFeatures ComputeFeatures();
		void ComputeFeaturesEps(double Eps);

		/** The rest-triangle check of ComputeFeatures alone, no connectivity or features built */
		EMeshFeatures ValidateRest() const;

		/** Check if any inverted */
		bool CheckInversion() const;
	};

	struct FComponentFaces
	{
		std::vector<int32> Faces;
	};

	/**
	 * Geometry of the given faces as a mesh of its own: vertices renumbered in first-use order, identity Origin,
	 * zero uv, FixedVerts {0}, features computed without conditioning. OutNewToOld maps each new vertex to its
	 * source vertex, for the owner to carry per-vertex decisions across.
	 */
	EMeshFeatures ExtractSubmesh(const FMesh& Mesh, const std::vector<int32>& Faces, FMesh& OutSub, std::vector<int32>* OutNewToOld = nullptr);

	EMeshFeatures SplitIntoComponents(const FMesh& Mesh, std::vector<FMesh>& OutComponents, std::vector<FComponentFaces>* OutFaceGroups = nullptr);
}
