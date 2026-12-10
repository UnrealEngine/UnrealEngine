// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/BoxSphereBounds.h"
#include "Math/Transform.h"

class UMaterialInterface;
struct FMassDecalFragment;

namespace UE::MassEngine::Decal
{
	/**
	 * Resolves the material the decal draws with: the authored one when it is in the MD_DeferredDecal domain, else the engine default decal material.
	 * Mirrors UDecalComponent, so a mis-authored fragment renders as an obvious default decal instead of drawing nothing.
	 */
	UMaterialInterface* ResolveDecalMaterial(const FMassDecalFragment& DecalFragment);

	/**
	 * The transform the renderer projects with: the entity transform with its scale multiplied by DecalSize.
	 * Matches UDecalComponent::GetTransformIncludingDecalSize, and is why per-instance size needs no fragment.
	 */
	FTransform MakeTransformIncludingDecalSize(const FTransform& EntityTransform, const FVector& DecalSize);

	/**
	 * Culling bounds for the projection box.
	 * Matches UDecalComponent::CalcBounds.
	 */
	FBoxSphereBounds CalcDecalBounds(const FTransform& EntityTransform, const FVector& DecalSize);
}
