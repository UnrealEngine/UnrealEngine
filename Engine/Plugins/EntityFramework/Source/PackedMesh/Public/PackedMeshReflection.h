// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/VerseMeshReflection.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

#define UE_API PACKEDMESH_API

namespace verse::MeshReflection
{
#if WITH_VERSE_COMPILER
	/**
	 * Digest reflection for standalone UPackedMesh assets: a mesh_component subclass with a mesh-typed override and
	 * one material property per unique material. Reads only asset registry tags so packed meshes are never loaded here.
	 *
	 * Exposure follows the same rule as every other asset type: internal-API projects reflect packed meshes unconditionally,
	 * any other project needs an "Assets_packed_mesh" entry in its Verse asset config. The generated class never
	 * names the epic_internal asset type and no per-asset mesh value is generated, so nothing leaks through the config route.
	 */
	struct PackedMeshInstancedReflection : public MeshInstancedReflection
	{
	public:
		UE_API explicit PackedMeshInstancedReflection(const FString& AssetTypeName);

		/** Splits the UniqueMaterials tag ("Slot=/Path.Asset;Slot_1=/Path.Asset") into (slot name, path) pairs, in order. */
		static UE_API void ParseUniqueMaterialsTag(const FString& TagValue, TArray<TPair<FName, FString>>& OutSlots);

		/** The Mesh<override> line for a packed mesh, typed as the base mesh so creators never need the internal type. */
		UE_API uLang::CUTF8String GetMeshOverrideDeclaration(const uLang::CUTF8String& ObjectPathString) const;

		/** The base reflection settings combined with the packed mesh console variables, which change the reflected class too. */
		UE_API virtual uint32 GetReflectionConfigHash() const override;

	protected:
		// UE_API on every override below (not just the public surface above) so that a subclass defined in
		// another module - such as a test-only forwarder - can still link against the full vtable.
		UE_API virtual bool IsReflectionEnabledForAssetClass() const override;
		UE_API virtual const FString& GetPropertyAssetClass() const override;
		UE_API virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
		UE_API virtual void GetAvailableConversions(TArray<FPropertyConversion>& OutAvailableConversions) const override;
		UE_API virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;

		// Restated rather than left inherited: MeshInstancedReflection's own override is not exported from VerseAssets,
		// so a subclass defined in another module cannot link against it.
		UE_API virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;

		// None, unlike a static mesh: no per-asset mesh value (<Asset>_asset) is emitted. The mesh_component subclass is
		// the only user-facing type, so Verse cannot pass a packed mesh to APIs that take a mesh, such as actor APIs.
		UE_API virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;

		// Solaris bypasses the reflector when Scene Graph is disabled or instanced access is denied, and its fallback emits
		// a plain mesh value for the asset. These two keep every asset query here, so a packed mesh is reflected as its
		// mesh_component subclass or not at all. Redirectors keep the real access check: their fallback emits nothing.
		UE_API virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		UE_API virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

		// A redirector's alias names the class its target generates, which QueryInstancedAsset only emits while packed mesh
		// reflection is enabled, and Solaris sends a redirector here instead of through QueryInstancedAsset.
		UE_API virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
	};
#endif // WITH_VERSE_COMPILER
}

#undef UE_API
