// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "UObject/SoftObjectPtr.h"

#include "CharacterMaterialOverrideState.generated.h"

class UMaterialInterface;

/** A slot the Material Overrides tool offers, with the label shown for it. */
USTRUCT(BlueprintType)
struct FCharacterMaterialOverrideSlotInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Material Overrides")
	FCharacterMaterialMeshSlot Slot;

	UPROPERTY(BlueprintReadOnly, Category = "Material Overrides")
	FText Label;
};

/** What the Material Edit tools may write to a slot whose override is applied. */
USTRUCT(BlueprintType)
struct FCharacterMaterialSlotRestriction
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Material Overrides")
	FCharacterMaterialMeshSlot Slot;

	/** False when the override does not inherit parameters, so edits must leave the slot alone. */
	UPROPERTY(BlueprintReadOnly, Category = "Material Overrides")
	bool bAcceptsEdits = true;

	/** Parameters edits must not write while the override inherits parameters. */
	UPROPERTY(BlueprintReadOnly, Category = "Material Overrides")
	TArray<FName> SkippedParameters;
};

/** An authored material override for a logical slot on a reference mesh. */
USTRUCT(BlueprintType)
struct FCharacterMaterialOverride
{
	GENERATED_BODY()

	/** Stable mesh and logical slot names from the material-edit config set's MaterialOverrides. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Material Overrides")
	FCharacterMaterialMeshSlot Slot;

	/** Disabling an override preserves its material and parameter-inheritance settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material Overrides")
	bool bEnabled = true;

	/** Unset means use the normal appearance material. Never stores a transient preview MID. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material Overrides")
	TSoftObjectPtr<UMaterialInterface> Material;

	/** Replay Material Edit parameter states onto the override; otherwise use it as authored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material Overrides")
	bool bInheritParameters = false;

	bool operator==(const FCharacterMaterialOverride& InOther) const = default;
};

/** Persistent overrides, independent of appearance selection and Material Edit parameter states. */
USTRUCT(BlueprintType)
struct FCharacterMaterialOverrideState
{
	GENERATED_BODY()

	/** Empty preserves normal materials. Entries for unavailable slots remain saved but inactive. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material Overrides")
	TArray<FCharacterMaterialOverride> Overrides;

	bool operator==(const FCharacterMaterialOverrideState& InOther) const = default;
};
