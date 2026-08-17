// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Color.h"

// CoreUObject
#include "StructUtils/StructView.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#include "CharacterMaterialEditMapping.generated.h"

class UMaterialInstanceDynamic;
class UCharacterMaterialEditConfig;
class UCharacterMaterialEditConfigSet;
class USkeletalMesh;
class UTexture;

/**
 * Apply-time context for UCharacterMaterialEditMapping::Apply(): the source state, the target meshes, and
 * reflection helpers to read a property and resolve a slot's MID. Holds references; must not outlive the caller.
 */
struct CHARACTEREDITTOOLS_API FCharacterMaterialEditApplyContext
{
	/** The source value being applied (the tool's working state). */
	FConstStructView StateView;

	/** Target meshes, keyed by ReferenceMeshes name (e.g. "Face" / "Body"). */
	const TMap<FName, TWeakObjectPtr<USkeletalMesh>>& TargetMeshes;

	/** Resolves the MID at InSlot from TargetMeshes; null when absent or not a dynamic instance. */
	UMaterialInstanceDynamic* ResolveSlotMaterial(const FCharacterMaterialMeshSlot& InSlot) const;

	/** Reads a dot-path property as float (bool -> 0/1, double -> float). False when unresolved or non-scalar. */
	bool TryReadScalar(FName InName, float& OutValue) const;

	/** Reads a dot-path byte-backed property (a byte, or an enum with a byte base). False when unresolved or wider. */
	bool TryReadByte(FName InName, uint8& OutValue) const;

	/** Reads a dot-path FLinearColor property. False when unresolved or not an FLinearColor. */
	bool TryReadColor(FName InName, FLinearColor& OutColor) const;

	/** Reads a dot-path texture property (hard or soft). False when unresolved or not a texture. */
	bool TryReadTexture(FName InName, UTexture*& OutTexture) const;
};

/**
 * Base for one kind of property-to-material mapping group. Each subclass holds like-kind entries and its own
 * Apply(); a new kind is a new subclass, so the set is open. Authored inline under config -> configset, the
 * GetOptions helpers walk that outer chain. Only element-independent options live here (GetOptions resolves
 * against this group object); per-element filtering is done by the entries' type customizations.
 */
UCLASS(Abstract, EditInlineNew, CollapseCategories)
class CHARACTEREDITTOOLS_API UCharacterMaterialEditMapping : public UObject
{
	GENERATED_BODY()

public:
	/** Applies this group's entries onto their slots' MIDs. No-op base, for UI-only kinds that apply elsewhere. */
	virtual void Apply(const FCharacterMaterialEditApplyContext& InContext) const {}

protected:
	/** The owning config (the group is instanced under it), or null. */
	const UCharacterMaterialEditConfig* GetOwningConfig() const;

	/** The owning config set (carries the reference meshes), or null. */
	const UCharacterMaterialEditConfigSet* GetOwningConfigSet() const;

private:
	/** Reference-mesh names for an entry's MeshName combobox (the set's ReferenceMeshes keys). */
	UFUNCTION()
	TArray<FName> GetMeshNameOptions() const;

	/** Schema leaves eligible for a 1:1 mapping, for a direct entry's PropertyName combobox. */
	UFUNCTION()
	TArray<FName> GetPropertyOptions() const;

	/** Float/double schema leaves for a UV entry's PropertyU/PropertyV combos. */
	UFUNCTION()
	TArray<FName> GetScalarPropertyOptions() const;

	/** Schema leaves eligible to drive a texture selection, for a texture-selection entry's PropertyName combobox. */
	UFUNCTION()
	TArray<FName> GetTextureSelectionPropertyOptions() const;
};
