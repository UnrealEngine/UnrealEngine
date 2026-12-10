// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API MESHPAINTINGCORE_API

class FMaterialUpdateContext;
class UMaterialInterface;
class UMeshComponent;
class UTexture;
class UWorld;

namespace UE::MeshPaintingToolset
{
	/*
	 * Provide a default implementation for the texture override(s) needed when painting a mesh component
	 * This object will keep track of the overridden material resources and remove the override when they are no longer referred by an default texture override
	 */
	class FDefaultTextureOverride final
	{
	public:
		/** Which materials ApplyOrRemoveTextureOverride overrides. */
		enum class EMaterialFilter : uint8
		{
			/** Every material that samples the source texture. */
			All,
			/**
			 * Skips a material instance with its own static permutation that holds the source texture as a texture parameter value,
			 * itself or through a parent instance. Overriding it would write the override texture into those saved values.
			 */
			SkipInstancesHoldingSourceTexture,
		};

		UE_API void ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext) const;
		UE_API void ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext, const EMaterialFilter InMaterialFilter) const;
		UE_API void ApplyOrRemoveTextureOverride(UWorld const& InWorld, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext, const EMaterialFilter InMaterialFilter) const;
		UE_DEPRECATED(5.7, "Use the version that takes a FMaterialUpdateContext.")
		UE_API void ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture) const;

		/** True while any override of the source texture is up on the material. */
		UE_API static bool IsTextureOverridden(UMaterialInterface const* InMaterial, UTexture const* InSourceTexture);

		UE_API ~FDefaultTextureOverride();

		FDefaultTextureOverride() = default;

		UE_API FDefaultTextureOverride(const FDefaultTextureOverride& InOther);
		UE_API FDefaultTextureOverride(FDefaultTextureOverride&& InOther);

		UE_API FDefaultTextureOverride& operator=(const FDefaultTextureOverride& InOther);
		UE_API FDefaultTextureOverride& operator=(FDefaultTextureOverride&& InOther);
	};
}

#undef UE_API
