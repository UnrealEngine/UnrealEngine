// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "INiagaraEditorTypeUtilities.h"
#include "NiagaraAssetTagDefinitions.h"
#include "NiagaraClipboard.h"
#include "NiagaraEditorModule.h"
#include "NiagaraTypes.h"
#include "NiagaraVariant.h"
#include "UObject/Class.h"

namespace NiagaraEnumTypeEditorUtilitiesTests
{
	TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> GetEnumUtilities(FAutomationTestBase& Test, const FNiagaraTypeDefinition& Type)
	{
		TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> Utilities = FNiagaraEditorModule::Get().GetTypeUtilities(Type);
		if (!Test.TestTrue(TEXT("Enum type provides pin default handling"), Utilities.IsValid() && Utilities->CanHandlePinDefaults()))
		{
			return nullptr;
		}
		return Utilities;
	}

	FNiagaraVariable MakeEnumVariable(const FNiagaraTypeDefinition& Type, int32 Value)
	{
		FNiagaraVariable Variable(Type, TEXT("TestEnum"));
		Variable.AllocateData();
		FNiagaraInt32 IntValue;
		IntValue.Value = Value;
		Variable.SetValue<FNiagaraInt32>(IntValue);
		return Variable;
	}

	void TestPinDefaultRoundTrip(FAutomationTestBase& Test, const INiagaraEditorTypeUtilities& Utilities, const FNiagaraTypeDefinition& Type, int32 Value, const FString& ExpectedString)
	{
		const FString PinDefault = Utilities.GetPinDefaultStringFromValue(MakeEnumVariable(Type, Value));
		Test.TestEqual(FString::Printf(TEXT("Pin default string for %d"), Value), PinDefault, ExpectedString);

		FNiagaraVariable Parsed(Type, TEXT("TestEnum"));
		if (Test.TestTrue(FString::Printf(TEXT("Pin default string '%s' parses"), *PinDefault), Utilities.SetValueFromPinDefaultString(PinDefault, Parsed)))
		{
			Test.TestEqual(FString::Printf(TEXT("Pin default string '%s' value"), *PinDefault), Parsed.GetValue<FNiagaraInt32>().Value, Value);
		}
	}

	void TestClipboardRoundTrip(FAutomationTestBase& Test, const INiagaraEditorTypeUtilities& Utilities, const FNiagaraTypeDefinition& Type, int32 Value)
	{
		const FNiagaraVariable Source = MakeEnumVariable(Type, Value);
		FNiagaraClipboardPortableValue PortableValue;
		if (!Test.TestTrue(FString::Printf(TEXT("Clipboard export of %d"), Value),
			Utilities.TryUpdateClipboardPortableValueFromTypedValue(Type, FNiagaraVariant(Source.GetData(), Source.GetSizeInBytes()), PortableValue)))
		{
			return;
		}

		FNiagaraVariant Imported;
		if (Test.TestTrue(FString::Printf(TEXT("Clipboard import of '%s'"), *PortableValue.ValueString), Utilities.TryUpdateTypedValueFromClipboardPortableValue(PortableValue, Type, Imported)))
		{
			FNiagaraVariable ImportedVariable(Type, TEXT("TestEnum"));
			ImportedVariable.SetData(Imported.GetBytes());
			Test.TestEqual(FString::Printf(TEXT("Clipboard value of '%s'"), *PortableValue.ValueString), ImportedVariable.GetValue<FNiagaraInt32>().Value, Value);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraEnumTypeEditorUtilitiesBitflagsTest,
	"Niagara.Editor.TypeUtilities.Enum.Bitflags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraEnumTypeEditorUtilitiesBitflagsTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraEnumTypeEditorUtilitiesTests;

	// meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor) with Emitters = 1, Systems = 2, Scripts = 4.
	UEnum* Enum = StaticEnum<ENiagaraAssetLibraryAssetTypes>();
	const FNiagaraTypeDefinition Type(Enum);
	TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> Utilities = GetEnumUtilities(*this, Type);
	if (!Utilities.IsValid())
	{
		return false;
	}

	const int32 Emitters = static_cast<int32>(ENiagaraAssetLibraryAssetTypes::Emitters);
	const int32 Systems = static_cast<int32>(ENiagaraAssetLibraryAssetTypes::Systems);
	const int32 Scripts = static_cast<int32>(ENiagaraAssetLibraryAssetTypes::Scripts);

	TestPinDefaultRoundTrip(*this, *Utilities, Type, Systems, TEXT("Systems"));
	TestPinDefaultRoundTrip(*this, *Utilities, Type, Emitters | Systems, TEXT("Emitters | Systems"));
	TestPinDefaultRoundTrip(*this, *Utilities, Type, Emitters | Scripts, TEXT("Emitters | Scripts"));
	TestPinDefaultRoundTrip(*this, *Utilities, Type, Emitters | Systems | Scripts, TEXT("Emitters | Systems | Scripts"));
	TestPinDefaultRoundTrip(*this, *Utilities, Type, 0, TEXT("0"));

	TestClipboardRoundTrip(*this, *Utilities, Type, Emitters | Scripts);

	const FString ExpectedDisplayText = FString::Printf(TEXT("%s | %s"), *Enum->GetDisplayNameTextByValue(Emitters).ToString(), *Enum->GetDisplayNameTextByValue(Systems).ToString());
	TestEqual(TEXT("Stack display text for a combined value"), Utilities->GetStackDisplayText(MakeEnumVariable(Type, Emitters | Systems)).ToString(), ExpectedDisplayText);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraEnumTypeEditorUtilitiesPlainEnumTest,
	"Niagara.Editor.TypeUtilities.Enum.PlainEnum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraEnumTypeEditorUtilitiesPlainEnumTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraEnumTypeEditorUtilitiesTests;

	UEnum* Enum = StaticEnum<ENiagaraExecutionState>();
	const FNiagaraTypeDefinition Type(Enum);
	TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> Utilities = GetEnumUtilities(*this, Type);
	if (!Utilities.IsValid())
	{
		return false;
	}

	const int32 Inactive = static_cast<int32>(ENiagaraExecutionState::Inactive);
	TestPinDefaultRoundTrip(*this, *Utilities, Type, Inactive, TEXT("Inactive"));
	TestClipboardRoundTrip(*this, *Utilities, Type, Inactive);
	TestEqual(TEXT("Stack display text"), Utilities->GetStackDisplayText(MakeEnumVariable(Type, Inactive)).ToString(), Enum->GetDisplayNameTextByValue(Inactive).ToString());

	// Bitfield and raw integer strings are only accepted for bitflags enums.
	FNiagaraVariable Parsed(Type, TEXT("TestEnum"));
	TestFalse(TEXT("Combined string is rejected"), Utilities->SetValueFromPinDefaultString(TEXT("Active | Inactive"), Parsed));
	TestFalse(TEXT("Integer string is rejected"), Utilities->SetValueFromPinDefaultString(TEXT("1"), Parsed));
	return !HasAnyErrors();
}

#endif
