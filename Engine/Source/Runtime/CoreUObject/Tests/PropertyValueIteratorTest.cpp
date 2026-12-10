// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "PropertyValueIteratorTestObject.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace UE::CoreUObject::PropertyValueIteratorTest
{
	/** Return the GetPropertyPathDebugString of each value of type PropertyType in InObject */
	template<typename PropertyType>
	TSet<FString> GetPropertyPaths(const UObject* InObject)
	{
		TSet<FString> PropertyPaths;
		for (TPropertyValueIterator<PropertyType> It(InObject->GetClass(), InObject); It; ++It)
		{
			PropertyPaths.Add(It.GetPropertyPathDebugString());
		}
		return PropertyPaths;
	}
}

TEST_CASE_NAMED(FPropertyValueIteratorTestMapPath, "UE::CoreUObject::PropertyValueIterator::MapPath", "[Core][UObject][SmokeFilter]")
{
	using namespace UE::CoreUObject::PropertyValueIteratorTest;

	UPackage* const TestPackage = NewObject<UPackage>(nullptr, FName("/Engine/TestPackage"), RF_Transient);
	UPropertyValueIteratorTestObject* const Object = NewObject<UPropertyValueIteratorTestObject>(TestPackage);
	FPropertyValueIteratorTestStruct StructValue;
	StructValue.Number = 2;
	FPropertyValueIteratorTestStruct StructKey;
	StructKey.Number = 3;

	Object->NameToIntMap.Add(FName("Rock"), 1);
	Object->NameToStructMap.Add(FName("Rock"), StructValue);
	Object->StructToIntMap.Add(StructKey, 4);

	// A path holds the key of its pair between brackets, then .Key when it goes through the key, then the path inside a struct
	const TSet<FString> IntPaths = GetPropertyPaths<FIntProperty>(Object);
	CHECK(IntPaths.Num() == 4);
	CHECK(IntPaths.Contains(TEXT("NameToIntMap[Rock]")));
	CHECK(IntPaths.Contains(TEXT("NameToStructMap[Rock].Number")));
	CHECK(IntPaths.Contains(TEXT("StructToIntMap[(Number=3)]")));
	CHECK(IntPaths.Contains(TEXT("StructToIntMap[(Number=3)].Key.Number")));

	const TSet<FString> NamePaths = GetPropertyPaths<FNameProperty>(Object);
	CHECK(NamePaths.Num() == 2);
	CHECK(NamePaths.Contains(TEXT("NameToIntMap[Rock].Key")));
	CHECK(NamePaths.Contains(TEXT("NameToStructMap[Rock].Key")));
}

TEST_CASE_NAMED(FPropertyValueIteratorTestNestedContainerPath, "UE::CoreUObject::PropertyValueIterator::NestedContainerPath", "[Core][UObject][SmokeFilter]")
{
	using namespace UE::CoreUObject::PropertyValueIteratorTest;

	UPackage* const TestPackage = NewObject<UPackage>(nullptr, FName("/Engine/TestPackageNestedContainerPath"), RF_Transient);
	UPropertyValueIteratorNestedContainerTestObject* const Object = NewObject<UPropertyValueIteratorNestedContainerTestObject>(TestPackage);

	Object->OptionalIntArray.Add(1);
	Object->NameToOptionalIntMap.Add(FName("Rock"), 2);
	Object->IntArrayOptional.Emplace(TArray<int32>{ 3 });

	// The path writes the index or the ? of the inner container after the index or the ? of its outer container
	const TSet<FString> IntPaths = GetPropertyPaths<FIntProperty>(Object);
	CHECK(IntPaths.Num() == 3);
	CHECK(IntPaths.Contains(TEXT("OptionalIntArray[0]?")));
	CHECK(IntPaths.Contains(TEXT("NameToOptionalIntMap[Rock]?")));
	CHECK(IntPaths.Contains(TEXT("IntArrayOptional?[0]")));
}

#if WITH_EDITORONLY_DATA
TEST_CASE_NAMED(FPropertyValueIteratorTestMapKeyDisplayPath, "UE::CoreUObject::PropertyValueIterator::MapKeyDisplayPath", "[Core][UObject][SmokeFilter]")
{
	UPackage* const TestPackage = NewObject<UPackage>(nullptr, FName("/Engine/TestPackageMapKeyDisplayPath"), RF_Transient);
	UPropertyValueIteratorTestObject* const Object = NewObject<UPropertyValueIteratorTestObject>(TestPackage);
	UObject* const KeyObject = NewObject<UPropertyValueIteratorTestObject>(TestPackage, FName("Rock"));

	Object->ObjectToIntMap.Add(KeyObject, 1);
	Object->SoftObjectToIntMap.Add(TSoftObjectPtr<UObject>(FSoftObjectPath(TEXT("/Engine/NotLoaded/SM_Fence.SM_Fence"))), 2);

	// The display path shows the name of an object key, also for a soft object which is not loaded. The debug path keeps the class and path
	TSet<FString> DisplayPaths;
	TSet<FString> DebugPaths;
	for (TPropertyValueIterator<FObjectPropertyBase> It(Object->GetClass(), Object); It; ++It)
	{
		DisplayPaths.Add(It.GetPropertyPathDisplayString());
		DebugPaths.Add(It.GetPropertyPathDebugString());
	}
	CHECK(DisplayPaths.Num() == 2);
	CHECK(DisplayPaths.Contains(TEXT("Object To Int Map[Rock].Key")));
	CHECK(DisplayPaths.Contains(TEXT("Soft Object To Int Map[SM_Fence].Key")));
	CHECK(DebugPaths.Contains(FString::Printf(TEXT("ObjectToIntMap[%s].Key"), *FObjectPropertyBase::GetExportPath(KeyObject))));
}
#endif // WITH_EDITORONLY_DATA

#endif // WITH_TESTS
