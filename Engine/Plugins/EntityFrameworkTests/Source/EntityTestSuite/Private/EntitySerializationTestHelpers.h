// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Save/load helpers for entity serialization tests — self-contained so that
// EntityTestSuite does not need to depend on the SerializationTest plugin.
// Todo: look into unifying FEntitySerializationTestHelpers and FCommonTestHelpers 
// so that we don't have this code duplication

#include "Containers/UnrealString.h"
#include "Misc/Build.h"
#include "UObject/ObjectPtr.h"

class UObject;

/*
 * Enables the Ness save/load helpers and the Ness pass of the prefab tests.
 * NOTE: For now, before enabling this you have to add the following Ness dependencies:
 * NessEngine in:
 * Engine/Plugins/EntityFrameworkTests/EntityFrameworkTests.uplugin
 * and NessUObject in:
 * Engine/Plugins/EntityFrameworkTests/Source/EntityTestSuite/EntityTestSuite.Build.cs
 * Running the Ness tests requires the '-ness' command line argument.
 */
#define ENTITY_SERIALIZATION_TEST_ENABLE_NESS 0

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

#if ENTITY_SERIALIZATION_TEST_ENABLE_NESS
	static FString SaveObjectToNessPackage(UObject& ObjectToSave);
	static UObject* LoadObjectFromNessPackage(const FString& Filename, const FString& NewObjectName);
#endif
};

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
