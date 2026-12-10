// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"

struct FFlattenMaterial;
class ALandscapeProxy;
class ULandscapeComponent;

/**
 * Landscape-specific material flattening / baking helpers.
 *
 * These used to live on FMaterialUtilities, but doing so forced the (developer)
 * MaterialUtilities module to depend on the (runtime) Landscape module, creating
 * a circular reference. They now live in Landscape, which already depends on
 * MaterialUtilities one-way for FFlattenMaterial and the generic flatten helpers.
 */
class FLandscapeMaterialExporter
{
public:
	/**
	 * Flattens the specified landscape material.
	 *
	 * @param InLandscape			Target landscape
	 * @param OutFlattenMaterial	Output flattened material
	 * @return						Whether the operation was successful
	 */
	static LANDSCAPE_API bool ExportLandscapeMaterial(const ALandscapeProxy* InLandscape, FFlattenMaterial& OutFlattenMaterial);

	/**
	 * Flattens the specified landscape material.
	 *
	 * @param InLandscape			Target landscape
	 * @param HiddenPrimitives		Primitives to hide while rendering scene to texture
	 * @param OutFlattenMaterial	Output flattened material
	 * @return						Whether the operation was successful
	 */
	static LANDSCAPE_API bool ExportLandscapeMaterial(const ALandscapeProxy* InLandscape, const TSet<FPrimitiveComponentId>& HiddenPrimitives, FFlattenMaterial& OutFlattenMaterial);

	/**
	 * Bakes a base color texture for a ULandscapeComponent.
	 *
	 * @param LandscapeComponent	The component to bake textures for
	 * @param TextureSize			Resolution of the texture to bake
	 * @param OutSamples			Output color samples
	 * @return						Whether the operation was successful
	 */
	static LANDSCAPE_API bool ExportBaseColor(ULandscapeComponent* LandscapeComponent, int32 TextureSize, TArray<FColor>& OutSamples);
};
