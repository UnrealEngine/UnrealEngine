// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API COMPONENT_API

class FProperty;
class UMaterialInterface;
class UObject;

/**
 * The material slots of a mesh_component's asset, read from the asset alone, for callers without an initialized component, such as entity
 * metadata rebuilding materials.
 *
 * One slot reader per asset class, registered next to that class's implementation factory and keyed the same way: the asset's exact class
 * name (UStaticMesh::StaticClass()->GetFName(), for instance). A module that registers a mesh_component implementation for an asset class
 * (mesh_component::RegisterDefaultImplementation), a licensee's included, registers that class's slot reader here too. The implementations
 * keep reading their asset directly (a lookup here costs a map search);
 * System.Engine.EntityFramework.Component.Mesh.ImplParity.MaterialSlotResolvers checks each slot reader against its implementation.
 *
 * Editor-only, except IsSlotField, which the runtime material refresh uses.
 */
namespace UE::SceneGraph::MeshMaterialSlots
{

#if WITH_EDITORONLY_DATA

/** How to read the material slots of the assets of one class. Every function takes an asset of that class. */
struct FSlotReader
{
	/** Number of material slots of the asset. */
	TFunction<int32(const UObject& Asset)> GetNumSlots;

	/** Index of the slot with this name, INDEX_NONE when the asset has no such slot. */
	TFunction<int32(const UObject& Asset, FName SlotName)> GetSlotIndex;

	/** The material the asset itself assigns to a slot; null when it assigns none, in which case the component draws its own default material. */
	TFunction<UMaterialInterface*(const UObject& Asset, int32 SlotIndex)> GetSlotMaterial;
};

/** Registers InSlotReader for the assets whose class is named InAssetClassName exactly (see the key above). Game thread only. */
UE_API void RegisterSlotReader(FName InAssetClassName, FSlotReader InSlotReader);

/** Removes the slot reader registered for InAssetClassName, if any. Game thread only. */
UE_API void UnregisterSlotReader(FName InAssetClassName);

/**
 * The slot reader for this asset's class, null when none is registered for it. Game thread only, like the registration functions; the
 * pointer stays valid until that class's slot reader is registered again or unregistered.
 */
UE_API const FSlotReader* FindSlotReader(const UObject& InAsset);

/** Convenience wrappers over FindSlotReader: 0, INDEX_NONE and null when no slot reader covers the asset. */
UE_API int32 GetNumSlots(const UObject& InAsset);
UE_API int32 GetSlotIndex(const UObject& InAsset, FName InSlotName);
UE_API UMaterialInterface* GetSlotMaterial(const UObject& InAsset, int32 InSlotIndex);

#endif // WITH_EDITORONLY_DATA

/**
 * Whether a property of a mesh_component is one of its material slot fields: the fields Verse generates on the asset's class, one per slot,
 * named after the slot (the fields RefreshMaterialCache maps to slots). A slot field is an object property of a material type, replicated
 * (CPF_Net, as the asset reflection generates it), and declared on a Verse class not bound to native code (a material property of a native
 * class is a setting of the component, not a slot).
 *
 * Example: a static mesh with a slot named Tan gets a Verse-generated mesh component class with the slot field Tan.
 * Edge case: a slot whose name is not a Verse identifier gets no field, so it cannot be overridden through a field (SetMaterial still overrides it by index).
 */
UE_API bool IsSlotField(const FProperty& InProperty);

} // namespace UE::SceneGraph::MeshMaterialSlots

#undef UE_API
