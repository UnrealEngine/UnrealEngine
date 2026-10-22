// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

// Core
#include "Containers/UnrealString.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/NotNull.h"

// CoreUObject
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtr.h"

class FAutomationTestBase;
class UCharacterEditToolProvider;
class UCharacterEditingSubsystem;

namespace UE::CharacterEditing::Tests
{
	/**
	 * Adds a runtime registration for the lifetime of the scope. Ending the scope removes every runtime registration for
	 * the asset class and ends the class's sessions, so scopes for one asset class must not be nested.
	 */
	class FScopedRegistration
	{
	public:
		UE_NONCOPYABLE(FScopedRegistration);

		FScopedRegistration(
			TNotNull<UCharacterEditingSubsystem*> InSubsystem,
			TSubclassOf<UObject> InAssetClass,
			TSubclassOf<UCharacterEditToolProvider> InProviderClass,
			const FString& InSkill);
		~FScopedRegistration();

	private:
		TWeakObjectPtr<UCharacterEditingSubsystem> Subsystem;
		TSubclassOf<UObject> AssetClass;
	};

	/** The editor's character editing subsystem, reporting a test error when there is none. */
	UCharacterEditingSubsystem* GetSubsystem(FAutomationTestBase& InTest);

	/** True when Python can run scripts; otherwise adds a warning saying the test is skipped. Check before expecting script errors. */
	bool CheckPythonAvailable(FAutomationTestBase& InTest);

	/**
	 * Runs a literal Python script, reporting its traceback as a test error. Python's own `assert` drives the checks.
	 * Returns false when Python is unavailable, with a warning, or when the script fails.
	 */
	bool RunPython(FAutomationTestBase& InTest, const FString& InScript);

	/** Python defining expect_error(fragment, func, *args), which asserts that the call raises a matching RuntimeError. */
	extern const TCHAR* PythonPrelude;
}

#endif // WITH_DEV_AUTOMATION_TESTS
