// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <algorithm>

namespace JOULE
{
	struct FEdge
	{
		/** Tail vertex */
		int32 U = -1;

		/** Head vertex */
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

	inline uint64 PackDirectedEdge(int32 U, int32 V)
	{
		return (static_cast<uint64>(static_cast<uint32>(U)) << 32) | static_cast<uint32>(V);
	}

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
}
