// Copyright Epic Games, Inc. All Rights Reserved.

// This test file does not live in "Engine\Source\Runtime\Engine\Private\Tests\AutoRTFM\" like its peers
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
	FLogVerseOutputDevice() 
	{
		bAutoEmitLineTerminator = true;
	}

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
		bSuccess &= TestEqual("Verse Print() should log on commit", 
			FString(StringLog), 
			FString(TEXT("Hello world!") LINE_TERMINATOR));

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
		bSuccess &= TestEqual("Verse Print() should log a rollback message on abort", 
			FString(StringLog), 
			FString(TEXT("(Rolling Back) Hello world!") LINE_TERMINATOR));

		GLog->RemoveOutputDevice(&StringLog);
	}

	/* Nesting calls to Print with some inner aborts before a final commit. */
	{
		FLogVerseOutputDevice StringLog;
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::Transact([&]
		{
			Module.Print(verse::string("One"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

			AutoRTFM::Transact([&]
			{
				Module.Print(verse::string("Two"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

				AutoRTFM::Transact([&]
				{
					Module.Print(verse::string("Three"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
				});

				Module.Print(verse::string("Four"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
				AutoRTFM::AbortTransaction();
			});

			AutoRTFM::Transact([&]
			{
				Module.Print(verse::string("Five"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

				AutoRTFM::Transact([&]
				{
					Module.Print(verse::string("Six"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
					AutoRTFM::AbortTransaction();
				});
			});
		});

		bSuccess &= TestEqual("Prints in nested transactions should always print in FIFO order",
			FString(StringLog), 
			FString(TEXT("One") LINE_TERMINATOR 
				    TEXT("(Rolling Back) Two") LINE_TERMINATOR 
				    TEXT("(Rolling Back) Three") LINE_TERMINATOR 
				    TEXT("(Rolling Back) Four") LINE_TERMINATOR 
				    TEXT("Five") LINE_TERMINATOR 
				    TEXT("(Rolling Back) Six") LINE_TERMINATOR));

		GLog->RemoveOutputDevice(&StringLog);
	}

	return bSuccess;
}

#endif //WITH_DEV_AUTOMATION_TESTS
