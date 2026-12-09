// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <array>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FMesh;
	struct FProlongation;
	struct FVizSink;

	namespace CutDumpDetail
	{
		template <typename TMat>
		std::string Mat(const TMat& M)
		{
			std::ostringstream Out;
			Out << '[';
			for (int32 i = 0; i < M.rows(); ++i)
			{
				if (i)
				{
					Out << ',';
				}
				Out << '[';
				for (int32 k = 0; k < M.cols(); ++k)
				{
					if (k)
					{
						Out << ',';
					}
					Out << M(i, k);
				}
				Out << ']';
			}
			Out << ']';

			return Out.str();
		}

		std::string VecInt(const VecXi& V);

		std::string Cuts(const FCutSet& CutSet, const std::vector<FCutFace>& Grown = {});

		std::string Faces(const std::vector<FCutFace>& FaceList);

		std::string Prolong(const FProlongation& P);

		std::string MasterToSlot(const FProlongation& P);

		std::string Grid(const FBuildContext& Ctx, const FChart& Chart);

		std::string MeshJson(const FMesh& Mesh);
	}

	struct FQuadCorner
	{
		/** Offset along the first transverse axis */
		int32 D0 = 0;

		/** Offset along the second transverse axis */
		int32 D1 = 0;
	};

	static_assert(sizeof(std::array<float, 12>) == 12 * sizeof(float), "quad corners are packed floats");

	std::array<float, 12> CutFaceQuad(const FCutFace& Face, const Vec3& PMin, int32 Res, double Scale);

	std::string EdgeSetJson(const std::set<FUEdge>& Set);

	void DumpGenusPostCut(const FBuildContext& Ctx, const FChart& Chart, const std::vector<FCutFace>& PathFaces, const std::set<FUEdge>& Arc,
	                      const char* Tag, int32 GenusBefore, int32 GenusAfter, FVizSink* Snk);
}
