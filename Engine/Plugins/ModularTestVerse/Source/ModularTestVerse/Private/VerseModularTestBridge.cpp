// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModularTestBridge.h"
#include "VerseString.h"
#include "AutoRTFM.h"
#include "ModularTestVerse.modular_test_base.gen.ipp"
#include "ModularTestVerse.verse_modular_test.gen.ipp"

namespace verse
{
	VERSE_MODULAR_TEST_IMPL();

	void verse_modular_test::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		verse_modular_test* This = CastChecked<verse_modular_test>(InThis);
		This->SetupTask.AddReferencedObjects(Collector);
		This->RunTestTask.AddReferencedObjects(Collector);
		This->TeardownTask.AddReferencedObjects(Collector);
		Super::AddReferencedObjects(InThis, Collector);
	}

	UModularTestSuite* verse_modular_test::GetCachedSuite() const
	{
		return CachedSuite.Get();
	}

	void verse_modular_test::Setup_Implementation(UModularTestSuite* Suite)
	{
		CachedSuite = Suite;
		bSetupEndedByRuntimeError = false;
		RecoverBeforePhase(TEXT("OnSetup"));
		AutoRTFM::Transact([this]
		{
			SetupTask = OnSetup(FExecutionContext::GetActiveContext());
		});
		// A runtime error before OnSetup's first suspend ends the scope now (on the Verse VM it also rolls back
		// SetupTask), so check here as well as in IsSetupComplete.
		bSetupEndedByRuntimeError = EndedByTerminatedScope(SetupTask, TEXT("OnSetup"));
	}

	void verse_modular_test::RecoverBeforePhase(const TCHAR* Phase)
	{
		UVerseTestSuite* Suite = Cast<UVerseTestSuite>(CachedSuite.Get());
		if (Suite && Suite->RecoverTerminatedContentScope())
		{
			UModularTest::AddWarning(FString::Printf(TEXT("The suite's content scope was terminated before %s() (a runtime error in an earlier task); reset it"), Phase));
		}
	}

	bool verse_modular_test::EndedByTerminatedScope(FVerseTask& Task, const TCHAR* Phase)
	{
		UVerseTestSuite* Suite = Cast<UVerseTestSuite>(CachedSuite.Get());
		if (!Suite || !Suite->RecoverTerminatedContentScope())
		{
			return false;
		}
		UModularTest::AddError(FString::Printf(TEXT("Verse %s() ended by a runtime error"), Phase));
		Task = FVerseTask();
		return true;
	}

	bool verse_modular_test::IsSetupComplete_Implementation()
	{
		if (!SetupTask || SetupTask.Completed().IsSet())
		{
			return true;
		}
		bSetupEndedByRuntimeError = EndedByTerminatedScope(SetupTask, TEXT("OnSetup"));
		return bSetupEndedByRuntimeError;
	}

	void verse_modular_test::RunTest_Implementation(UModularTestSuite* Suite)
	{
		// Not a fatal failure: that would also skip OnTeardown, which may need to undo what OnSetup did.
		if (bSetupEndedByRuntimeError)
		{
			return;
		}
		RecoverBeforePhase(TEXT("OnRunTest"));
		AutoRTFM::Transact([this]
		{
			RunTestTask = OnRunTest(FExecutionContext::GetActiveContext());
		});
		if (!EndedByTerminatedScope(RunTestTask, TEXT("OnRunTest")) && !RunTestTask)
		{
			// No task and no runtime error: OnRunTest never ran, and the test would otherwise pass.
			UModularTest::AddError(TEXT("Verse OnRunTest() did not run"));
		}
	}

	bool verse_modular_test::IsTestComplete_Implementation()
	{
		if (RunTestTask && !RunTestTask.Completed().IsSet())
		{
			return EndedByTerminatedScope(RunTestTask, TEXT("OnRunTest"));
		}
		if (RunTestTask)
		{
			bool bPassed = RunTestTask.GetResult<bool>();
			if (!bPassed)
			{
				UModularTest::AddError(TEXT("Verse OnRunTest() failed"));
			}
			RunTestTask = FVerseTask();
		}
		return true;
	}

	void verse_modular_test::Teardown_Implementation(UModularTestSuite* Suite)
	{
		RecoverBeforePhase(TEXT("OnTeardown"));
		AutoRTFM::Transact([this]
		{
			TeardownTask = OnTeardown(FExecutionContext::GetActiveContext());
		});
		EndedByTerminatedScope(TeardownTask, TEXT("OnTeardown"));
	}

	bool verse_modular_test::IsTeardownComplete_Implementation()
	{
		if (TeardownTask && !TeardownTask.Completed().IsSet() && !EndedByTerminatedScope(TeardownTask, TEXT("OnTeardown")))
		{
			return false;
		}
		SetupTask = FVerseTask();
		RunTestTask = FVerseTask();
		TeardownTask = FVerseTask();
		CachedSuite = nullptr;
		return true;
	}

	void verse_modular_test::AssertTrue(verse::string const& What, bool Condition)
	{
		UModularTest::AssertTrue(VerseStringToFString(What), Condition);
	}

	void verse_modular_test::AssertFalse(verse::string const& What, bool Condition)
	{
		UModularTest::AssertFalse(VerseStringToFString(What), Condition);
	}

	void verse_modular_test::AssertEqual_Float(verse::string const& What, double Actual, double Expected, TOptional<double> const& Tolerance)
	{
		static constexpr double DefaultTolerance = 0.000001;
		const float ResolvedTolerance = static_cast<float>(Tolerance.Get(DefaultTolerance));

		UModularTest::AssertEqual_Float(VerseStringToFString(What), static_cast<float>(Actual), static_cast<float>(Expected), ResolvedTolerance);
	}

	void verse_modular_test::AssertEqual_String(verse::string const& What, verse::string const& Actual, verse::string const& Expected)
	{
		UModularTest::AssertEqual_String(VerseStringToFString(What), VerseStringToFString(Actual), VerseStringToFString(Expected));
	}

	TOptional<EVerseTrue> verse_modular_test::RequireTrue(verse::string const& What, bool Condition)
	{
		UModularTest::RequireTrue(VerseStringToFString(What), Condition);
		if (HasFatalFailure())
		{
			return TOptional<EVerseTrue>{};
		}
		return TOptional<EVerseTrue>{EVerseTrue::Value};
	}

	void verse_modular_test::MarkExpectedFailure(verse::string const& Reason)
	{
		UModularTest::MarkExpectedFailure(VerseStringToFString(Reason));
	}

	void verse_modular_test::AddMessage(verse::string const& Message)
	{
		UModularTest::AddMessage(VerseStringToFString(Message));
	}

	void verse_modular_test::AddWarning(verse::string const& Message)
	{
		UModularTest::AddWarning(VerseStringToFString(Message));
	}
}
