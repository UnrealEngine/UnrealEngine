// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Save/load helpers for entity serialization tests — self-contained so that
// EntityTestSuite does not need to depend on the SerializationTest plugin.
// Todo: look into unifying FEntitySerializationTestHelpers and FCommonTestHelpers 
// so that we don't have this code duplication

#include "Containers/UnrealString.h"
#include "Misc/Build.h"
#include "UObject/ObjectPtr.h"

class UObject;

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

struct FEntitySerializationTestHelpers
{
	static FString SaveObjectToPackage(UObject& ObjectToSave);
	static UObject* LoadObjectFromPackage(const FString& Filename, const FString& NewObjectName);

	static TObjectPtr<UObject> PIEDuplicatedObject;
	static FString SaveObjectToT3DString(UObject& ObjectToSave);
	static UObject* LoadObjectFromT3DString(const FString& PasteString, const FString& NewObjectName);

	static FString SaveObjectForPIEDuplication(UObject& ObjectToSave);
	static UObject* LoadObjectForPIEDuplication(const FString& ObjectNameToDuplicate, const FString& NewObjectName);

	static FString SaveObjectWithNormalDuplication(UObject& ObjectToSave);
	static UObject* LoadObjectFromNormalDuplication(const FString& Filename, const FString& NewObjectName);
};

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
