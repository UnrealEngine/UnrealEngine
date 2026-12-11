// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/UhtEditorPartialTestTypes.h"

#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

/**
 * An Engine partial declared inside WITH_EDITOR adds its properties to its MaterialBuild owner class in the editor, and they
 * aren't editor-only unless they are inside their own WITH_EDITORONLY_DATA.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUhtEditorPartialTest, "System.Engine.UHT.EditorPartial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUhtEditorPartialTest::RunTest(const FString& Parameters)
{
	UClass* Class = UUhtEditorPartialTestOwner::StaticClass();
	TestTrue(TEXT("The owner is the MaterialBuild class"), Class == FindObject<UClass>(nullptr, TEXT("/Script/MaterialBuild.UhtEditorPartialTestOwner")));

	// GetPartial below is only safe when the partial is registered, which its properties on the owner class show
	const FProperty* PartialValueProperty = Class->FindPropertyByName(TEXT("PartialValue"));
	if (!TestNotNull(TEXT("The owner has the partial's property"), PartialValueProperty))
	{
		return false;
	}
	TestFalse(TEXT("Not editor-only"), PartialValueProperty->HasAnyPropertyFlags(CPF_EditorOnly));
	const FStructProperty* StructProperty = CastField<FStructProperty>(Class->FindPropertyByName(TEXT("Struct")));
	if (TestNotNull(TEXT("Struct property"), StructProperty))
	{
		TestTrue(TEXT("Bound to the MaterialBuild struct"), StructProperty->Struct == FUhtEditorClassTestStruct::StaticStruct());
	}
	const FObjectPropertyBase* OtherProperty = CastField<FObjectPropertyBase>(Class->FindPropertyByName(TEXT("Other")));
	if (TestNotNull(TEXT("Object property"), OtherProperty))
	{
		TestTrue(TEXT("Bound to the MaterialBuild class"), OtherProperty->PropertyClass == Class);
	}
	const FProperty* EditorOnlyProperty = Class->FindPropertyByName(TEXT("EditorOnlyValue"));
	if (TestNotNull(TEXT("Property inside its own WITH_EDITORONLY_DATA"), EditorOnlyProperty))
	{
		TestTrue(TEXT("It stays editor-only"), EditorOnlyProperty->HasAnyPropertyFlags(CPF_EditorOnly));
	}

	UUhtEditorPartialTestOwner* Object = NewObject<UUhtEditorPartialTestOwner>();
	FUhtEditorPartialTestData& Data = Object->GetPartial<FUhtEditorPartialTestData>();
	Data.PartialValue = 7;
	TestEqual(TEXT("The partial lives in the owner object"), *PartialValueProperty->ContainerPtrToValuePtr<int32>(Object), 7);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
