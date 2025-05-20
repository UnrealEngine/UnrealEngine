// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#include "TestHarness.h"
#include "TestObject.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

TEST_CASE("CoreUObject::UFunction::Basic", "[CoreUObject]")
{
    FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName("/Memory/UFunctionBasic"));
    UPackage* Package = NewObject<UPackage>(nullptr, UPackage::StaticClass(), PackageName);
    UTestObject* Obj = NewObject<UTestObject>(Package, "TestObject");

    int32 Value = Obj->GetBPOverrideableValue();
    int32 Value2 = Obj->GetBPOverrideableValue_Implementation();
    CHECK_EQUAL(Value, Value2);
}