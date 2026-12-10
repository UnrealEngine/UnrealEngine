// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "UObject/UnrealType.h" // EPropertyChangeType
#include "UObject/WeakObjectPtrTemplates.h"

#include "EditChangeInfoColumns.generated.h"

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "This API may change") FEditChangeInfoObjectColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<const UObject> Object;
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "This API may change") FEditChangeInfoChangeTypeColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	//~ If we want to make this a UPROPERTY, it would need to be a uint32 because EPropertyChangeType::Type
	//~  is not a proper enum, so UHT doesn't like it
	EPropertyChangeType::Type ChangeType = EPropertyChangeType::Unspecified;
};

