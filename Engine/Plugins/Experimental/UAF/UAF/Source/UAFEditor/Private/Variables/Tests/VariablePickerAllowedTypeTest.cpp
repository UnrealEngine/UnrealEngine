// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Variables/VariablePickerArgs.h"
#include "Variables/SVariablePickerCombo.h"
#include "Variables/SVariablePicker.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UAF::Editor
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariablePickerAllowedTypeParseTest, "Animation.UAF.Editor.VariablePicker.AllowedType.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVariablePickerAllowedTypeParseTest::RunTest(const FString& InParameters)
{
	struct FParseCase
	{
		const TCHAR* Metadata;
		bool bParses;
		FAnimNextParamType ExpectedType;
	};
	const FParseCase Cases[] =
	{
		{ TEXT(""), true, FAnimNextParamType() },
		{ TEXT("  "), true, FAnimNextParamType() },
		{ TEXT("float"), true, FAnimNextParamType::GetType<float>() },
		{ TEXT(" float "), true, FAnimNextParamType::GetType<float>() },
		{ TEXT("FVector"), true, FAnimNextParamType::GetType<FVector>() },
		{ TEXT("TArray<int32>"), true, FAnimNextParamType::GetType<TArray<int32>>() },
		{ TEXT("Float"), true, FAnimNextParamType::GetType<float>() },
		{ TEXT("flaot"), false, FAnimNextParamType() },
		{ TEXT("FNotAUAFTestType"), false, FAnimNextParamType() },
	};
	for (const FParseCase& ParseCase : Cases)
	{
		// Seeded with a valid type so a failed parse must clear it.
		FAnimNextParamType Type = FAnimNextParamType::GetType<bool>();
		TestEqual(FString::Printf(TEXT("'%s' parses"), ParseCase.Metadata), TryParseAllowedTypeMetadata(ParseCase.Metadata, Type), ParseCase.bParses);
		TestTrue(FString::Printf(TEXT("'%s' gives the expected type"), ParseCase.Metadata), Type == ParseCase.ExpectedType);
	}

	TestFalse(TEXT("Absent flag is unset"), IsMetadataFlagSet(false, FString()));
	TestTrue(TEXT("Valueless flag is set"), IsMetadataFlagSet(true, FString()));
	TestTrue(TEXT("Flag set to true is set"), IsMetadataFlagSet(true, TEXT("true")));
	TestTrue(TEXT("Flag value is case-insensitive"), IsMetadataFlagSet(true, TEXT("True")));
	TestFalse(TEXT("Flag set to false is unset"), IsMetadataFlagSet(true, TEXT("false")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariablePickerAllowedTypeFilterTest, "Animation.UAF.Editor.VariablePicker.AllowedType.Filter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVariablePickerAllowedTypeFilterTest::RunTest(const FString& InParameters)
{
	FVariablePickerArgs Args;
	Args.CompatibleTypes = { FAnimNextParamType::GetType<double>() };
	TestTrue(TEXT("Loose filter accepts a promotion"), Args.IsTypeCompatible(FAnimNextParamType::GetType<float>()));
	TestTrue(TEXT("Loose filter accepts a lossy conversion"), Args.IsTypeCompatible(FAnimNextParamType::GetType<bool>()));

	Args.bRequireExactType = true;
	TestTrue(TEXT("Exact filter accepts the same type"), Args.IsTypeCompatible(FAnimNextParamType::GetType<double>()));
	TestFalse(TEXT("Exact filter rejects a promotion"), Args.IsTypeCompatible(FAnimNextParamType::GetType<float>()));
	TestFalse(TEXT("Exact filter rejects a lossy conversion"), Args.IsTypeCompatible(FAnimNextParamType::GetType<bool>()));
	TestFalse(TEXT("Exact filter rejects an array of the type"), Args.IsTypeCompatible(FAnimNextParamType::GetType<TArray<double>>()));

	Args.CompatibleTypes = { FAnimNextParamType::GetType<UObject*>() };
	Args.bRequireExactType = false;
	TestTrue(TEXT("Loose filter accepts a derived class"), Args.IsTypeCompatible(FAnimNextParamType::GetType<UPackage*>()));
	Args.bRequireExactType = true;
	TestFalse(TEXT("Exact filter rejects a derived class"), Args.IsTypeCompatible(FAnimNextParamType::GetType<UPackage*>()));

	FVariablePickerArgs ExpansionArgs;
	TestFalse(TEXT("No filter does not expand structs"), ExpansionArgs.AllowsStructExpansion());
	ExpansionArgs.CompatibleTypes = { FAnimNextParamType::GetType<float>() };
	TestFalse(TEXT("A type filter alone does not expand structs"), ExpansionArgs.AllowsStructExpansion());
	ExpansionArgs.OnSubPropertyVariablePicked = FOnSubPropertyVariablePicked::CreateLambda([](const FAnimNextSoftVariableReference&, const TArray<FName>&, const FAnimNextParamType&)
	{
	});
	TestTrue(TEXT("A type filter with sub-property picks expands structs"), ExpansionArgs.AllowsStructExpansion());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariablePickerAllowedTypeWarningTest, "Animation.UAF.Editor.VariablePicker.AllowedType.Warning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVariablePickerAllowedTypeWarningTest::RunTest(const FString& InParameters)
{
	FVariablePickerArgs Args;
	TestTrue(TEXT("No filter gives no warning"), SVariablePickerCombo::MakeTypeWarningText(Args, FAnimNextParamType::GetType<float>()).IsEmpty());

	Args.CompatibleTypes = { FAnimNextParamType::GetType<double>() };
	Args.bRequireExactType = true;
	TestTrue(TEXT("Matching type gives no warning"), SVariablePickerCombo::MakeTypeWarningText(Args, FAnimNextParamType::GetType<double>()).IsEmpty());
	TestTrue(TEXT("Unknown type gives no warning"), SVariablePickerCombo::MakeTypeWarningText(Args, FAnimNextParamType()).IsEmpty());

	const FText MismatchWarning = SVariablePickerCombo::MakeTypeWarningText(Args, FAnimNextParamType::GetType<float>());
	TestFalse(TEXT("Mismatched type gives a warning"), MismatchWarning.IsEmpty());
	TestTrue(TEXT("Warning names the variable type"), MismatchWarning.ToString().Contains(FAnimNextParamType::GetType<float>().ToString()));
	TestTrue(TEXT("Warning names the allowed type"), MismatchWarning.ToString().Contains(FAnimNextParamType::GetType<double>().ToString()));

	Args.bRequireExactType = false;
	TestTrue(TEXT("Loose filter accepts the convertible type"), SVariablePickerCombo::MakeTypeWarningText(Args, FAnimNextParamType::GetType<float>()).IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariablePickerNoneTest, "Animation.UAF.Editor.VariablePicker.None",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVariablePickerNoneTest::RunTest(const FString& InParameters)
{
	int32 ClearCount = 0;
	FVariablePickerArgs Args;
	Args.OnVariableCleared = FSimpleDelegate::CreateLambda([&ClearCount]()
	{
		++ClearCount;
	});

	const TSharedRef<SVariablePicker> Picker = SNew(SVariablePicker).Args(Args);
	if (!TestTrue(TEXT("Picker with a clear handler lists None"), Picker->NoneHandle.IsValid()))
	{
		return false;
	}
	Picker->HandleFieldPicked(Picker->NoneHandle, TArrayView<const FFieldVariant>(), ESelectInfo::OnMouseClick);
	TestEqual(TEXT("Picking None runs the clear handler"), ClearCount, 1);

	const TSharedRef<SVariablePicker> PlainPicker = SNew(SVariablePicker).Args(FVariablePickerArgs());
	TestFalse(TEXT("Picker without a clear handler does not list None"), PlainPicker->NoneHandle.IsValid());

	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
