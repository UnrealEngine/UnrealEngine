// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Curves/CurveFloat.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/ObjectLibrary.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintPreloadGarbageSubobjectTest, "System.Core.Cooker.BlueprintPreload.GarbageSubobjectIsNotADependency", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintPreloadGarbageSubobjectTest::RunTest(const FString& Parameters)
{
	UBlueprintGeneratedClass* Class = NewObject<UBlueprintGeneratedClass>(GetTransientPackage(), NAME_None, RF_Transient);
	Class->SetSuperStruct(UObject::StaticClass());
	Class->Bind();
	Class->StaticLink(true);
	UObject* CDO = Class->GetDefaultObject();
	if (!TestNotNull(TEXT("The test class has a class default object"), CDO))
	{
		return true;
	}

	// Stands in for a default subobject that a native constructor destroyed: it stays on the CDO as garbage until the next GC.
	UCurveFloat* DestroyedSubobject = NewObject<UCurveFloat>(CDO, FName("Destroyed"), RF_DefaultSubObject | RF_ArchetypeObject | RF_Transient);
	DestroyedSubobject->MarkAsGarbage();
	UObjectLibrary* LiveSubobject = NewObject<UObjectLibrary>(CDO, FName("Live"), RF_DefaultSubObject | RF_ArchetypeObject | RF_Transient);

	TArray<UObject*> Dependencies;
	Class->GetPreloadDependencies(Dependencies);
	TestTrue(TEXT("A live default subobject's class is a preload dependency"), Dependencies.Contains(UObjectLibrary::StaticClass()));
	TestFalse(TEXT("A garbage default subobject's class is not a preload dependency"), Dependencies.Contains(UCurveFloat::StaticClass()));

	LiveSubobject->MarkAsGarbage();
	CDO->MarkAsGarbage();
	Class->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
