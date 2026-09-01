// Copyright Epic Games, Inc. All Rights Reserved.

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
		AutoRTFM::Transact([this]
		{
			SetupTask = OnSetup(FExecutionContext::GetActiveContext());
		});
	}

	bool verse_modular_test::IsSetupComplete_Implementation()
	{
		return !SetupTask || SetupTask.Completed().IsSet();
	}

	void verse_modular_test::RunTest_Implementation(UModularTestSuite* Suite)
	{
		AutoRTFM::Transact([this]
		{
			RunTestTask = OnRunTest(FExecutionContext::GetActiveContext());
		});
	}

	bool verse_modular_test::IsTestComplete_Implementation()
	{
		if (RunTestTask && !RunTestTask.Completed().IsSet())
		{
			return false;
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
		AutoRTFM::Transact([this]
		{
			TeardownTask = OnTeardown(FExecutionContext::GetActiveContext());
		});
	}

	bool verse_modular_test::IsTeardownComplete_Implementation()
	{
		if (TeardownTask && !TeardownTask.Completed().IsSet())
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
