// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// This test file does not live in "Engine\Source\Runtime\Engine\Private\Tests\AutoRTFM\" like its peers
// because it requires access to IVersePrintHandler, which is inaccessible from Engine.

#include "Misc/AutomationTest.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "IVersePrintModule.h"
#include "Misc/OptionalFwd.h"
#include "Misc/StringOutputDevice.h"
#include "Colors/VerseColor.h"
#include "Diagnostics/ScriptDiagnosticMessage.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "CoreGlobals.h" // for GLog

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMVersePrintTest, "AutoRTFM + VersePrint", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMVersePrintTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED 'FAutoRTFMVersePrintTest'. AutoRTFM disabled.")));
		return true;
	}

	IVersePrintModule& Module = IVersePrintModule::Get();
	bool bSuccess = true;

	// Set up the script-diagnostic message delegate. This enables additional code paths in the Print code. These new code paths
	// do interesting, non-trivial work, like attaching a VM stack crawl to the log message.
	int NumDelegateCommits = 0;
	int NumDelegateRollbacks = 0;

	FDelegateHandle DelegateHandle = FScriptDiagnosticMessage::MessageDelegate.AddLambda([&NumDelegateCommits, &NumDelegateRollbacks](const FScriptDiagnosticMessage& Message)
	{
		if (Message.MessageStr.ToString().StartsWith("(Rolling Back)"))
		{
			++NumDelegateRollbacks;
		}
		else
		{
			++NumDelegateCommits;
		}
	});

	ON_SCOPE_EXIT
	{
		FScriptDiagnosticMessage::MessageDelegate.Remove(DelegateHandle);
	};

	/* Committing */
	{
		TLogCategoryOutputDevice StringLog(DiagnosticUtils::GetVersePrintLogCategoryForTests());
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::Testing::Commit([&]
		{
			Module.Print(verse::string("Hello world!"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
		});

		bSuccess &= TestEqual("MessageDelegate should have gotten one committed string", NumDelegateCommits, 1);
		bSuccess &= TestEqual("MessageDelegate should have gotten zero rolled-back strings", NumDelegateRollbacks, 0);
		bSuccess &= TestEqual("Verse Print() should log on commit",
			FString(StringLog),
			FString(TEXT("Hello world!") LINE_TERMINATOR));

		NumDelegateCommits = NumDelegateRollbacks = 0;
		GLog->RemoveOutputDevice(&StringLog);
	}

	/* Aborting */
	{
		TLogCategoryOutputDevice StringLog(DiagnosticUtils::GetVersePrintLogCategoryForTests());
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::Testing::Abort([&]
		{
			Module.Print(verse::string("Hello world!"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
			AutoRTFM::AbortTransaction();
		});

		bSuccess &= TestEqual("MessageDelegate should have gotten zero committed strings", NumDelegateCommits, 0);
		bSuccess &= TestEqual("MessageDelegate should have gotten one rolled-back string", NumDelegateRollbacks, 1);
		bSuccess &= TestEqual("Verse Print() should log a rollback message on abort",
			FString(StringLog),
			FString(TEXT("(Rolling Back) Hello world!") LINE_TERMINATOR));

		NumDelegateCommits = NumDelegateRollbacks = 0;
		GLog->RemoveOutputDevice(&StringLog);
	}

	/* Retrying */
	{
		TLogCategoryOutputDevice StringLog(DiagnosticUtils::GetVersePrintLogCategoryForTests());
		GLog->AddOutputDevice(&StringLog);

		bool bAlreadyRetried = false;

		AutoRTFM::Testing::Commit([&]
		{
			Module.Print(verse::string("Hello world!"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

			if (!bAlreadyRetried)
			{
				AutoRTFM::OnRetry([&]
				{
					bAlreadyRetried = true;
				});
				AutoRTFM::CascadingRetryTransaction();
			}
		});

		bSuccess &= TestEqual("MessageDelegate should have gotten one committed string", NumDelegateCommits, 1);
		bSuccess &= TestEqual("MessageDelegate should have gotten zero rolled-back strings", NumDelegateRollbacks, 0);
		bSuccess &= TestEqual("Verse Print() should log only once on retry",
			FString(StringLog),
			FString(TEXT("Hello world!") LINE_TERMINATOR));

		NumDelegateCommits = NumDelegateRollbacks = 0;
		GLog->RemoveOutputDevice(&StringLog);
	}

	/* Nesting calls to Print with some inner aborts before a final commit. */
	{
		TLogCategoryOutputDevice StringLog(DiagnosticUtils::GetVersePrintLogCategoryForTests());
		GLog->AddOutputDevice(&StringLog);

		AutoRTFM::Testing::Commit([&]
		{
			Module.Print(verse::string("One"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

			AutoRTFM::Testing::Abort([&]
			{
				Module.Print(verse::string("Two"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

				AutoRTFM::Testing::Commit([&]
				{
					Module.Print(verse::string("Three"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
				});

				Module.Print(verse::string("Four"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
				AutoRTFM::AbortTransaction();
			});

			AutoRTFM::Testing::Commit([&]
			{
				Module.Print(verse::string("Five"), /*Duration*/ NullOpt, /*Color*/ NullOpt);

				AutoRTFM::Testing::Abort([&]
				{
					Module.Print(verse::string("Six"), /*Duration*/ NullOpt, /*Color*/ NullOpt);
					AutoRTFM::AbortTransaction();
				});
			});
		});

		bSuccess &= TestEqual("MessageDelegate should have gotten two committed strings", NumDelegateCommits, 2);
		bSuccess &= TestEqual("MessageDelegate should have gotten four rolled-back strings", NumDelegateRollbacks, 4);
		bSuccess &= TestEqual("Prints in nested transactions should always print in FIFO order",
			FString(StringLog),
			FString(TEXT("One") LINE_TERMINATOR
				    TEXT("(Rolling Back) Two") LINE_TERMINATOR
				    TEXT("(Rolling Back) Three") LINE_TERMINATOR
				    TEXT("(Rolling Back) Four") LINE_TERMINATOR
				    TEXT("Five") LINE_TERMINATOR
				    TEXT("(Rolling Back) Six") LINE_TERMINATOR));
		NumDelegateCommits = NumDelegateRollbacks = 0;
		GLog->RemoveOutputDevice(&StringLog);
	}

	return bSuccess;
}

#endif //WITH_DEV_AUTOMATION_TESTS
