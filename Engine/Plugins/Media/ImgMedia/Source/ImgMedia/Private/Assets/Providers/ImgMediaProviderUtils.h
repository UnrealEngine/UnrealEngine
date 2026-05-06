// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/IConsoleManager.h"
#include "ImgMediaSceneViewExtension.h"
#include "Math/UnrealMathUtility.h"
#include "MediaTextureTracker.h"
#include "PrimitiveSceneInfo.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FImgMediaSceneViewExtension;
class UMeshComponent;

/**
 * Construction parameters common to every ImgMedia visibility provider implementation.
 * Per-provider param structs (FImgMediaPlaneVisibilityProviderParams etc.) inherit from
 * this and add only what they need on top.
 */
struct FImgMediaVisibilityProviderParams
{
	/** Mesh component the media is rendered on. World-space bounds drive tile mip selection. */
	TWeakObjectPtr<UMeshComponent> MeshComponent;

	/** Source of cached camera view infos. */
	TWeakPtr<FImgMediaSceneViewExtension, ESPMode::ThreadSafe> SceneViewExtension;

	/** LOD bias added to calculated mip level (negative biases toward higher quality). */
	float MipMapLODBias = 0.f;

	/** Mip level to upscale into lower quality mips, or -1 to disable. */
	int32 MipLevelToUpscale = -1;

	/** Bitwise mask for which set of cached view infos to consume. */
	EMediaTextureTargetViewResolution TargetViewResolutionMask =
		EMediaTextureTargetViewResolution::RenderResolution;
};

namespace UE::ImgMediaProviders
{

/**
 * Helpers shared by FImgMediaPlaneVisibilityProvider and FImgMediaSphereVisibilityProvider.
 * The CVars themselves are registered in ImgMediaTileVisibilityResolver.cpp; these accessors
 * just resolve them by name once and then read the live value on each call.
 */

/** Padding added to the calculated mip-level range. CVar: ImgMedia.MipMapLevelPadding. */
inline float GetMipLevelPadding()
{
	static IConsoleVariable* CVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ImgMedia.MipMapLevelPadding"));
	return CVar ? FMath::Max(CVar->GetFloat(), 0.0f) : 0.0f;
}

#if WITH_EDITOR
/** Whether to draw per-tile debug spheres in the editor. CVar: ImgMedia.EnableMipMapTileDebugDraw. */
inline bool GetDebugDrawEnabled()
{
	static IConsoleVariable* CVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ImgMedia.EnableMipMapTileDebugDraw"));
	return CVar ? CVar->GetBool() : false;
}
#endif

/** Inverts the show-only / hidden semantics of FImgMediaViewInfo into a single hidden test. */
inline bool IsPrimitiveComponentHidden(FPrimitiveComponentId ComponentId, const FImgMediaViewInfo& ViewInfo)
{
	const bool bIsPrimitiveContained = ViewInfo.PrimitiveComponentIds.Contains(ComponentId);
	return ViewInfo.bPrimitiveHiddenMode ? bIsPrimitiveContained : !bIsPrimitiveContained;
}

/** Minimalized version of FSceneView::ProjectWorldToScreen - returns false when behind the camera. */
FORCEINLINE bool ProjectWorldToScreenFast(const FVector& WorldPosition, const FIntRect& ViewRect,
	const FMatrix& ViewProjectionMatrix, FVector2D& out_ScreenPos)
{
	const FPlane Result = ViewProjectionMatrix.TransformFVector4(FVector4(WorldPosition, 1.f));
	if (Result.W > 0.0f)
	{
		const float NormalizedX = (Result.X / (Result.W * 2.f)) + 0.5f;
		const float NormalizedY = 1.f - (Result.Y / (Result.W * 2.f)) - 0.5f;
		out_ScreenPos = FVector2D(NormalizedX * (float)ViewRect.Width(), NormalizedY * (float)ViewRect.Height());
		return true;
	}
	return false;
}

/**
 * Approximates hardware mip-level selection with default anisotropic filtering.
 * TexelWS is the world-space position of the texel being shaded; TexelOff{X,Y}WS are
 * positions one source-texel away along each axis. Returns false if any of the three
 * points is behind the camera.
 */
inline bool CalculateMipLevelAniso(const FImgMediaViewInfo& ViewInfo, const FVector& TexelWS,
	const FVector& TexelOffXWS, const FVector& TexelOffYWS, float& OutMipLevel)
{
	// Cache the CVar pointer once but read its value each call: r.MaxAnisotropy can change at
	// runtime (PIE/editor settings), and the CVar may not be registered the very first time
	// this runs (commandlet/early-load) - dereferencing a static value snapshot would null-deref.
	static IConsoleVariable* MaxAnisoCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MaxAnisotropy"));
	const int32 MaxAniso = MaxAnisoCVar ? FMath::Clamp(MaxAnisoCVar->GetInt(), 1, 16) : 1;
	const float MaxAnisoLog2 = FMath::Log2((float)MaxAniso);

	FVector2D TexelScreenSpace[3];
	bool bValid = true;
	bValid &= ProjectWorldToScreenFast(TexelWS, ViewInfo.ViewportRect, ViewInfo.ViewProjectionMatrix, TexelScreenSpace[0]);
	bValid &= ProjectWorldToScreenFast(TexelOffXWS, ViewInfo.ViewportRect, ViewInfo.ViewProjectionMatrix, TexelScreenSpace[1]);
	bValid &= ProjectWorldToScreenFast(TexelOffYWS, ViewInfo.ViewportRect, ViewInfo.ViewProjectionMatrix, TexelScreenSpace[2]);

	if (bValid)
	{
		const float Px = 1.0f / FVector2D::DistSquared(TexelScreenSpace[0], TexelScreenSpace[1]);
		const float Py = 1.0f / FVector2D::DistSquared(TexelScreenSpace[0], TexelScreenSpace[2]);

		const float MinLevel = 0.5f * FMath::Log2(FMath::Min(Px, Py));
		const float MaxLevel = 0.5f * FMath::Log2(FMath::Max(Px, Py));

		const float AnisoBias = FMath::Min(MaxLevel - MinLevel, MaxAnisoLog2);
		OutMipLevel = MaxLevel - AnisoBias;
	}

	return bValid;
}

} // namespace UE::ImgMediaProviders
