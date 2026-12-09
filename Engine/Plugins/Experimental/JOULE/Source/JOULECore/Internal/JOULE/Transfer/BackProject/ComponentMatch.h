// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace JOULE
{
	struct FTriBVH;

	struct FMeshComponents
	{
		void Build(int32 NumVerts, const MatXi& F);

		/** Vertex -> component */
		std::vector<int32> OfVert;

		/** Triangle -> component */
		std::vector<int32> OfTri;

		/** Number of components */
		int32 Num = 0;
	};

	struct FVertexTriangles
	{
		struct FRange
		{
			const int32* begin() const
			{
				return Begin;
			}

			const int32* end() const
			{
				return End;
			}

			/** First incident triangle */
			const int32* Begin;

			/** One past the last */
			const int32* End;
		};

		explicit FVertexTriangles(const MatXi& F);

		explicit FVertexTriangles(std::vector<int32> InCorners)
			: Corners(std::move(InCorners))
		{
			Index();
		}

		int32 NumTris() const
		{
			return static_cast<int32>(Corners.size() / 3);
		}

		int32 Corner(int32 Tri, int32 K) const
		{
			return Corners[static_cast<size_t>(Tri) * 3 + K];
		}

		void Index();

		FRange TrisOf(int32 Vert) const
		{
			return FRange{Tris.data() + Offset[Vert], Tris.data() + Offset[Vert + 1]};
		}

		int32 EdgeCorners(int32 Tri, int32 A, int32 B) const;

		bool Traverses(int32 Tri, int32 A, int32 B) const;

		/** Three vertex ids per triangle */
		std::vector<int32> Corners;

		/** Vertex -> start of its run in Tris (one past the last vertex closes it) */
		std::vector<int32> Offset;

		/** Incident triangles, grouped by vertex */
		std::vector<int32> Tris;
	};

	std::vector<double> ConsistentWindingSigns(const MatXi& F, int32& OutNumFlipped);

	struct FComponentMatch
	{
		void BuildComponents(int32 NumFineVerts, const MatXi& FineF, int32 NumCoarseVerts, const MatXi& CoarseF);

		void Build(const MatX& CoarseRest, const MatXi& CoarseF, const MatX& FineRest, const MatXi& FineF, const FTriBVH* FineAllBvh);

		int32 FineComponentOfCoarseVert(int32 CoarseVert) const
		{
			return FineOfCoarse[Coarse.OfVert[CoarseVert]];
		}

		bool CoarseFaceServes(int32 Face, int32 FineComponent) const
		{
			return FineOfCoarse[Coarse.OfTri[Face]] == FineComponent;
		}

		/** Components of the fine mesh */
		FMeshComponents Fine;

		/** Components of the coarse mesh */
		FMeshComponents Coarse;

		/** Coarse component -> fine component (-1 if it found no fine triangles at all) */
		std::vector<int32> FineOfCoarse;

		/** Per fine component: coarse faces mapped to it; 0 means its host queries use the whole coarse */
		std::vector<int32> NumCoarseFacesOf;
	};
}
