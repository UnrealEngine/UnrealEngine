// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseModularTest.h"
#include "VerseInteropTypes.h"
#include "VerseVM/VVMCoroutine.h"
#include "ModularTestVerse.modular_test_base.gen.h"
#include "ModularTestVerse.verse_modular_test.gen.h"

#define UE_API MODULARTESTVERSE_API

namespace verse
{
	class verse_modular_test : public UVerseModularTest
	{
		VERSE_MODULAR_TEST_DEF();

	public:
		void UE_API AssertTrue(verse::string const& What, bool Condition);
		void UE_API AssertFalse(verse::string const& What, bool Condition);
		void UE_API AssertEqual_Float(verse::string const& What, double Actual, double Expected, TOptional<double> const& Tolerance);
		void UE_API AssertEqual_String(verse::string const& What, verse::string const& Actual, verse::string const& Expected);
		TOptional<EVerseTrue> UE_API RequireTrue(verse::string const& What, bool Condition);
		void UE_API MarkExpectedFailure(verse::string const& Reason);
		void UE_API AddMessage(verse::string const& Message);
		void UE_API AddWarning(verse::string const& Message);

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
