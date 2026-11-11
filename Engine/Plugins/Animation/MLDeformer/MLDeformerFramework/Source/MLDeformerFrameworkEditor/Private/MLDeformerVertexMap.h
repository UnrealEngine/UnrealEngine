// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

namespace UE::MLDeformer::Private
{
	inline void BuildImportedVertexMap(TConstArrayView<int32> RenderVertexMap, int32 NumImportedVertices, TArray<int32>& OutMap)
	{
		OutMap.Init(INDEX_NONE, NumImportedVertices);
		for (int32 RenderVertexIndex = 0; RenderVertexIndex < RenderVertexMap.Num(); ++RenderVertexIndex)
		{
			const int32 ImportedVertexIndex = RenderVertexMap[RenderVertexIndex];
			if (OutMap.IsValidIndex(ImportedVertexIndex) && OutMap[ImportedVertexIndex] == INDEX_NONE)
			{
				OutMap[ImportedVertexIndex] = RenderVertexIndex;
			}
		}
	}
}
