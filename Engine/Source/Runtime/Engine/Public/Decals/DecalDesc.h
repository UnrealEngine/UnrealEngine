// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/BoxSphereBounds.h"

#define UE_API ENGINE_API

class UDecalComponent;
class UMaterialInterface;
class UObject;

/**
 * Description of one projected (deferred) decal, shared by every owner (UDecalComponent, Niagara, FastGeo, Mass).
 * FDecalSceneProxy is built from it, see SceneProxies/DecalSceneProxy.h.
 */
struct FDecalDesc
{
	FDecalDesc() = default;
	UE_API FDecalDesc(const UDecalComponent* Decal);

	UMaterialInterface* DecalMaterial = nullptr;
	const UDecalComponent* Component = nullptr;

	/** Owner object of the decal for stats, names and owner-see (usually the component, may be null). */
	const UObject* OwnerObject = nullptr;

	FTransform TransformWithDecalScale = FTransform::Identity;
	FBoxSphereBounds Bounds{};

	FLinearColor DecalColor = FLinearColor::White;

	float InitializationWorldTimeSeconds = 0.0f;
	float FadeScreenSize = 0.0f;
	float FadeDuration = 0.0f;
	float FadeStartDelay = 0.0f;
	float FadeInDuration = 0.0f;
	float FadeInStartDelay = 0.0f;
	int32 SortOrder = INDEX_NONE;

	/** Unique IDs of the actors which directly or indirectly own the decal. Only needed when bOnlyOwnerSee or bOwnerNoSee is set. */
	TArray<uint32> ActorOwners;

	uint8 bDrawInGame : 1 = false;
	uint8 bDrawInEditor : 1 = false;
	uint8 bShouldFade : 1 = true;
	/** Mirrors UDecalComponent::bOnlyOwnerSee. */
	uint8 bOnlyOwnerSee : 1 = false;
	/** Mirrors UDecalComponent::bOwnerNoSee. */
	uint8 bOwnerNoSee : 1 = false;
};

#undef UE_API
