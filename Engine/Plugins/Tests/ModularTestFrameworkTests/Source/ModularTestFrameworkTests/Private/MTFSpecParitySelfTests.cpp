// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFSpecParitySelfTests.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "ModularTestLog.h"
#include "MTFScopedSuspendErrorCapture.h"
#include "MTFTimeoutTypes.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFSpecParitySelfTests)

bool USpecParityHooksFixture::ShouldRunByDefault_Implementation() const
{
	return false;
}

void USpecParityHooksFixture::Define()
{
	BeforeAll([this]()
	{
		Trace.Add(TEXT("Root.BeforeAll"));
	});

	AfterAll([this]()
	{
		Trace.Add(TEXT("Root.AfterAll"));
	});

	Describe(TEXT("Group"), [this]()
	{
		BeforeAll([this]()
		{
			Trace.Add(TEXT("Group.BeforeAll1"));
		});

		BeforeAll([this]()
		{
			Trace.Add(TEXT("Group.BeforeAll2"));
		});

		AfterAll([this]()
		{
			Trace.Add(TEXT("Group.AfterAll1"));
		});

		AfterAll([this]()
		{
			Trace.Add(TEXT("Group.AfterAll2"));
		});

		BeforeEach([this]()
		{
			Trace.Add(TEXT("Group.BeforeEach"));
		});

		It(TEXT("First"), [this]()
		{
			Trace.Add(TEXT("First.Body"));
		});

		It(TEXT("Second"), [this]()
		{
			Trace.Add(TEXT("Second.Body"));
		});
	});

	Describe(TEXT("Other"), [this]()
	{
		It(TEXT("Third"), [this]()
		{
			Trace.Add(TEXT("Third.Body"));
		});
	});
}

bool USpecParityFailingBeforeAllFixture::ShouldRunByDefault_Implementation() const
{
	return false;
}

void USpecParityFailingBeforeAllFixture::Define()
{
	BeforeAll([this]()
	{
		Trace.Add(TEXT("Root.BeforeAll"));
		RequireTrue(TEXT("BeforeAll setup that fails"), false);
	});

	// Depends on the hook above; must never run once that one failed.
	BeforeAll([this]()
	{
		Trace.Add(TEXT("Root.BeforeAll2"));
	});

	AfterAll([this]()
	{
		Trace.Add(TEXT("Root.AfterAll"));
	});

	Describe(TEXT("Group"), [this]()
	{
		BeforeEach([this]()
		{
			Trace.Add(TEXT("Group.BeforeEach"));
		});

		It(TEXT("First"), [this]()
		{
			Trace.Add(TEXT("First.Body"));
		});

		It(TEXT("Second"), [this]()
		{
			Trace.Add(TEXT("Second.Body"));
		});
	});
}

bool USpecParityAliasedScopesFixture::ShouldRunByDefault_Implementation() const
{
	return false;
}

void USpecParityAliasedScopesFixture::Define()
{
	Describe(TEXT("A"), [this]()
	{
		BeforeAll([this]()
		{
			Trace.Add(TEXT("A1.BeforeAll"));
		});

		AfterAll([this]()
		{
			Trace.Add(TEXT("A1.AfterAll"));
		});

		It(TEXT("X"), [this]()
		{
			Trace.Add(TEXT("X.Body"));
		});
	});

	// Same label as the scope above: a distinct scope with its own hooks and its own It.
	Describe(TEXT("A"), [this]()
	{
		BeforeAll([this]()
		{
			Trace.Add(TEXT("A2.BeforeAll"));
		});

		AfterAll([this]()
		{
			Trace.Add(TEXT("A2.AfterAll"));
		});

		It(TEXT("Y"), [this]()
		{
			Trace.Add(TEXT("Y.Body"));
		});
	});

	Describe(TEXT("Group"), [this]()
	{
		AfterAll([this]()
		{
			Trace.Add(TEXT("Group.AfterAll"));
		});

		It(TEXT("First"), [this]()
		{
			Trace.Add(TEXT("First.Body"));
		});
	});

	// Its It's path starts with "Group." without being inside Group.
	Describe(TEXT("Group.Extra"), [this]()
	{
		It(TEXT("Second"), [this]()
		{
			Trace.Add(TEXT("Second.Body"));
		});
	});
}

bool USpecParityLateBeforeAllFixture::ShouldRunByDefault_Implementation() const
{
	return false;
}

void USpecParityLateBeforeAllFixture::Define()
{
	Describe(TEXT("G"), [this]()
	{
		It(TEXT("A"), [this]()
		{
			Trace.Add(TEXT("A.Body"));
		});

		// Declared after an It of its own scope, which it can never cover.
		BeforeAll([this]()
		{
			Trace.Add(TEXT("G.BeforeAll"));
		});

		It(TEXT("C"), [this]()
		{
			Trace.Add(TEXT("C.Body"));
		});
	});
}

namespace
{
	FString JoinTrace(const TArray<FString>& Trace)
	{
		return FString::Join(Trace, TEXT(","));
	}

	FString TraceFrom(const TArray<FString>& Trace, const TCHAR* FirstEntry)
	{
		const FString Joined = JoinTrace(Trace);
		return Joined.RightChop(Joined.Find(FirstEntry));
	}
}

void USelfTest_SpecParityContract_Spec::Define()
{
	Describe(TEXT("BeforeAll"), [this]()
	{
		It(TEXT("runs once per scope before the first covered It, outermost scope first"), [this]()
		{
			USpecParityHooksFixture* Fixture = NewObject<USpecParityHooksFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.First"));
			TEST_ASSERT_EQUAL_STRING(TEXT("First It"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll,Group.BeforeAll1,Group.BeforeAll2,Group.BeforeEach,First.Body"));

			Fixture->RunPath(TEXT("Group.Second"));
			TEST_ASSERT_EQUAL_STRING(TEXT("Second It adds no BeforeAll"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll,Group.BeforeAll1,Group.BeforeAll2,Group.BeforeEach,First.Body,Group.BeforeEach,Second.Body"));
		});
	});

	Describe(TEXT("AfterAll"), [this]()
	{
		It(TEXT("runs once per scope after its last enabled It, innermost scope first, in reverse registration order"), [this]()
		{
			USpecParityHooksFixture* Fixture = NewObject<USpecParityHooksFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.First"));
			Fixture->RunAfterAllForFinishedScopes({ TEXT("Group.Second"), TEXT("Other.Third") });
			TEST_ASSERT_EQUAL_STRING(TEXT("Nothing left after the first It"), Fixture->Trace.Last(), TEXT("First.Body"));

			Fixture->RunPath(TEXT("Group.Second"));
			Fixture->RunAfterAllForFinishedScopes({ TEXT("Other.Third") });
			TEST_ASSERT_EQUAL_STRING(TEXT("Group left after its last It, root still open"), TraceFrom(Fixture->Trace, TEXT("Second.Body")), TEXT("Second.Body,Group.AfterAll2,Group.AfterAll1"));

			Fixture->RunPath(TEXT("Other.Third"));
			Fixture->RunAfterAllForFinishedScopes({});
			TEST_ASSERT_EQUAL_STRING(TEXT("Root left after the last It"), TraceFrom(Fixture->Trace, TEXT("Third.Body")), TEXT("Third.Body,Root.AfterAll"));
		});

		It(TEXT("brackets a single filtered It with every enclosing hook"), [this]()
		{
			USpecParityHooksFixture* Fixture = NewObject<USpecParityHooksFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.Second"));
			Fixture->RunAfterAllForFinishedScopes({});

			TEST_ASSERT_EQUAL_STRING(TEXT("Filtered It"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll,Group.BeforeAll1,Group.BeforeAll2,Group.BeforeEach,Second.Body,Group.AfterAll2,Group.AfterAll1,Root.AfterAll"));
		});

		It(TEXT("never fires the hooks of a scope none of whose Its ran"), [this]()
		{
			USpecParityHooksFixture* Fixture = NewObject<USpecParityHooksFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Other.Third"));
			Fixture->RunAfterAllForFinishedScopes({});

			TEST_ASSERT_EQUAL_STRING(TEXT("Untouched scope"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll,Third.Body,Root.AfterAll"));
		});

		It(TEXT("does not fire a scope's AfterAll twice"), [this]()
		{
			USpecParityHooksFixture* Fixture = NewObject<USpecParityHooksFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.Second"));
			Fixture->RunAfterAllForFinishedScopes({});
			const int32 TraceCount = Fixture->Trace.Num();

			Fixture->RunAfterAllForFinishedScopes({});

			TEST_ASSERT_EQUAL_INT(TEXT("Second call adds nothing"), Fixture->Trace.Num(), TraceCount);
		});
	});

	Describe(TEXT("BeforeAll failure"), [this]()
	{
		It(TEXT("fails the It that ran it and every later covered It without running their bodies, and never fires that scope's AfterAll"), [this]()
		{
			USpecParityFailingBeforeAllFixture* Fixture = NewObject<USpecParityFailingBeforeAllFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.First"));
			TEST_ASSERT_TRUE(TEXT("First It fails fatally"), Fixture->HasFatalFailure());
			TEST_ASSERT_EQUAL_STRING(TEXT("First It ran only the hook"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll"));

			// The executor clears diagnostics before each dispatch.
			Fixture->ClearDiagnostics();
			TEST_REQUIRE_FALSE(TEXT("Cleared before the second It"), Fixture->HasFatalFailure());

			Fixture->RunPath(TEXT("Group.Second"));
			TEST_ASSERT_TRUE(TEXT("Second It fails fatally"), Fixture->HasFatalFailure());
			TEST_ASSERT_EQUAL_STRING(TEXT("Second It ran nothing"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll"));

			bool bNamesBeforeAll = false;
			for (const FAutomationExecutionEntry& Entry : Fixture->GetExecutionInfo().GetEntries())
			{
				bNamesBeforeAll |= Entry.Event.Message.Contains(TEXT("BeforeAll"));
			}
			TEST_ASSERT_TRUE(TEXT("Second It names the earlier BeforeAll failure"), bNamesBeforeAll);

			Fixture->RunAfterAllForFinishedScopes({});
			TEST_ASSERT_EQUAL_STRING(TEXT("AfterAll of the failed scope stays silent"), JoinTrace(Fixture->Trace), TEXT("Root.BeforeAll"));
		});
	});

	Describe(TEXT("Scope identity"), [this]()
	{
		It(TEXT("runs the hooks of each same-label sibling scope for its own Its"), [this]()
		{
			USpecParityAliasedScopesFixture* Fixture = NewObject<USpecParityAliasedScopesFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("A.X"));
			Fixture->RunAfterAllForFinishedScopes({ TEXT("A.Y"), TEXT("Group.First"), TEXT("Group.Extra.Second") });
			TEST_ASSERT_EQUAL_STRING(TEXT("First scope closes after its own It"), JoinTrace(Fixture->Trace), TEXT("A1.BeforeAll,X.Body,A1.AfterAll"));

			Fixture->RunPath(TEXT("A.Y"));
			Fixture->RunAfterAllForFinishedScopes({ TEXT("Group.First"), TEXT("Group.Extra.Second") });
			TEST_ASSERT_EQUAL_STRING(TEXT("Second scope has its own BeforeAll and AfterAll"), TraceFrom(Fixture->Trace, TEXT("A2.BeforeAll")), TEXT("A2.BeforeAll,Y.Body,A2.AfterAll"));
		});

		It(TEXT("closes a scope after its own Its even when a sibling label extends it past a dot"), [this]()
		{
			USpecParityAliasedScopesFixture* Fixture = NewObject<USpecParityAliasedScopesFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("Group.First"));
			Fixture->RunAfterAllForFinishedScopes({ TEXT("Group.Extra.Second") });

			TEST_ASSERT_EQUAL_STRING(TEXT("Group closed while Group.Extra.Second remains"), TraceFrom(Fixture->Trace, TEXT("First.Body")), TEXT("First.Body,Group.AfterAll"));
		});
	});

	Describe(TEXT("Hook declaration order"), [this]()
	{
		It(TEXT("fails a dispatch whose scope declares a BeforeAll after one of its Its"), [this]()
		{
			USpecParityLateBeforeAllFixture* Fixture = NewObject<USpecParityLateBeforeAllFixture>(GetTransientPackage());

			Fixture->RunPath(TEXT("G.A"));
			TEST_ASSERT_TRUE(TEXT("The dispatch fails fatally"), Fixture->HasFatalFailure());

			bool bNamesTheLateHook = false;
			for (const FAutomationExecutionEntry& Entry : Fixture->GetExecutionInfo().GetEntries())
			{
				bNamesTheLateHook |= Entry.Event.Message.Contains(TEXT("BeforeAll of 'G'"));
			}
			TEST_ASSERT_TRUE(TEXT("The failure names the scope whose BeforeAll came late"), bNamesTheLateHook);
		});
	});
}

void USpecParityPipelineFixture::Define()
{
	Describe(TEXT("Hooks"), [this]()
	{
		BeforeAll([this]()
		{
			++BeforeAllCount;
			bHooksAfterAllFired = false;
		});

		AfterAll([this]()
		{
			bHooksAfterAllFired = true;
		});

		It(TEXT("FirstSeesBeforeAllOnce"), [this]()
		{
			TEST_ASSERT_EQUAL_INT(TEXT("BeforeAll ran once before the first It"), BeforeAllCount, 1);
			TEST_ASSERT_FALSE(TEXT("AfterAll has not fired mid-scope"), bHooksAfterAllFired);
		});

		It(TEXT("SecondSeesBeforeAllStillOnce"), [this]()
		{
			TEST_ASSERT_EQUAL_INT(TEXT("BeforeAll did not run again"), BeforeAllCount, 1);
			TEST_ASSERT_FALSE(TEXT("AfterAll has not fired mid-scope"), bHooksAfterAllFired);
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after every It of "Hooks".
	Describe(TEXT("HooksObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesHooksAfterAllAfterItsLastIt"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("AfterAll fired once the Hooks scope ran its last It"), bHooksAfterAllFired);
		});
	});

	Describe(TEXT("LatentCommands"), [this]()
	{
		BeforeEach([this]()
		{
			bLatentCommandFinished = false;
			LatentTicks = 0;
		});

		AfterEach([this]()
		{
			TEST_ASSERT_TRUE(TEXT("AfterEach runs only after the queued commands finished"), bLatentCommandFinished);
		});

		It(TEXT("FunctionCommandRunsUntilTrue"), [this]()
		{
			AddCommand(new FFunctionLatentCommand([this]()
			{
				++LatentTicks;
				if (LatentTicks < 3)
				{
					return false;
				}

				bLatentCommandFinished = true;
				return true;
			}));
		});

		It(TEXT("DelayedCommandWaitsItsDelay"), [this]()
		{
			const double QueuedAt = FPlatformTime::Seconds();

			AddCommand(new FDelayedFunctionLatentCommand([this, QueuedAt]()
			{
				TEST_ASSERT_TRUE(TEXT("Delayed command waited its delay"), FPlatformTime::Seconds() - QueuedAt >= 0.25);
				bLatentCommandFinished = true;
			}, 0.3f));
		});

		It(TEXT("UntilCommandTimeoutCallbackRuns"), [this]()
		{
			AddCommand(new FUntilCommand([]()
			{
				return false;
			},
			[this]()
			{
				bLatentCommandFinished = true;
				return true;
			}, 0.2f));
		});

		It(TEXT("CommandAddedDuringUpdateRunsBeforeAfterEach"), [this]()
		{
			AddCommand(new FFunctionLatentCommand([this]()
			{
				AddCommand(new FFunctionLatentCommand([this]()
				{
					bLatentCommandFinished = true;
					return true;
				}));
				return true;
			}));
		});

		// Done fires before the pump has run the command; AfterEach still waits for the queue, as the engine's LatentIt does.
		LatentIt(TEXT("DoneBeforeTheQueueDrainsStillWaitsForTheCommand"), [this](TFunction<void()> Done)
		{
			AddCommand(new FFunctionLatentCommand([this]()
			{
				bLatentCommandFinished = true;
				return true;
			}));

			Done();
		});
	});

	Describe(TEXT("LatentCommandsWithoutAfterEach"), [this]()
	{
		It(TEXT("CompletesOnceTheQueueDrains"), [this]()
		{
			bLatentCommandFinished = false;

			AddCommand(new FFunctionLatentCommand([this]()
			{
				bLatentCommandFinished = true;
				return true;
			}));

			AddCommand(new FFunctionLatentCommand([this]()
			{
				TEST_ASSERT_TRUE(TEXT("The first queued command ran"), bLatentCommandFinished);
				return true;
			}));
		});
	});

	Describe(TEXT("ExpectedMessages"), [this]()
	{
		It(TEXT("WarningLoggedThroughTheCaptureIsTallied"), [this]()
		{
			AddExpectedMessage(TEXT("parity capture warning probe"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			UE_LOGF(LogModularTest, Warning, "parity capture warning probe");
		});

		It(TEXT("WarningInsideASuspendedScopeDoesNotTally"), [this]()
		{
			AddExpectedMessage(TEXT("parity suspended warning probe"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			UE_LOGF(LogModularTest, Warning, "parity suspended warning probe");

			FMTFScopedSuspendErrorCapture Suspend;
			UE_LOGF(LogModularTest, Warning, "parity suspended warning probe");
		});
	});

	Describe(TEXT("PhaseCompletion"), [this]()
	{
		It(TEXT("SetupAndTeardownCompletionRunQueuedCommands"), [this]()
		{
			TSharedRef<bool> RanDuringSetup = MakeShared<bool>(false);
			AddCommand(new FFunctionLatentCommand([RanDuringSetup]()
			{
				*RanDuringSetup = true;
				return true;
			}));

			TEST_ASSERT_TRUE(TEXT("Setup completion drains the queue"), IsSetupComplete());
			TEST_ASSERT_TRUE(TEXT("Command ran during Setup completion"), *RanDuringSetup);

			TSharedRef<bool> RanDuringTeardown = MakeShared<bool>(false);
			AddCommand(new FFunctionLatentCommand([RanDuringTeardown]()
			{
				*RanDuringTeardown = true;
				return true;
			}));

			TEST_ASSERT_TRUE(TEXT("Teardown completion drains the queue"), IsTeardownComplete());
			TEST_ASSERT_TRUE(TEXT("Command ran during Teardown completion"), *RanDuringTeardown);
		});
	});

	Describe(TEXT("AfterEachCommands"), [this]()
	{
		AfterEach([this]()
		{
			AddCommand(new FFunctionLatentCommand([this]()
			{
				bAfterEachCommandRan = true;
				return true;
			}));
		});

		// The body queues too, so AfterEach runs on the deferred path once the body's command has drained.
		It(TEXT("QueuesACommandFromAfterEach"), [this]()
		{
			AddCommand(new FFunctionLatentCommand([]()
			{
				return true;
			}));
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "AfterEachCommands".
	Describe(TEXT("AfterEachCommandsObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesTheAfterEachCommandRun"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("A command queued by AfterEach ran before the next It"), bAfterEachCommandRan);
		});
	});

	Describe(TEXT("FatalInsideACommand"), [this]()
	{
		AfterEach([this]()
		{
			bAfterEachRanAfterFatalCommand = true;
		});

		// The second command never completes; only the drop after the fatal failure lets the deferred AfterEach run.
		It(TEXT("DropsTheRestOfTheQueueAndStillRunsAfterEach"), [this]()
		{
			MarkExpectedFailure(TEXT("a latent command fails the test fatally on purpose"));

			AddCommand(new FFunctionLatentCommand([this]()
			{
				bFatalCommandRaisedTheFailure = true;
				RequireTrue(TEXT("fatal inside a latent command"), false);
				return true;
			}));

			AddCommand(new FFunctionLatentCommand([]()
			{
				return false;
			}));
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "FatalInsideACommand".
	Describe(TEXT("FatalInsideACommandObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesAfterEachRanAfterTheFatalCommand"), [this]()
		{
			// Without this the It could also pass through a phase timeout, which XFAIL would accept.
			TEST_ASSERT_TRUE(TEXT("The failure came from the command, not from a phase timeout"), bFatalCommandRaisedTheFailure);
			TEST_ASSERT_TRUE(TEXT("AfterEach ran after a latent command failed fatally"), bAfterEachRanAfterFatalCommand);
		});
	});

	Describe(TEXT("FatalBetweenPolls"), [this]()
	{
		AfterEach([this]()
		{
			bAfterEachRanAfterAsyncFatal = true;
		});

		// The ticker fires between two executor polls, so the poll sees the fatal failure before the pump ever does.
		It(TEXT("FailsFatallyFromATickerWhileACommandIsPending"), [this]()
		{
			MarkExpectedFailure(TEXT("a ticker fails the test fatally between polls on purpose"));

			AddCommand(new FFunctionLatentCommand([]()
			{
				return false;
			}));

			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
			{
				bTickerRaisedTheFailure = true;
				RequireTrue(TEXT("fatal from a ticker between polls"), false);
				return false;
			}));
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "FatalBetweenPolls".
	Describe(TEXT("FatalBetweenPollsObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesAfterEachRanAfterTheAsyncFatal"), [this]()
		{
			// Without this the It could also pass through a phase timeout, which XFAIL would accept.
			TEST_ASSERT_TRUE(TEXT("The failure came from the ticker, not from a phase timeout"), bTickerRaisedTheFailure);
			TEST_ASSERT_TRUE(TEXT("AfterEach ran after a fatal failure raised between polls"), bAfterEachRanAfterAsyncFatal);
		});
	});

	Describe(TEXT("AfterAllCommands"), [this]()
	{
		// AfterAll runs after the test's last phase, so nothing pumps this; the end-of-test drop must discard it.
		AfterAll([this]()
		{
			AddCommand(new FFunctionLatentCommand([this]()
			{
				bAfterAllCommandRan = true;
				return true;
			}));
		});

		It(TEXT("QueuesACommandFromAfterAll"), [this]()
		{
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "AfterAllCommands".
	Describe(TEXT("AfterAllCommandsObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesTheAfterAllCommandWasDropped"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("A command queued by AfterAll never runs"), bAfterAllCommandRan);
		});
	});
}

bool USpecParityHangFixture::ShouldSkip_Implementation(FString& OutReason) const
{
	if (UE::MTF::AreTimeoutsSuppressed())
	{
		OutReason = TEXT("Timeouts are suppressed; the never-completing command would hang the run");
		return true;
	}

	return false;
}

float USpecParityHangFixture::GetPhaseTimeout_Implementation() const
{
	return 0.5f;
}

void USpecParityHangFixture::Define()
{
	Describe(TEXT("HangDetection"), [this]()
	{
		AfterEach([this]()
		{
			bAfterEachRanAfterTimeout = true;
		});

		It(TEXT("NeverCompletingCommandIsEndedByThePhaseTimeout"), [this]()
		{
			AddExpectedError(TEXT("RunTest phase timed out"), 1);

			AddCommand(new FFunctionLatentCommand([]()
			{
				return false;
			}));
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "HangDetection".
	Describe(TEXT("HangDetectionObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesAfterEachRanAfterTheTimeout"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("AfterEach runs once the timeout has dropped the It's latent commands"), bAfterEachRanAfterTimeout);
		});
	});

	Describe(TEXT("HardTimeout"), [this]()
	{
		AfterEach([this]()
		{
			bAfterEachRanAfterHardTimeout = true;
		});

		// Done never fires, so the soft timeout has nothing to drop and only the hard timeout ends the phase.
		LatentIt(TEXT("DoneThatNeverFiresIsEndedByTheHardTimeout"), [this](TFunction<void()> Done)
		{
			AddExpectedError(TEXT("RunTest phase timed out"), 1);
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the It of "HardTimeout".
	Describe(TEXT("HardTimeoutObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesAfterEachRanAfterTheHardTimeout"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("AfterEach runs once the hard timeout has ended the phase"), bAfterEachRanAfterHardTimeout);
		});
	});
}

bool USpecParitySkippedItFixture::ShouldSkip_Implementation(FString& OutReason) const
{
	if (bSkipNextDispatch)
	{
		OutReason = TEXT("Armed by the previous It so the scope's AfterAll runs under a skipped dispatch");
		return true;
	}

	return false;
}

void USpecParitySkippedItFixture::Define()
{
	Describe(TEXT("SkippedLastIt"), [this]()
	{
		// Runs under the skipped It's dispatch; the logged error must reach that row, which the expected failure keeps green.
		AfterAll([this]()
		{
			bSkipNextDispatch = false;
			MarkExpectedFailure(TEXT("AfterAll logs an error under a skipped It on purpose"));
			UE_LOGF(LogModularTest, Error, "spec parity skipped-It AfterAll probe");
		});

		It(TEXT("ArmsTheSkipOfTheNextIt"), [this]()
		{
			TestEndHandle = FAutomationTestFramework::Get().OnTestEndEvent.AddWeakLambda(this, [this](FAutomationTestBase* EndedTest)
			{
				if (EndedTest == nullptr || !EndedTest->GetTestName().Contains(TEXT("IsSkipped")))
				{
					return;
				}

				FAutomationTestExecutionInfo EndedInfo;
				EndedTest->GetExecutionInfo(EndedInfo);

				bSawSkippedDispatchEnd = true;
				bSkippedDispatchSucceeded = EndedInfo.bSuccessful;
				for (const FAutomationExecutionEntry& Entry : EndedInfo.GetEntries())
				{
					bSkippedDispatchCarriesXFailEntry |= Entry.Event.Message.StartsWith(TEXT("XFAIL:"));
				}
			});

			bSkipNextDispatch = true;
		});

		It(TEXT("IsSkipped"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("The armed It never runs its body"), false);
		});
	});

	// Its dispatch in path-sorted order, so this Describe runs after the Its of "SkippedLastIt".
	Describe(TEXT("SkippedLastItObserverByPathOrder"), [this]()
	{
		It(TEXT("SeesTheAfterAllOutcomeOnTheSkippedRow"), [this]()
		{
			FAutomationTestFramework::Get().OnTestEndEvent.Remove(TestEndHandle);
			TestEndHandle.Reset();

			TEST_ASSERT_TRUE(TEXT("The skipped dispatch reported through OnTestEndEvent"), bSawSkippedDispatchEnd);
			TEST_ASSERT_TRUE(TEXT("The row is green because AfterAll marked the failure expected"), bSkippedDispatchSucceeded);
			TEST_ASSERT_TRUE(TEXT("The logged error reached the row as an XFAIL entry"), bSkippedDispatchCarriesXFailEntry);
		});
	});
}
