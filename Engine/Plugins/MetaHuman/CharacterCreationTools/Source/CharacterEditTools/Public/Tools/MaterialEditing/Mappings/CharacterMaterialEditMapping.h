// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Misc/Optional.h"

// CoreUObject
#include "StructUtils/StructView.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#include "CharacterMaterialEditMapping.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class FProperty;
class UMaterialInstanceDynamic;
class UCharacterMaterialEditConfig;
class UCharacterMaterialEditConfigSet;
class UTexture;
struct FCharacterMaterialEditTextureSelectionState;

/** One concrete material target. The host owns the material's lifetime. */
USTRUCT()
struct FCharacterMaterialEditTarget
{
	GENERATED_BODY()

	UPROPERTY()
	FCharacterMaterialMeshSlot Slot;

	UPROPERTY()
	TWeakObjectPtr<UMaterialInstanceDynamic> Material;

	/** False when the slot holds an override that does not inherit parameters; edits must not write to it. */
	UPROPERTY()
	bool bAcceptsEdits = true;

	/** Parameters edits must not write to this slot. */
	UPROPERTY()
	TArray<FName> SkippedParameters;
};

/** One material parameter on one slot, as a mapping writes it. */
struct FCharacterMaterialEditParameterTarget
{
	FCharacterMaterialMeshSlot Slot;
	FName Parameter;

	bool operator==(const FCharacterMaterialEditParameterTarget& InOther) const = default;
};

/**
 * Apply-time context for UCharacterMaterialEditMapping::Apply(): the source state, the target materials, and
 * reflection helpers to read a property and resolve a slot's MID. Holds references; must not outlive the caller.
 */
struct FCharacterMaterialEditApplyContext
{
	/** The source value being applied (the tool's working state). */
	FConstStructView StateView;

	/** Concrete MIDs addressed by reference-mesh key and slot name. */
	TConstArrayView<FCharacterMaterialEditTarget> TargetMaterials;

	/** The appearance the targets show, for mappings scoped to appearances; None when the host has none. */
	FName AppearanceName;

	/** Parameters another tool writes for now (UCharacterMaterialEditTool::ClaimParameters); CanWriteParameter refuses them. */
	TConstArrayView<FCharacterMaterialEditParameterTarget> ClaimedParameters;

	/** The property at a dot path of StateView, or null when the path does not resolve. */
	UE_API const FProperty* FindProperty(FName InName) const;

	/** Resolves the MID at InSlot; null when absent, expired, or the slot does not accept edits. */
	UE_API UMaterialInstanceDynamic* ResolveSlotMaterial(const FCharacterMaterialMeshSlot& InSlot) const;

	/** Whether edits may write InParameterName on InSlot's MID; check before each write to a resolved slot. */
	UE_API bool CanWriteParameter(const FCharacterMaterialMeshSlot& InSlot, FName InParameterName) const;

	/** Reads a dot-path property as float (bool -> 0/1, double -> float, integer/enum -> numeric value). False when unresolved or non-scalar. */
	UE_API bool TryReadScalar(FName InName, float& OutValue) const;

	/**
	 * Reads a dot-path property of type InStruct as one value, for value types this header cannot name. The view
	 * borrows StateView memory; it is empty when the path is unresolved or of another type.
	 */
	UE_API FConstStructView TryReadStruct(FName InName, const UScriptStruct* InStruct) const;

	/**
	 * Reads a dot-path property of any registered leaf value type (FCharacterMaterialEditLeafStructRegistry), for
	 * mapping kinds that do not know the value type they forward. Empty when unresolved or not a leaf value.
	 */
	UE_API FConstStructView TryReadLeafStruct(FName InName) const;

	/** Reads a typed selection state. OutState borrows StateView memory and is null on failure. */
	UE_API bool TryReadTextureSelectionState(FName InName, const FCharacterMaterialEditTextureSelectionState*& OutState) const;

	/** Reads a dot-path FLinearColor, or FColor decoded from sRGB, property. False when unresolved or not a color. */
	UE_API bool TryReadColor(FName InName, FLinearColor& OutColor) const;

	/** Reads a dot-path texture property (hard or soft). False when unresolved or not a texture. */
	UE_API bool TryReadTexture(FName InName, UTexture*& OutTexture) const;

};

/**
 * The parameter type a property of InProperty's type is written as: a color a vector, a bool a toggle, a number or enum a
 * scalar, a texture a texture. Unset for other types and for null.
 */
UE_API TOptional<ECharacterMaterialEditParameterType> GetMaterialEditParameterTypeOf(const FProperty* InProperty);

/**
 * Base for one kind of property-to-material mapping group. Each subclass holds like-kind entries and its own
 * Apply(); a new kind is a new subclass, so the set is open. Authored inline under config -> configset, the
 * GetOptions helpers walk that outer chain. Only element-independent options live here (GetOptions resolves
 * against this group object); per-element filtering is done by the entries' type customizations.
 */
UCLASS(Abstract, EditInlineNew, CollapseCategories)
class UCharacterMaterialEditMapping : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Returns the full source dot-paths referenced by Apply. This does not validate targets.
	 * Overrides that read additional sources in Apply must also extend this list.
	 */
	UE_API virtual TArray<FName> GetMappedProperties() const;

	/**
	 * Adds every slot parameter Apply can write, so a config set can find configs that write the same one. Kinds that
	 * write parameters must override this; the base writes none.
	 */
	UE_API virtual void GetWrittenParameters(TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const;

	/**
	 * Adds the slot parameters this kind writes while InAppearanceName is active. Defaults to every written parameter; kinds
	 * scoped to appearances narrow it.
	 */
	UE_API virtual void GetWrittenParametersForAppearance(FName InAppearanceName, TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const;

	/**
	 * Whether another tool writes this kind's parameters straight onto the slot MIDs (UCharacterMaterialEditTool::GetSlotMaterialInstances)
	 * rather than through Apply(). The material edit tool then makes sure those slots hold MIDs, and withholds them when an override
	 * excludes any of the parameters, since such writes bypass CanWriteParameter.
	 */
	UE_API virtual bool WritesSlotsOutsideApply() const;

	/** Applies this group's entries onto their slots' MIDs. No-op base, for UI-only kinds that apply elsewhere. */
	UE_API virtual void Apply(const FCharacterMaterialEditApplyContext& InContext) const;

protected:
	/**
	 * Reads the property at InPropertyName as InType and writes it as InParameter on the MIDs of InSlots that accept it.
	 * Writes nothing when the property cannot be read as InType.
	 */
	static UE_API void ApplyToSlots(const FCharacterMaterialEditApplyContext& InContext, FName InPropertyName, ECharacterMaterialEditParameterType InType,
		TConstArrayView<FCharacterMaterialMeshSlot> InSlots, FName InParameter);

	/** The owning config (the group is instanced under it), or null. */
	const UCharacterMaterialEditConfig* GetOwningConfig() const;

	/** The owning config set (carries the reference meshes), or null. */
	const UCharacterMaterialEditConfigSet* GetOwningConfigSet() const;

	/**
	 * The parameters of InTypes on the reference materials of InSlots (from the owning config set), sorted. Backs parameter
	 * comboboxes; loads the reference materials.
	 */
	TArray<FName> GetSlotParameterOptions(TConstArrayView<FCharacterMaterialMeshSlot> InSlots, TConstArrayView<EMaterialParameterType> InTypes,
		bool bInGlobalParametersOnly = false) const;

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

	/** Leaf value structs that have no mapping kind of their own, for a texture synthesis entry's PropertyName combobox. */
	UFUNCTION()
	TArray<FName> GetTextureSynthesisPropertyOptions() const;
};

#undef UE_API
