// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector.h"
#include "GeometryCacheMeshData.h"
#include "GeometryCacheTrackStreamable.h"
#include "MLDeformerGeomCacheReaderTestTrack.generated.h"

UCLASS()
class UMLDeformerGeomCacheReaderTestTrack : public UGeometryCacheTrackStreamable
{
	GENERATED_BODY()

public:
	virtual bool GetMeshDataAtSampleIndex(int32 SampleIndex, FGeometryCacheMeshData& OutMeshData) override
	{
		++NumSamplingCalls;
		OutMeshData.Positions.SetNum(1);
		OutMeshData.Positions[0] = FVector3f(static_cast<float>(SampleIndex), 2.0f, 3.0f);
		return true;
	}

	int32 NumSamplingCalls = 0;
};

