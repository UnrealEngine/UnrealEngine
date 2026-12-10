// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "UObject/Object.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "InputTestTypes.generated.h"

class UEnhancedPlayerInput;
class UInputAction;

// Counts the callbacks that tests cannot bind with a lambda: legacy UInputComponent key bindings, debug key
// bindings and dynamic user settings delegates.
UCLASS(hidedropdown, NotBlueprintable, NotBlueprintType)
class UInputTestEventCounter : public UObject
{
	GENERATED_BODY()

public:
	int32 LegacyKeyCount = 0;
	int32 DebugKeyCount = 0;
	int32 SettingsChangedCount = 0;

	void OnLegacyKey()
	{
		++LegacyKeyCount;
	}

	void OnDebugKey(FKey /*Key*/, FInputActionValue /*Value*/)
	{
		++DebugKeyCount;
	}

	UFUNCTION()
	void OnSettingsChanged(UEnhancedInputUserSettings* Settings)
	{
		++SettingsChangedCount;
	}
};

// Returns a full 3D value whatever the action type, to prove that the modifier chain keeps the action's value type.
UCLASS(hidedropdown, NotBlueprintable, NotBlueprintType)
class UTestWidenValueModifier : public UInputModifier
{
	GENERATED_BODY()

protected:
	virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override
	{
		return FInputActionValue(EInputActionValueType::Axis3D, FVector(CurrentValue.Get<FVector>().X, 2.0, 3.0));
	}
};

// Mapping context that is filtered by a custom input mode query.
UCLASS(hidedropdown, NotBlueprintable, NotBlueprintType)
class UTestInputModeMappingContext : public UInputMappingContext
{
	GENERATED_BODY()

public:
	void SetCustomInputModeQuery(const FGameplayTagQuery& Query)
	{
		InputModeFilterOptions = EMappingContextInputModeFilterOptions::UseCustomQuery;
		InputModeQueryOverride = Query;
	}
};

// Mapping context that opts out of input mode filtering and can hold per key profile override mappings.
UCLASS(hidedropdown, NotBlueprintable, NotBlueprintType)
class UTestProfileOverrideMappingContext : public UInputMappingContext
{
	GENERATED_BODY()

public:
	UTestProfileOverrideMappingContext()
	{
		InputModeFilterOptions = EMappingContextInputModeFilterOptions::DoNotFilter;
	}

	FEnhancedActionKeyMapping& AddProfileOverrideMapping(const FString& ProfileId, const UInputAction* Action, const FKey& Key)
	{
		return MappingProfileOverrides.FindOrAdd(ProfileId).Mappings.Add_GetRef(FEnhancedActionKeyMapping(Action, Key));
	}
};
