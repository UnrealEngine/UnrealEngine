// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "INiagaraEditorTypeUtilities.h"
#include "NiagaraEditorModule.h"
#include "NiagaraTypes.h"
#include "SNiagaraParameterEditor.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"

namespace NiagaraParameterEditorTests
{
	template<typename T>
	bool RoundTrip(FAutomationTestBase& Test, const FNiagaraTypeDefinition& Type, const T& Expected)
	{
		TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> Utilities = FNiagaraEditorModule::Get().GetTypeUtilities(Type);
		if (!Test.TestTrue(TEXT("Type provides an editor"), Utilities.IsValid() && Utilities->CanCreateParameterEditor()))
		{
			return false;
		}

		TSharedPtr<SNiagaraParameterEditor> Editor = Utilities->CreateParameterEditor(Type);
		if (!Test.TestTrue(TEXT("Parameter editor was created"), Editor.IsValid())
			|| !Test.TestEqual(TEXT("Fixture payload size matches reflected type"), Type.GetScriptStruct()->GetStructureSize(), static_cast<int32>(sizeof(T))))
		{
			return false;
		}

		FInstancedStruct Source(Type.GetScriptStruct());
		Type.GetScriptStruct()->CopyScriptStruct(Source.GetMutableMemory(), &Expected);
		FInstancedStruct Destination(Type.GetScriptStruct());
		Editor->UpdateInternalValueFromStruct(FConstStructView(Source));
		Editor->UpdateStructFromInternalValue(FStructView(Destination));
		Test.TestTrue(TEXT("Owned value roundtrip"), FMemory::Memcmp(Destination.GetMemory(), &Expected, sizeof(T)) == 0);

		T BorrowedValue{};
		TSharedPtr<SNiagaraParameterEditor> BorrowedEditor = Utilities->CreateParameterEditor(Type);
		if (!Test.TestTrue(TEXT("Independent borrowed-value editor was created"), BorrowedEditor.IsValid()))
		{
			return false;
		}

		BorrowedEditor->UpdateInternalValueFromStruct(FConstStructView(Type.GetScriptStruct(), reinterpret_cast<const uint8*>(&Expected)));
		BorrowedEditor->UpdateStructFromInternalValue(FStructView(Type.GetScriptStruct(), reinterpret_cast<uint8*>(&BorrowedValue)));
		Test.TestTrue(TEXT("Borrowed storage receives edits"), FMemory::Memcmp(&BorrowedValue, &Expected, sizeof(T)) == 0);
		Test.TestTrue(TEXT("Read-only source remains unchanged"), FMemory::Memcmp(Source.GetMemory(), &Expected, sizeof(T)) == 0);
		return !Test.HasAnyErrors();
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraParameterEditorStructViewTest,
	"Niagara.Editor.ParameterEditor.StructViews",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraParameterEditorStructViewTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Type : { TEXT("Float"), TEXT("Integer"), TEXT("Bool"), TEXT("Enum"), TEXT("Color"),
		TEXT("Vector2"), TEXT("Vector3"), TEXT("Position"), TEXT("Vector4"), TEXT("Quaternion") })
	{
		OutBeautifiedNames.Add(Type);
		OutTestCommands.Add(Type);
	}
}

bool FNiagaraParameterEditorStructViewTest::RunTest(const FString& Parameters)
{
	if (Parameters == TEXT("Float"))
	{
		FNiagaraFloat Value;
		Value.Value = 13.25f;
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetFloatDef(), Value);
	}

	if (Parameters == TEXT("Integer") || Parameters == TEXT("Enum"))
	{
		FNiagaraInt32 Value;
		Value.Value = 1;
		// Exercise the native Niagara enum's int32 carrier as well as an ordinary integer.
		const FNiagaraTypeDefinition Type = Parameters == TEXT("Enum")
			? FNiagaraTypeDefinition(StaticEnum<ENiagaraExecutionState>()) : FNiagaraTypeDefinition::GetIntDef();
		return NiagaraParameterEditorTests::RoundTrip(*this, Type, Value);
	}

	if (Parameters == TEXT("Bool"))
	{
		FNiagaraBool Value;
		Value.SetValue(true);
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetBoolDef(), Value);
	}

	if (Parameters == TEXT("Color"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetColorDef(), FLinearColor(0.25f, 0.5f, 0.75f, 1.0f));
	}

	if (Parameters == TEXT("Vector2"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetVec2Def(), FVector2f(2.0f, -3.0f));
	}

	if (Parameters == TEXT("Vector3"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetVec3Def(), FVector3f(2.0f, -3.0f, 4.0f));
	}

	if (Parameters == TEXT("Position"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetPositionDef(), FNiagaraPosition(2.0f, -3.0f, 4.0f));
	}

	if (Parameters == TEXT("Vector4"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetVec4Def(), FVector4f(2.0f, -3.0f, 4.0f, 5.0f));
	}

	if (Parameters == TEXT("Quaternion"))
	{
		return NiagaraParameterEditorTests::RoundTrip(*this, FNiagaraTypeDefinition::GetQuatDef(), FQuat4f(0.5f, 0.5f, 0.5f, 0.5f));
	}

	AddError(TEXT("Unknown parameter-editor test case"));
	return false;
}

#endif
