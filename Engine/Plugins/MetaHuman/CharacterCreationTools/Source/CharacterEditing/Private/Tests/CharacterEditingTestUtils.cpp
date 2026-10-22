// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/CharacterEditingTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

// Core
#include "Misc/AutomationTest.h"

// UnrealEd
#include "Editor.h"

// PythonScriptPlugin
#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"

// CharacterEditing
#include "CharacterEditToolProvider.h"
#include "CharacterEditingSubsystem.h"

namespace UE::CharacterEditing::Tests
{
	FScopedRegistration::FScopedRegistration(
		TNotNull<UCharacterEditingSubsystem*> InSubsystem,
		TSubclassOf<UObject> InAssetClass,
		TSubclassOf<UCharacterEditToolProvider> InProviderClass,
		const FString& InSkill)
		: Subsystem(InSubsystem)
		, AssetClass(InAssetClass)
	{
		FCharacterEditingRegistration Registration;
		Registration.AssetClass = InAssetClass.Get();
		Registration.ProviderClass = InProviderClass.Get();
		Registration.Skills = { InSkill };
		InSubsystem->AddRegistration(Registration);
	}

	FScopedRegistration::~FScopedRegistration()
	{
		if (UCharacterEditingSubsystem* LiveSubsystem = Subsystem.Get())
		{
			LiveSubsystem->RemoveRegistrations(AssetClass);
		}
	}

	UCharacterEditingSubsystem* GetSubsystem(FAutomationTestBase& InTest)
	{
		UCharacterEditingSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UCharacterEditingSubsystem>() : nullptr;
		InTest.TestNotNull(TEXT("Character editing subsystem"), Subsystem);
		return Subsystem;
	}

	bool CheckPythonAvailable(FAutomationTestBase& InTest)
	{
		const IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonAvailable() || !Python->IsPythonInitialized())
		{
			InTest.AddWarning(TEXT("Python is not available; skipping the Python part of the test."));
			return false;
		}
		return true;
	}

	bool RunPython(FAutomationTestBase& InTest, const FString& InScript)
	{
		if (!CheckPythonAvailable(InTest))
		{
			return false;
		}

		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		Command.Command = FString(PythonPrelude) + InScript;
		const bool bSucceeded = Python->ExecPythonCommandEx(Command);
		if (!bSucceeded)
		{
			InTest.AddError(Command.CommandResult);
		}
		return bSucceeded;
	}

	const TCHAR* PythonPrelude = TEXT(R"PY(
import asyncio
import unreal

def expect_error(fragment, func, *args):
    try:
        func(*args)
    except RuntimeError as error:
        assert fragment in str(error), f"expected '{fragment}' in '{error}'"
        return
    raise AssertionError(f"expected a RuntimeError containing '{fragment}'")
)PY");
}

#endif // WITH_DEV_AUTOMATION_TESTS
