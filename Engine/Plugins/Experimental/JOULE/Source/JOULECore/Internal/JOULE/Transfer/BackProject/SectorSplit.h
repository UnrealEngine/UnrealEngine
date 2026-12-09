// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutRetriangulate.h"
#include "HAL/Platform.h"

#include <map>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FSectorCopies
	{
		int32 Original(int32 Vert) const
		{
			const auto Found = OriginalOf.find(Vert);
			return Found == OriginalOf.end() ? Vert : Found->second;
		}

		/** Path vertex -> its copies, the original first */
		std::map<int32, std::vector<int32>> CopiesOf;

		/** Copy -> the path vertex it was split from (absent for originals) */
		std::unordered_map<int32, int32> OriginalOf;

		/** Copies made in total */
		int32 NumCopies = 0;
	};

	struct FSectorSplitter
	{
		FSectorSplitter(FSeamCutMesh& InCut, FSectorCopies& InOut)
			: Cut(InCut)
			, Out(InOut)
		{
		}

		bool IsPathEdge(int32 A, int32 B) const
		{
			return Cut.PathRealEdges.find(MakeUEdge(Out.Original(A), Out.Original(B))) != Cut.PathRealEdges.end();
		}

		void Run();

		/** The cut mesh being torn */
		FSeamCutMesh& Cut;

		/** The copies made */
		FSectorCopies& Out;

		/** Path vertex -> its incident faces */
		std::unordered_map<int32, std::vector<int32>> VertFaces;
	};
}
