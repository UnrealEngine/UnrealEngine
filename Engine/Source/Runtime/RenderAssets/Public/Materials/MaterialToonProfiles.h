// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "MaterialToonProfiles.generated.h"

#define UE_API RENDERASSETS_API

class UToonProfile;

USTRUCT(ScriptPackage=Engine)
struct FDefaultToonProfileEntry
{
	GENERATED_USTRUCT_BODY()

	FDefaultToonProfileEntry()
		: ToonProfile(nullptr)
		, ParameterName()
	{
	}

	FDefaultToonProfileEntry(ENoInit) {}

	/** The toon profile used for this parameter name. */
	UPROPERTY()
	TObjectPtr<UToonProfile> ToonProfile;

	/** The parameter name. Used for debugging and also to for quick matching of the entries. */
	UPROPERTY()
	FName ParameterName;
};

/**
 * The toon profiles of a material, one for each toon profile parameter of its graph.
 * Partial properties are saved in the order of the partial names. This name sorts right before MaterialInterfaceEngineData, so
 * ToonProfiles is saved right before NeuralProfile.
 */
UPARTIAL(UMaterialInterface)
struct FMaterialInterfaceEffectiveToonProfiles
{
	GENERATED_BODY()

	/** Toon Profile. For internal usage, not editable/visible */
	UPROPERTY()
	TArray<FDefaultToonProfileEntry> ToonProfiles;

	/** The profiles to render with: ToonProfiles for a material, those from the parent with the overrides applied for an instance. */
	UE_API TConstArrayView<FDefaultToonProfileEntry> GetResolvedProfiles() const;
};

/** The toon profiles a material instance renders with. */
UPARTIAL(UMaterialInstance)
struct FMaterialInstanceToonProfiles
{
	GENERATED_BODY()

	/**
	 * Stores the toon profiles from the parents, with overrides applied from this material instance.
	 */
	TArray<FDefaultToonProfileEntry> MaterialInstanceToonProfiles;

	/** Takes the toon profiles of the parent again and applies the toon profile parameters of this instance. Exported for tests. */
	UE_API void UpdateFromParent();
};

#undef UE_API
