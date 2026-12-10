// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"

#include "MTFInProcessTickTests.generated.h"

// Checks of the InProcess wait loop's tick delta (MTF.InProcess.TickDeltaSeconds): the default stays 1/60, 0 takes the real elapsed time. No world is ticked.
UCLASS()
class UMTFInProcessTick_DeltaCvar : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the tick clock the InProcess wait loop keeps across waits: with a real-time delta, a wait that starts or resumes after another wait still sees the time since the last tick. No world is ticked.
UCLASS()
class UMTFInProcessTick_TickClock : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the wait loop's continue rule: the first pass always runs, so a wait with a spent cap still evaluates its predicate once.
UCLASS()
class UMTFInProcessTick_WaitLoopRule : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the InProcess DeferReplyUntil wait over a stand-in TickUntil: held, timed out by seconds or by frames (a failure with the worker's wording), and the cap passed through.
UCLASS()
class UMTFInProcessTick_DeferWait : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the InProcess op schedule wait over a stand-in TickUntil: a reached frame is silent, a frame not reached is a failure.
UCLASS()
class UMTFInProcessTick_FrameWait : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the decision the InProcess backend makes about a running play session it may adopt (MTF.InProcess.AttachToPIE): ready, wait or fail, and in which order the checks run. No session runs.
UCLASS()
class UMTFInProcessTick_AdoptedSessionStaging : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
