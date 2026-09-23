// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/VariablePickerArgs.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UAF::Editor
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariablePickerExcludeScopeTest, "Animation.UAF.Editor.VariablePicker.ExcludeScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVariablePickerExcludeScopeTest::RunTest(const FString& InParameters)
{
	struct FScopeCase
	{
		const TCHAR* Metadata;
		bool bInput;
		bool bInternal;
		bool bLocal;
	};
	const FScopeCase Cases[] =
	{
		{ TEXT("Input"), false, true, true },
		{ TEXT("Internal"), true, false, true },
		{ TEXT("Local"), true, true, false },
		{ TEXT("Input,Internal"), false, false, true },
		{ TEXT("Input,Local"), false, true, false },
		{ TEXT("Internal,Local"), true, false, false },
		{ TEXT("Input,Internal,Local"), false, false, false },
		{ TEXT(" Local, Input, Local , "), false, true, false },
		{ TEXT(""), true, true, true },
	};
	const EAnimNextExportedVariableFlags InputFlags = EAnimNextExportedVariableFlags::Declared | EAnimNextExportedVariableFlags::Public | EAnimNextExportedVariableFlags::Input;
	const EAnimNextExportedVariableFlags InternalFlags = EAnimNextExportedVariableFlags::Declared | EAnimNextExportedVariableFlags::Public;
	const EAnimNextExportedVariableFlags LocalFlags = EAnimNextExportedVariableFlags::Declared;

	FVariablePickerArgs Args;
	for (const FScopeCase& ScopeCase : Cases)
	{
		Args.SetExcludedScopesFromMetadata(ScopeCase.Metadata);
		TestEqual(FString::Printf(TEXT("'%s': Input"), ScopeCase.Metadata), Args.IsScopeAllowed(InputFlags), ScopeCase.bInput);
		TestEqual(FString::Printf(TEXT("'%s': Internal"), ScopeCase.Metadata), Args.IsScopeAllowed(InternalFlags), ScopeCase.bInternal);
		TestEqual(FString::Printf(TEXT("'%s': Local"), ScopeCase.Metadata), Args.IsScopeAllowed(LocalFlags), ScopeCase.bLocal);
		TestEqual(FString::Printf(TEXT("'%s': requires scope flags"), ScopeCase.Metadata), Args.RequiresScopeFlags(), ScopeCase.bInput != ScopeCase.bInternal);

		Args.SetExcludedScopesFromMetadata(ScopeCase.Metadata, true);
		TestTrue(TEXT("Input references ignore ExcludeScope metadata"), Args.ExcludedScopes.IsEmpty());
		TestFalse(TEXT("Ignored metadata does not require scope flags"), Args.RequiresScopeFlags());
		// Input-only selection is enforced by the existing inclusion filter, not the metadata.
		const EAnimNextExportedVariableFlags InputInclusionFilter = EAnimNextExportedVariableFlags::Declared | EAnimNextExportedVariableFlags::Input;
		auto IsInputSelectable = [&Args, InputInclusionFilter](EAnimNextExportedVariableFlags Flags)
		{
			return EnumHasAllFlags(Flags, InputInclusionFilter) && Args.IsScopeAllowed(Flags);
		};
		TestTrue(TEXT("Input references always allow Input"), IsInputSelectable(InputFlags));
		TestFalse(TEXT("Input references never allow Internal"), IsInputSelectable(InternalFlags));
		TestFalse(TEXT("Input references never allow Local"), IsInputSelectable(LocalFlags));
	}

	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
