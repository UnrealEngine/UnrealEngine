// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "DebugViewModeHelpers.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEBUG_VIEW_MODES

class UTexture;

/** One texture a material can sample, keyed by its shader register (== FMaterialTextureParameterInfo::TextureIndex). */
struct FDVMSampleTexturesTexEntry
{
	TWeakObjectPtr<const class UTexture>  Texture;
	int32	Register = INDEX_NONE;
};

/** Decoded result for a single target pixel sample. */
struct FDVMSampledTexturesSnapshot
{
	FName								MaterialName;
	TArray<FDVMSampleTexturesTexEntry>		Lines;
	double								PublishTimeSeconds = 0.0;
};

/**
 * Thread-safe holder bridging the render thread (Publish) and the game thread (GetSnapshot).
 * A single global instance is used by both the renderer and the HUD draw delegate.
 */
class FDVMSampledTexturesResult
{
public:
	static ENGINE_API FDVMSampledTexturesResult& Get();

	/** Render thread: publish the decoded snapshot for the game thread to display. */
	ENGINE_API void Publish(FDVMSampledTexturesSnapshot&& InSnapshot);

	/** Game thread: read the most recent snapshot. */
	ENGINE_API FDVMSampledTexturesSnapshot GetSnapshot() const;

private:
	mutable FCriticalSection		Cs;
	FDVMSampledTexturesSnapshot	Snapshot;
};

#endif // WITH_DEBUG_VIEW_MODES
