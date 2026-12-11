// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/UhtEditorStructTestTypes.h"

#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

/**
 * An Engine struct and enum declared inside WITH_EDITOR register in the editor, and the struct's properties aren't
 * editor-only unless they are inside their own WITH_EDITORONLY_DATA.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUhtEditorStructTest, "System.Engine.UHT.EditorStruct", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUhtEditorStructTest::RunTest(const FString& Parameters)
{
	UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.UhtEditorStructTestStruct"));
	if (!TestNotNull(TEXT("The struct is registered at its Engine path"), Struct))
	{
		return false;
	}
	TestTrue(TEXT("It is the struct of the C++ type"), Struct == FUhtEditorStructTestStruct::StaticStruct());

	const FStructProperty* InnerProperty = CastField<FStructProperty>(Struct->FindPropertyByName(TEXT("Inner")));
	if (TestNotNull(TEXT("Inner property"), InnerProperty))
	{
		TestTrue(TEXT("Bound to the MaterialBuild struct"), InnerProperty->Struct == FUhtEditorClassTestStruct::StaticStruct());
		TestFalse(TEXT("Not editor-only"), InnerProperty->HasAnyPropertyFlags(CPF_EditorOnly));
	}
	const FProperty* EditorOnlyProperty = Struct->FindPropertyByName(TEXT("EditorOnlyValue"));
	if (TestNotNull(TEXT("Property inside its own WITH_EDITORONLY_DATA"), EditorOnlyProperty))
	{
		TestTrue(TEXT("It stays editor-only"), EditorOnlyProperty->HasAnyPropertyFlags(CPF_EditorOnly));
	}

	UScriptStruct* Derived = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.UhtEditorStructTestDerived"));
	TestTrue(TEXT("The derived struct is registered with its parent"), Derived != nullptr && Derived->GetSuperStruct() == Struct);

	UEnum* Enum = FindObject<UEnum>(nullptr, TEXT("/Script/Engine.EUhtEditorEnumTest"));
	if (TestNotNull(TEXT("The enum is registered at its Engine path"), Enum))
	{
		TestTrue(TEXT("It is the enum of the C++ type"), Enum == StaticEnum<EUhtEditorEnumTest>());
		TestEqual(TEXT("Its second value"), Enum->GetValueByNameString(TEXT("Second")), static_cast<int64>(EUhtEditorEnumTest::Second));
	}
	if (Derived != nullptr)
	{
		const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Derived->FindPropertyByName(TEXT("Enum")));
		TestTrue(TEXT("The derived struct's enum property is bound to the enum"), EnumProperty != nullptr && EnumProperty->GetEnum() == Enum);
	}

	UClass* Class = UUhtEditorStructTestObject::StaticClass();
	const FStructProperty* StructProperty = CastField<FStructProperty>(Class->FindPropertyByName(TEXT("Struct")));
	TestTrue(TEXT("The class's struct property is bound to the derived struct"), StructProperty != nullptr && StructProperty->Struct == Derived);
	const FArrayProperty* EnumsProperty = CastField<FArrayProperty>(Class->FindPropertyByName(TEXT("Enums")));
	const FEnumProperty* InnerEnumProperty = EnumsProperty != nullptr ? CastField<FEnumProperty>(EnumsProperty->Inner) : nullptr;
	TestTrue(TEXT("The class's enum array is bound to the enum"), InnerEnumProperty != nullptr && InnerEnumProperty->GetEnum() == Enum);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
