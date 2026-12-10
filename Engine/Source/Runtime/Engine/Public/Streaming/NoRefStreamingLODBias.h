// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/StreamableRenderAsset.h"
#include "PerQualityLevelProperties.h"
#include "NoRefStreamingLODBias.generated.h"

#define UE_API ENGINE_API

/** Engine part of UStreamableRenderAsset: the LOD bias applied while nothing references the asset. */
UPARTIAL(UStreamableRenderAsset)
struct FNoRefStreamingLODBias
{
	GENERATED_BODY()

	UE_API FNoRefStreamingLODBias();

	UE_API const FPerQualityLevelInt& Get() const;
	UE_API void Set(FPerQualityLevelInt NewValue);

	/** The bias for the current r.Streaming.NoRefLODBiasQualityLevel. */
	UE_API int32 GetCurrent() const;

private:
	UPROPERTY()
	FPerQualityLevelInt NoRefStreamingLODBias;
};

#undef UE_API
