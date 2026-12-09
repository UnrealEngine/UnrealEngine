// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "E2E/MTFDeferredReply.h"
#include "Templates/Function.h"

#if WITH_EDITOR

namespace UE::MTF
{
	// What the InProcess backend knows about an already running play session when it decides whether the suite can use it.
	struct FAdoptedSessionStagingInputs
	{
		// The session has a server world in this process
		bool bHasServerWorld = false;

		// An editor exists and its play session is over
		bool bSessionEnded = false;

		// Every instance the session will create exists
		bool bFullyStarted = false;

		bool bServerIsDedicated = false;

		bool bMapRequired = false;
		bool bMapMatches = false;

		bool bGameModeRequired = false;
		bool bHasGameMode = false;
		bool bGameModeMatches = false;

		int32 ClientCount = 0;
		int32 RequestedClientCount = 0;
	};

	// Wait means look again later; Fail is final.
	enum class EAdoptedSessionStagingVerdict : uint8
	{
		Ready,
		WaitNoServerWorld,
		FailSessionEnded,
		FailNoServerWorld,
		FailNotDedicated,
		FailMapMismatch,
		WaitNoGameMode,
		FailGameModeMismatch,
		WaitClients,
		FailTooFewClients,
		WaitLogins,
	};
}

#endif

#if WITH_EDITOR && !UE_BUILD_SHIPPING

namespace UE::MTF
{
	// Test seam: the verdict the InProcess backend reaches for the given inputs when it adopts a running play session.
	MODULARTESTFRAMEWORK_API EAdoptedSessionStagingVerdict EvaluateAdoptedSessionStagingForTest(const FAdoptedSessionStagingInputs& Inputs);

	// Test seam: the world delta the InProcess wait loop ticks with, given the MTF.InProcess.TickDeltaSeconds value and the real time since the previous tick.
	// A positive ConfiguredSeconds is returned as is; 0 or less returns the real elapsed time kept between 0.0001 and 1 s.
	MODULARTESTFRAMEWORK_API float ResolveInProcessTickDeltaForTest(float ConfiguredSeconds, double RealElapsedSeconds);

	// Test seam: the delta of one wait-loop tick at NowSeconds. LastTickSeconds is the clock the backend keeps across waits; it moves to NowSeconds.
	MODULARTESTFRAMEWORK_API float AdvanceInProcessTickClockForTest(double& LastTickSeconds, float ConfiguredSeconds, double NowSeconds);

	// Test seam: the wait loop's continue rule. The first pass always runs, so a spent cap still evaluates the predicate once.
	MODULARTESTFRAMEWORK_API bool ShouldKeepWaitingForTest(bool bFirstPass, bool bSuppressed, double NowSeconds, double DeadlineSeconds);

	// Stands in for the backend's TickUntilLambda: ticks until the predicate holds or CapSeconds ends, and says whether it held.
	using FInProcessWaitTickUntilForTest = TFunction<bool(FStringView Label, TFunctionRef<bool()> Predicate, double CapSeconds)>;

	// Test seam: the InProcess DeferReplyUntil wait over TickUntil. False sets OutTimeoutText to the timeout error the backend logs.
	MODULARTESTFRAMEWORK_API bool WaitLocalDeferForTest(const FInProcessWaitTickUntilForTest& TickUntil, double CapSeconds, TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options, FString& OutTimeoutText);

	// Test seam: the InProcess op schedule wait over TickUntil. False sets OutFailureText to the error the backend logs.
	MODULARTESTFRAMEWORK_API bool WaitLocalFrameForTest(const FInProcessWaitTickUntilForTest& TickUntil, double CapSeconds, int64 TargetFrame, FString& OutFailureText);
}

#endif
