// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"

#include "HAL/Platform.h"

#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace JOULE
{
	struct FSlit
	{
		/** Vertex the cut path is grown from */
		int32 SeedVert = -1;
	};

	struct FUEdge
	{
		/** Lower vertex id */
		int32 U = -1;

		/** Higher vertex id */
		int32 V = -1;

		friend bool operator<(const FUEdge& A, const FUEdge& B)
		{
			return A.U != B.U ? A.U < B.U : A.V < B.V;
		}

		friend bool operator==(const FUEdge& A, const FUEdge& B)
		{
			return A.U == B.U && A.V == B.V;
		}
	};

	inline FUEdge MakeUEdge(int32 A, int32 B)
	{
		return A < B ? FUEdge{A, B} : FUEdge{B, A};
	}

	struct FCutVizData
	{
		/** Segment endpoints [ax,ay,az,bx,by,bz] */
		std::vector<std::array<float, 6>> Growth;

		/** Boundary-connector segment endpoints, same layout */
		std::vector<std::array<float, 6>> Connector;

		/** Face each cut EDGE lies on, 4 corners * xyz */
		std::vector<std::array<float, 12>> Faces;

		/** The faces actually RECORDED as cut */
		std::vector<std::array<float, 12>> Membrane;
	};
}
