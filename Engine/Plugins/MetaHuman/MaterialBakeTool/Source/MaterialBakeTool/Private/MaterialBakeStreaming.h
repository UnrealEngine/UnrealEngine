// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "UObject/WeakObjectPtr.h"

class UMaterialInterface;
class UTexture;
class UTexture2D;

namespace UE::MaterialBakeTool::Private
{
/** Why a source texture isn't at full resolution for a bake. */
struct FResidencyProblem
{
	/**
	 * Index of the texture in the array passed to FScopedFullResidency.
	 *
	 * The problem identifies its texture this way, rather than by pointer, because the texture may
	 * have been destroyed.
	 */
	int32 TextureIndex = INDEX_NONE;

	/** The texture's path name, recorded when the scope began. */
	FString TexturePath;

	FString Reason;

	/**
	 * True if the texture could become resident with fewer textures requested at once, i.e. it
	 * fell short because of streaming memory. False if retrying can't help, e.g. a LOD bias drops
	 * its top mips.
	 */
	bool bRetryable = false;
};

/** The textures a material samples when baked. */
TArray<UTexture*> GetBakeSourceTextures(const UMaterialInterface& Material);

/**
 * If cooking dropped a texture's top mips, explains how; otherwise returns an empty string.
 *
 * The cook only writes the mips its LOD bias, texture group and maximum size keep, so a cooked
 * texture can be fully resident and still smaller than it was imported.
 *
 * Nothing can restore those mips, so a bake goes ahead from the reduced data and warns, unlike a
 * bias in uncooked data, which fails the bake.
 */
FString GetCookedResolutionLoss(const UTexture& Texture);

/**
 * Requests every mip, including cinematic mips, while ignoring streaming and dynamic mip biases.
 *
 * Restores the textures' previous streaming flags when the scope ends.
 *
 * The scope doesn't keep the textures alive. A texture destroyed while the scope is active is reported
 * by WaitAndVerify as a problem, rather than skipped.
 *
 * Timers set by SetForceMipLevelsToBeResident are not affected, and will continue to count down
 * during and after the scope.
 */
class FScopedFullResidency
{
public:
	/** The textures must be valid when the scope begins. Null entries are ignored. */
	explicit FScopedFullResidency(TConstArrayView<UTexture*> Textures);
	~FScopedFullResidency();

	UE_NONCOPYABLE(FScopedFullResidency);

	/**
	 * Wait for the requested mips to stream in, up to TimeoutSeconds, then check every texture.
	 *
	 * Returns a problem for each texture that isn't at full resolution; empty means all are.
	 */
	TArray<FResidencyProblem> WaitAndVerify(double TimeoutSeconds) const;

private:
	struct FSavedFlags
	{
		TWeakObjectPtr<UTexture2D> Texture;
		bool bForceMiplevelsToBeResident = false;
		bool bIgnoreStreamingMipBias = false;
		bool bIgnoreDynamicMipBias = false;
	};

	/** The textures that still exist. */
	TArray<UTexture*> GetLiveTextures() const;

	TArray<TWeakObjectPtr<UTexture>> Textures;
	TArray<FString> TexturePaths;
	TArray<FSavedFlags> SavedFlags;
};

#if WITH_DEV_AUTOMATION_TESTS
/**
 * While in scope, WaitAndVerify reports a retryable streaming shortfall whenever more than
 * MaxTextures textures are forced resident at once, so tests can exercise batch splitting without
 * running out of memory.
 *
 * Nesting is not supported.
 */
class FScopedSimulateStreamingPressure
{
public:
	explicit FScopedSimulateStreamingPressure(int32 MaxTextures);
	~FScopedSimulateStreamingPressure();

	UE_NONCOPYABLE(FScopedSimulateStreamingPressure);
};
#endif
}
