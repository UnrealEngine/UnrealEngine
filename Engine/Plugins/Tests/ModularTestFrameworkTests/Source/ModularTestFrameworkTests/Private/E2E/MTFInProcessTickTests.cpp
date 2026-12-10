// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFInProcessTickTests.h"

#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "E2E/MTFDeferredReply.h"
#include "E2E/MTFInProcessTestHook.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFInProcessTickTests)

void UMTFInProcessTick_DeltaCvar::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	constexpr float DefaultDelta = 1.0f / 60.0f;

	IConsoleVariable* const DeltaVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("MTF.InProcess.TickDeltaSeconds"));
	TEST_REQUIRE_TRUE(TEXT("the MTF.InProcess.TickDeltaSeconds cvar exists"), DeltaVariable != nullptr);

	// A run may set the cvar; only an untouched one still holds the constructor default
	const bool bAtDefault = (DeltaVariable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor;
	if (bAtDefault)
	{
		TEST_ASSERT_TRUE(TEXT("the default stays 1/60"), FMath::IsNearlyEqual(DeltaVariable->GetFloat(), DefaultDelta));
		TEST_ASSERT_TRUE(TEXT("the default ticks with 1/60 whatever the real elapsed time"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(DeltaVariable->GetFloat(), 0.5), DefaultDelta));
	}

	TEST_ASSERT_TRUE(TEXT("a positive value is used as is"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(0.02f, 0.5), 0.02f));
	TEST_ASSERT_TRUE(TEXT("a positive value ignores a zero elapsed time"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(DefaultDelta, 0.0), DefaultDelta));

	TEST_ASSERT_TRUE(TEXT("0 takes the real elapsed time"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(0.0f, 0.033), 0.033f));
	TEST_ASSERT_TRUE(TEXT("a negative value also takes the real elapsed time"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(-1.0f, 0.04), 0.04f));
	TEST_ASSERT_TRUE(TEXT("a real elapsed time under 0.0001 s is raised to it"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(0.0f, 0.0), 0.0001f));
	TEST_ASSERT_TRUE(TEXT("a real elapsed time over 1 s is cut to it"), FMath::IsNearlyEqual(UE::MTF::ResolveInProcessTickDeltaForTest(0.0f, 7.5), 1.0f));
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}

void UMTFInProcessTick_AdoptedSessionStaging::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	using namespace UE::MTF;
	using EVerdict = EAdoptedSessionStagingVerdict;

	// A session that is fully started, dedicated, matches what the suite declared and has the clients it needs
	FAdoptedSessionStagingInputs Ready;
	Ready.bHasServerWorld = true;
	Ready.bFullyStarted = true;
	Ready.bServerIsDedicated = true;
	Ready.ClientCount = 2;
	Ready.RequestedClientCount = 2;

	TEST_ASSERT_TRUE(TEXT("a complete session is ready"), EvaluateAdoptedSessionStagingForTest(Ready) == EVerdict::Ready);

	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.ClientCount = 5;
		TEST_ASSERT_TRUE(TEXT("extra clients do not stop adoption"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);
	}

	// No server world: waits while instances are still being created, fails once everything exists or the session is over
	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bHasServerWorld = false;
		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("no server world yet waits"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::WaitNoServerWorld);

		Inputs.bFullyStarted = true;
		TEST_ASSERT_TRUE(TEXT("no server world in a fully started session fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailNoServerWorld);

		Inputs.bSessionEnded = true;
		TEST_ASSERT_TRUE(TEXT("an ended session fails as ended"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailSessionEnded);

		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("an ended session fails as ended even before it is fully started"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailSessionEnded);
	}

	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bSessionEnded = true;
		TEST_ASSERT_TRUE(TEXT("the ended flag only matters without a server world"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);
	}

	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bServerIsDedicated = false;
		TEST_ASSERT_TRUE(TEXT("a server that is not dedicated fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailNotDedicated);

		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("a server that is not dedicated fails before the session is fully started"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailNotDedicated);
	}

	// Declared map
	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bMapRequired = true;
		Inputs.bMapMatches = true;
		TEST_ASSERT_TRUE(TEXT("a matching map is ready"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);

		Inputs.bMapMatches = false;
		TEST_ASSERT_TRUE(TEXT("another map fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailMapMismatch);

		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("another map fails before the session is fully started"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailMapMismatch);

		Inputs.bMapRequired = false;
		Inputs.bFullyStarted = true;
		TEST_ASSERT_TRUE(TEXT("the map is not compared when none is declared"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);
	}

	// Declared game mode
	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bGameModeRequired = true;
		Inputs.bHasGameMode = true;
		Inputs.bGameModeMatches = true;
		TEST_ASSERT_TRUE(TEXT("a matching game mode is ready"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);

		Inputs.bGameModeMatches = false;
		TEST_ASSERT_TRUE(TEXT("another game mode fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailGameModeMismatch);

		Inputs.bHasGameMode = false;
		TEST_ASSERT_TRUE(TEXT("no game mode in a fully started session fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailGameModeMismatch);

		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("no game mode yet waits"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::WaitNoGameMode);

		Inputs.bHasGameMode = true;
		TEST_ASSERT_TRUE(TEXT("another game mode fails before the session is fully started"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailGameModeMismatch);

		Inputs.bGameModeRequired = false;
		Inputs.bHasGameMode = false;
		Inputs.bFullyStarted = true;
		TEST_ASSERT_TRUE(TEXT("the game mode is not checked when none is declared"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);
	}

	// Clients
	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.ClientCount = 1;
		TEST_ASSERT_TRUE(TEXT("too few clients in a fully started session fails"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailTooFewClients);

		Inputs.bFullyStarted = false;
		TEST_ASSERT_TRUE(TEXT("too few clients before the session is fully started waits"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::WaitClients);

		Inputs.ClientCount = 2;
		TEST_ASSERT_TRUE(TEXT("all clients present but logins outstanding waits"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::WaitLogins);

		Inputs.ClientCount = 0;
		Inputs.RequestedClientCount = 0;
		TEST_ASSERT_TRUE(TEXT("a suite with no clients still waits for logins"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::WaitLogins);

		Inputs.bFullyStarted = true;
		TEST_ASSERT_TRUE(TEXT("a suite with no clients is ready once fully started"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::Ready);
	}

	// Order: the first failed check decides
	{
		FAdoptedSessionStagingInputs Inputs = Ready;
		Inputs.bServerIsDedicated = false;
		Inputs.bMapRequired = true;
		Inputs.bGameModeRequired = true;
		Inputs.ClientCount = 0;
		TEST_ASSERT_TRUE(TEXT("not dedicated is reported before the map"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailNotDedicated);

		Inputs.bServerIsDedicated = true;
		TEST_ASSERT_TRUE(TEXT("the map is reported before the game mode"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailMapMismatch);

		Inputs.bMapMatches = true;
		TEST_ASSERT_TRUE(TEXT("the game mode is reported before the clients"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailGameModeMismatch);

		Inputs.bHasGameMode = true;
		Inputs.bGameModeMatches = true;
		TEST_ASSERT_TRUE(TEXT("the clients are reported last"), EvaluateAdoptedSessionStagingForTest(Inputs) == EVerdict::FailTooFewClients);
	}
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}

void UMTFInProcessTick_TickClock::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	using namespace UE::MTF;
	constexpr float DefaultDelta = 1.0f / 60.0f;

	// The clock the backend keeps across waits: a wait that starts at 100.5 sees the time since the last tick of the previous wait
	double LastTickSeconds = 100.0;
	TEST_ASSERT_TRUE(TEXT("the first tick of a wait takes the time since the last tick"), FMath::IsNearlyEqual(AdvanceInProcessTickClockForTest(LastTickSeconds, 0.0f, 100.5), 0.5f));
	TEST_ASSERT_TRUE(TEXT("the clock moved to the tick"), FMath::IsNearlyEqual(LastTickSeconds, 100.5));

	// A nested wait ticks in between; the outer wait resumes from the inner wait's last tick, not from where it started (no 1 s jump)
	AdvanceInProcessTickClockForTest(LastTickSeconds, 0.0f, 100.52);
	TEST_ASSERT_TRUE(TEXT("the outer wait resumes after a nested wait with the time since its last tick"), FMath::IsNearlyEqual(AdvanceInProcessTickClockForTest(LastTickSeconds, 0.0f, 100.54), 0.02f));

	// A positive cvar value is used as is, and the clock still moves, so switching the cvar to 0 mid-run starts from the last tick
	TEST_ASSERT_TRUE(TEXT("a positive value is used as is"), FMath::IsNearlyEqual(AdvanceInProcessTickClockForTest(LastTickSeconds, DefaultDelta, 200.0), DefaultDelta));
	TEST_ASSERT_TRUE(TEXT("the clock moves with a positive value too"), FMath::IsNearlyEqual(LastTickSeconds, 200.0));
	TEST_ASSERT_TRUE(TEXT("a switch to real time starts from the last tick"), FMath::IsNearlyEqual(AdvanceInProcessTickClockForTest(LastTickSeconds, 0.0f, 200.03), 0.03f));
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}

void UMTFInProcessTick_WaitLoopRule::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	using namespace UE::MTF;

	TEST_ASSERT_TRUE(TEXT("the first pass runs with a spent cap"), ShouldKeepWaitingForTest(true, false, 10.0, 5.0));
	TEST_ASSERT_TRUE(TEXT("the first pass runs with a cap of now"), ShouldKeepWaitingForTest(true, false, 5.0, 5.0));
	TEST_ASSERT_FALSE(TEXT("after the first pass a spent cap ends the wait"), ShouldKeepWaitingForTest(false, false, 10.0, 5.0));
	TEST_ASSERT_FALSE(TEXT("a cap reached exactly ends the wait"), ShouldKeepWaitingForTest(false, false, 5.0, 5.0));
	TEST_ASSERT_TRUE(TEXT("time left keeps the wait going"), ShouldKeepWaitingForTest(false, false, 4.0, 5.0));
	TEST_ASSERT_TRUE(TEXT("suppressed timeouts keep the wait going past the cap"), ShouldKeepWaitingForTest(false, true, 10.0, 5.0));
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}

void UMTFInProcessTick_DeferWait::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	using namespace UE::MTF;

	// The stand-in tick loop below bumps the engine frame counter.
	const uint64 SavedFrameCounter = GFrameCounter;
	ON_SCOPE_EXIT { GFrameCounter = SavedFrameCounter; };

	// Stands in for TickUntilLambda: one frame per pass, the predicate runs first on each pass, MaxPasses ends the wait like a spent cap
	double SeenCapSeconds = -1.0;
	FString SeenLabel;
	const auto MakeTickUntil = [&SeenCapSeconds, &SeenLabel](int32 MaxPasses) -> FInProcessWaitTickUntilForTest
	{
		return [MaxPasses, &SeenCapSeconds, &SeenLabel](FStringView Label, TFunctionRef<bool()> Predicate, double CapSeconds) -> bool
		{
			SeenCapSeconds = CapSeconds;
			SeenLabel = FString(Label);
			for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
			{
				if (Predicate())
				{
					return true;
				}
				++GFrameCounter;
			}
			return false;
		};
	};

	FMTFDeferOptions Options;
	Options.Label = TEXT("marker reached");
	FString TimeoutText;

	int32 Evaluations = 0;
	const bool bHeld = WaitLocalDeferForTest(MakeTickUntil(10), 12.5, [&Evaluations]() -> bool { return ++Evaluations >= 3; }, Options, TimeoutText);
	TEST_ASSERT_TRUE(TEXT("a predicate that holds returns true"), bHeld);
	TEST_ASSERT_TRUE(TEXT("a held wait reports nothing"), TimeoutText.IsEmpty());
	TEST_ASSERT_EQUAL_INT(TEXT("the predicate ran until it held"), Evaluations, 3);
	TEST_ASSERT_TRUE(TEXT("the cap reaches the tick loop"), FMath::IsNearlyEqual(SeenCapSeconds, 12.5));
	TEST_ASSERT_EQUAL_STRING(TEXT("the tick loop is named after the wait"), SeenLabel, TEXT("marker reached"));

	// The cap ends the wait with the predicate still false: a failure, in the wording of a worker's timed out reply
	const bool bTimedOut = WaitLocalDeferForTest(MakeTickUntil(4), 1.0, []() -> bool { return false; }, Options, TimeoutText);
	TEST_ASSERT_FALSE(TEXT("a spent cap returns false"), bTimedOut);
	TEST_ASSERT_TRUE(TEXT("the timeout text starts as the worker's does"), TimeoutText.StartsWith(TEXT("deferred reply timed out after 4 frames / ")));
	TEST_ASSERT_TRUE(TEXT("the timeout text ends with the wait label"), TimeoutText.EndsWith(TEXT(" s: marker reached")));

	// The frame cap ends the wait while the seconds cap has time left
	FMTFDeferOptions FrameCapOptions;
	FrameCapOptions.TimeoutFrames = 3;
	TimeoutText.Reset();
	const bool bFrameCapped = WaitLocalDeferForTest(MakeTickUntil(100), 1000.0, []() -> bool { return false; }, FrameCapOptions, TimeoutText);
	TEST_ASSERT_FALSE(TEXT("the frame cap returns false when the predicate never held"), bFrameCapped);
	TEST_ASSERT_TRUE(TEXT("the frame cap is a failure naming the frames"), TimeoutText.StartsWith(TEXT("deferred reply timed out after 3 frames / ")));
	TEST_ASSERT_TRUE(TEXT("an unlabeled wait is named DeferReplyUntil"), TimeoutText.EndsWith(TEXT(" s: DeferReplyUntil")));

	// A predicate that holds on the frame cap's last pass is held, not a timeout
	int32 LateEvaluations = 0;
	TimeoutText.Reset();
	const bool bHeldAtCap = WaitLocalDeferForTest(MakeTickUntil(100), 1000.0, [&LateEvaluations]() -> bool { return ++LateEvaluations >= 3; }, FrameCapOptions, TimeoutText);
	TEST_ASSERT_TRUE(TEXT("a predicate that holds before the frame cap is held"), bHeldAtCap);
	TEST_ASSERT_TRUE(TEXT("and reports nothing"), TimeoutText.IsEmpty());
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}

void UMTFInProcessTick_FrameWait::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR && !UE_BUILD_SHIPPING
	using namespace UE::MTF;

	// The stand-in tick loop below bumps the engine frame counter.
	const uint64 SavedFrameCounter = GFrameCounter;
	ON_SCOPE_EXIT { GFrameCounter = SavedFrameCounter; };

	// Stands in for TickUntilLambda: one frame per pass, the predicate runs first on each pass, MaxPasses ends the wait like a spent cap
	double SeenCapSeconds = -1.0;
	const auto MakeTickUntil = [&SeenCapSeconds](int32 MaxPasses) -> FInProcessWaitTickUntilForTest
	{
		return [MaxPasses, &SeenCapSeconds](FStringView Label, TFunctionRef<bool()> Predicate, double CapSeconds) -> bool
		{
			SeenCapSeconds = CapSeconds;
			for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
			{
				if (Predicate())
				{
					return true;
				}
				++GFrameCounter;
			}
			return false;
		};
	};

	FString FailureText;
	const int64 StartFrame = static_cast<int64>(GFrameCounter);

	TEST_ASSERT_TRUE(TEXT("a frame already reached needs no tick"), WaitLocalFrameForTest(MakeTickUntil(1), 30.0, StartFrame, FailureText));
	TEST_ASSERT_TRUE(TEXT("a reached frame reports nothing"), FailureText.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("the cap reaches the tick loop"), FMath::IsNearlyEqual(SeenCapSeconds, 30.0));

	TEST_ASSERT_TRUE(TEXT("a later frame is reached by ticking"), WaitLocalFrameForTest(MakeTickUntil(10), 30.0, StartFrame + 3, FailureText));
	TEST_ASSERT_TRUE(TEXT("a frame reached by ticking reports nothing"), FailureText.IsEmpty());

	const int64 FarFrame = static_cast<int64>(GFrameCounter) + 1000;
	TEST_ASSERT_FALSE(TEXT("a frame not reached before the cap ends returns false"), WaitLocalFrameForTest(MakeTickUntil(3), 30.0, FarFrame, FailureText));
	TEST_ASSERT_TRUE(TEXT("the failure says the frame was not reached"), FailureText.Contains(TEXT("not reached")));
	TEST_ASSERT_TRUE(TEXT("the failure names the target frame"), FailureText.Contains(FString::Printf(TEXT("frame %lld "), FarFrame)));
#else
	MarkSkipped(TEXT("the InProcess backend is editor only"));
#endif
}
