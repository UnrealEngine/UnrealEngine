// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MassNetEditorHelpers.generated.h"

/**
 * Editor-only helpers for the MassIrisReplication plugin. Each UFUNCTION is callable from
 * UPROPERTY meta=(GetOptions="MassIrisReplicationEditor.MassNetEditorHelpers.<Func>") to drive
 * searchable Details-panel dropdowns without writing a property type customization.
 */
UCLASS(MinimalAPI)
class UMassNetEditorHelpers : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Returns the list of Mass-prefixed prioritizer profile names registered in
	 * [/Script/IrisCore.NetObjectPrioritizerDefinitions]. "None" is always included
	 * as the first entry so the dropdown can express "leave class-config default in place".
	 */
	UFUNCTION()
	static MASSIRISREPLICATIONEDITOR_API TArray<FString> GetMassPrioritizerProfiles();
};
