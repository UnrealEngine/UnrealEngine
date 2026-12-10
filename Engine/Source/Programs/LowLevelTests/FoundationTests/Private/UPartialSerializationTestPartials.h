// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UPartialSerializationTestClasses.h"
#include "UPartialSerializationTestPartials.generated.h"

// Element of an array in a partial, with containers and an object reference of its own like the structs games keep in partials
USTRUCT()
struct FPartialSerializationTestEntry
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	TArray<int32> Values;

	UPROPERTY()
	TMap<FName, float> Weights;

	UPROPERTY()
	TObjectPtr<UObject> Object = nullptr;
};

UPARTIAL(UPartialSerializationOwnerObject)
struct FPartialSerializationTestPartial
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FPartialSerializationTestEntry> Entries;

	UPROPERTY()
	int32 PartialValue = 5;

	UPROPERTY()
	FString PartialString = TEXT("PartialDefault");

	UPROPERTY(Transient)
	TObjectPtr<UObject> TransientObject = nullptr;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	int32 EditorOnlyValue = 7;
#endif

	// Follows the editor-only property, so loading it checks that skipping the editor-only property keeps the data in sync
	UPROPERTY()
	int32 ValueAfterEditorOnly = 9;
};
