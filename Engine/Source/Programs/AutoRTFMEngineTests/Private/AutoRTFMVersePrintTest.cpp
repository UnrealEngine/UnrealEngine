// Copyright Epic Games, Inc. All Rights Reserved.

// This test files does not live "Engine\Source\Runtime\Engine\Private\Tests\AutoRTFM\" like its peers
// because it requires access to IVersePrintHandler, which is inaccessible from Engine.

#include "Misc/AutomationTest.h"
#include "AutoRTFM.h"
#include "IVersePrintModule.h"
#include "Misc/OptionalFwd.h"
#include "Misc/StringOutputDevice.h"
#include "Colors/VerseColor.h"
#include "VerseLogging.h" // for LogVerse
#include "CoreGlobals.h" // for GLog

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMVersePrintTest, "AutoRTFM + VersePrint", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

/**
 * Serializes Verse log lines to a string; discards non-Verse log lines.
 */
class FLogVerseOutputDevice : public FStringOutputDevice
{
public:
	using FStringOutputDevice::FStringOutputDevice;

	virtual void Serialize(const TCHAR* InData, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == LogVerse.GetCategoryName())
		{
			FStringOutputDevice::Serialize(InData, Verbosity, Category);
		}
	}
};

template <>
struct TIsContiguousContainer<FLogVerseOutputDevice>
{
	enum { Value = true };
};

bool FAutoRTFMVersePrintTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED 'FAutoRTFMVersePrintTest'. AutoRTFM disabled.")));
		return true;
	}

	IVersePrintModule& Module = IVersePrintModule::Get();
	bool bSuccess = true;

	/* Committing */
	{
		FLogVerseOutputDevice StringLog;
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Module.Print(verse::string("Hello world!"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
		});

		bSuccess &= TestEqual("Transaction should have committed", Result, AutoRTFM::ETransactionResult::Committed);
		bSuccess &= TestEqual("Verse Print() should log on commit", FString(StringLog), FString(TEXT("Hello world!")));

		GLog->RemoveOutputDevice(&StringLog);
	}

	/* Aborting */
	{
		FLogVerseOutputDevice StringLog;
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Module.Print(verse::string("Hello world!"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
			AutoRTFM::AbortTransaction();
		});

		bSuccess &= TestEqual("Transaction should have aborted", Result, AutoRTFM::ETransactionResult::AbortedByRequest);
		bSuccess &= TestEqual("Verse Print() should log a rollback message on abort", FString(StringLog), FString(TEXT("(Rolling Back) Hello world!")));

		GLog->RemoveOutputDevice(&StringLog);
	}

	return bSuccess;
}

#endif //WITH_DEV_AUTOMATION_TESTS
