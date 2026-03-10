// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "ToolsetRegistry/EditorAppToolset.h"
#include "ToolsetRegistry/JsonConversion.h"


#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	template<typename CVarTypeT>
	struct FCVarTestFixture
	{
		FCVarTestFixture(const CVarTypeT& InitialValue) :
			CVarNamespace(TEXT("toolset.")),
			CVarName(FString::Printf(TEXT("%stest.TestString"), *CVarNamespace)),
			CVar(*CVarName, InitialValue, TEXT("A test cvar."))
		{
		}

		TSharedPtr<FJsonObject> FindCVarJsonData() const
		{
			TSharedPtr<FJsonObject> CVarJsonData =
				UE::ToolsetRegistry::Internal::JsonStringToJsonObject(
					UEditorAppToolset::SearchCVars(CVarNamespace));
			if (!CVarJsonData)
			{
				return nullptr;
			}
			const TSharedPtr<FJsonObject>* CommandJson = nullptr;
			CVarJsonData->TryGetObjectField(CVarName, CommandJson);
			return CommandJson ? *CommandJson : nullptr;
		}

		FString CVarNamespace;
		FString CVarName;
		TAutoConsoleVariable<CVarTypeT> CVar;
	};
}

BEGIN_DEFINE_SPEC(FEditorAppToolsetSpec, "AI.ToolsetRegistry.EditorAppToolsetSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FEditorAppToolsetSpec)

void FEditorAppToolsetSpec::Define()
{
	It(TEXT("Can find a bool cvar"), [this]()
	{
		FCVarTestFixture<bool> Fixture(true);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		bool Value = false;
		TestTrue("CVar", CommandJson->TryGetBoolField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetBool());
	});

	It(TEXT("Can find an int cvar"), [this]()
	{
		FCVarTestFixture<int> Fixture(5);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		int32 Value = 0;
		TestTrue("CVar", CommandJson->TryGetNumberField(FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetInt());
	});

	It(TEXT("Can find an float cvar"), [this]()
	{
		FCVarTestFixture<float> Fixture(5.0);
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		float Value = 0;
		TestTrue("CVar", CommandJson->TryGetNumberField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetFloat());
	});

	It(TEXT("Can find an string cvar"), [this]()
	{
		FCVarTestFixture<FString> Fixture(TEXT("testy"));
		TSharedPtr<FJsonObject> CommandJson = Fixture.FindCVarJsonData();
		TestTrue("CVar", CommandJson.IsValid());
		if (!CommandJson)
		{
			return;
		}
		TestEqual("CVar", CommandJson->GetStringField(
			FString(TEXT("help"))), Fixture.CVar->GetHelp());
		FString Value;
		TestTrue("CVar", CommandJson->TryGetStringField(
			FString(TEXT("value")), Value));
		TestEqual("CVar", Value, Fixture.CVar->AsVariable()->GetString());
	});

	It(TEXT("Can get default values from cvars"), [this]()
	{
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		FString CVarName(TEXT("toolset.test.TestBit"));
		static uint8 Force0Mask[1] = { 0 };
		static uint8 Force1Mask[1] = { 0 };
		const uint32 BitNumber = 0;
		IConsoleVariable* CVar = ConsoleManager.RegisterConsoleVariableBitRef(
			*CVarName, TEXT("MyFlag"), BitNumber, Force0Mask, Force1Mask, TEXT("Test"));
		TestTrue("CVar", !UEditorAppToolset::SearchCVars(CVarName).IsEmpty());
		ConsoleManager.UnregisterConsoleObject(CVar);
	});


	It(TEXT("Skips disabled cvar"), [this]()
	{
		FString CVarName(TEXT("toolset.test.TestDisabled"));
		TAutoConsoleVariable<bool> CVar(*CVarName, true, TEXT("A disabled cvar."), ECVF_Unregistered);
		FString CVarJsonString = UEditorAppToolset::SearchCVars(CVarName);
		TSharedPtr<FJsonObject> CVarJsonData = UE::ToolsetRegistry::Internal::JsonStringToJsonObject(CVarJsonString);
		TestTrue("CVar", CVarJsonData.IsValid());
		TestEqual("CVar", CVarJsonData->Values.Num(), 0);
	});
}

#endif
