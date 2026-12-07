// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseModularTest.h"
#include "VerseInteropTypes.h"
#include "VerseVM/VVMCoroutine.h"
#include "VerseModularTestBridge.generated.h"

#define UE_API MODULARTESTVERSE_API

namespace verse
{
	UCLASS(Abstract, MinimalAPI, Verse)
	class verse_modular_test : public UVerseModularTest
	{
		GENERATED_BODY()

	public:
		// Implemented in Verse.  UHT generates the wrappers taking V_EXEC_CONTEXT_PARAM that are called by the phases below.
		// The Verse name of a coroutine is just its name, so the C++ names differ from it and the Verse name is given.
		UFUNCTION(Verse = (native_callable, no_rollback))
		TVerseTask<bool> OnRunTest();

		UFUNCTION(Verse = (native_callable, no_rollback))
		TVerseTask<void> OnSetup();

		UFUNCTION(Verse = (native_callable, no_rollback))
		TVerseTask<void> OnTeardown();

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AssertTrue(verse::string const& What, bool Condition);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AssertFalse(verse::string const& What, bool Condition);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AssertEqual_Float(verse::string const& What, double Actual, double Expected, UPARAM(Verse = (hasdefault, named)) TOptional<double> const& Tolerance);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AssertEqual_String(verse::string const& What, verse::string const& Actual, verse::string const& Expected);

		UFUNCTION(Verse = (verse_callable, decides, no_rollback))
		UE_API TOptional<EVerseTrue> RequireTrue(verse::string const& What, bool Condition);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void MarkExpectedFailure(verse::string const& Reason);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AddMessage(verse::string const& Message);

		UFUNCTION(Verse = (verse_callable, no_rollback))
		UE_API void AddWarning(verse::string const& Message);

		static void UE_API AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		void UE_API RunTest_Implementation(UModularTestSuite* Suite) override;
		bool UE_API IsTestComplete_Implementation() override;
		void UE_API Setup_Implementation(UModularTestSuite* Suite) override;
		bool UE_API IsSetupComplete_Implementation() override;
		void UE_API Teardown_Implementation(UModularTestSuite* Suite) override;
		bool UE_API IsTeardownComplete_Implementation() override;

	protected:
		// Suite reference cached during phase calls. VNI methods called from
		// Verse don't receive the suite as a parameter, so subclasses use
		// this to access GetTestWorld(), etc.
		UE_API UModularTestSuite* GetCachedSuite() const;

	private:
		// Resets the suite's content scope if an earlier task's runtime error left it terminated, so Phase's Verse
		// code runs; adds a warning when it did.
		void RecoverBeforePhase(const TCHAR* Phase);

		// True when Task can never complete because a Verse runtime error terminated the suite's content scope:
		// records the error, drops the task and resets the scope so the rest of the suite can run.
		bool EndedByTerminatedScope(FVerseTask& Task, const TCHAR* Phase);

		TWeakObjectPtr<UModularTestSuite> CachedSuite;
		FVerseTask SetupTask;
		FVerseTask RunTestTask;
		FVerseTask TeardownTask;

		// Set when OnSetup ended by a runtime error: OnRunTest is skipped, OnTeardown still runs to clean up.
		bool bSetupEndedByRuntimeError = false;
	};
}

#undef UE_API
