// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/BoxSphereBounds.h"

class FSceneInterface;
class FSceneView;
class UDecalComponent;
class UMaterialInterface;
class USceneComponent;

/**
 * Encapsulates the data which is used to render a decal parallel to the game thread.
 *
 * Deprecated: decals are scene primitives now (FDecalSceneProxy, see SceneProxies/DecalSceneProxy.h).
 * The type only keeps callers of the deprecated FSceneInterface::BatchUpdateDecals compiling, that call draws nothing.
 */
class UE_DEPRECATED(6.0, "Decals are scene primitives now, use FDecalSceneProxy and FDecalDesc.") FDeferredDecalProxy
{
public:
	/** constructor */
	ENGINE_API FDeferredDecalProxy(const UDecalComponent* InComponent);
	ENGINE_API FDeferredDecalProxy(const USceneComponent* InComponent, UMaterialInterface* InMaterial);
	ENGINE_API FDeferredDecalProxy(const struct FDecalDesc& Desc);
	ENGINE_API ~FDeferredDecalProxy();

	ENGINE_API void SetTransformIncludingDecalSize(const FTransform& InComponentToWorldIncludingDecalSize, const FBoxSphereBounds& InBounds);
	ENGINE_API void InitializeFadingParameters(float AbsSpawnTime, float FadeDuration, float FadeStartDelay, float FadeInDuration, float FadeInStartDelay);
	/** Always false, the deprecated proxy is never drawn. */
	ENGINE_API bool IsShown( const FSceneView* View ) const;

	inline const FBoxSphereBounds& GetBounds() const { return Bounds; }

public:
	const USceneComponent* Component;
	UMaterialInterface* DecalMaterial;
	FTransform ComponentTrans;
	int32 SortOrder;
	float InvFadeDuration;
	float InvFadeInDuration;
	float FadeStartDelayNormalized;
	float FadeInStartDelayNormalized;
	float FadeScreenSize;
	FLinearColor DecalColor = FLinearColor::White;
private:
	FBoxSphereBounds Bounds;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS

struct UE_DEPRECATED(6.0, "Decals are scene primitives now, add them with FSceneInterface::AddPrimitive and an FDecalSceneProxy.") FDeferredDecalUpdateParams
{
	enum class EOperationType : int8
	{
		AddToSceneAndUpdate,				// Adds the decal to the scene an updates the parameters
		Update,								// Updates the decals parameters
		RemoveFromSceneAndDelete,			// Remove the decal from the scene and deletes the proxy
	};

	FTransform				Transform;
	FDeferredDecalProxy*	DecalProxy = nullptr;
	FBoxSphereBounds		Bounds;
	float					AbsSpawnTime = 0.0f;
	float					FadeDuration = 0.0f;
	float					FadeStartDelay = 1.0f;
	float					FadeInDuration = 0.0f;
	float					FadeInStartDelay = 0.0f;
	float					FadeScreenSize = 0.01f;
	int32					SortOrder = 0;
	FLinearColor			DecalColor = FLinearColor::White;
	EOperationType			OperationType = EOperationType::Update;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
