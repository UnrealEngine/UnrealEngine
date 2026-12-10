// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "UObject/NameTypes.h"

#include "TakesCVarSet.generated.h"

/**
 * Simple struct around a set of CVar names.
 * This struct is required to allow details customization and control when defining cvars to record.
 */
USTRUCT()
struct FTakesCVarSet
{
	GENERATED_BODY()

	/** The CVars stored in this set. Held as names so two entries cannot refer to the same console variable in different cases. */
	UPROPERTY(EditAnywhere, Category = "CVars")
	TSet<FName> CVars;
};
