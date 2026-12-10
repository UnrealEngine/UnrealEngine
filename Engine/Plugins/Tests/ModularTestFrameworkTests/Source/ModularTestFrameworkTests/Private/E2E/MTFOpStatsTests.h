// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"

#include "MTFOpStatsTests.generated.h"

// Checks of the op stats summary line, with and without state push counters.
UCLASS()
class UMTFOpStats_ControllerLine : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFOpStats_WorkerLine : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFOpStats_NoStatePushText : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFOpStats_PushesWithoutOps : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFOpStats_EmptyWindow : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// p50 and p95 are nearest-rank (p95 of 20 samples is the 19th, not the max), and a window with only push gaps still has a summary with the gap count.
UCLASS()
class UMTFOpStats_PercentileAndGapOnly : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Deferred reply and frame schedule fields of the summary line, and the deferred bucket staying out of the percentiles.
UCLASS()
class UMTFOpStats_DeferredLine : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// MTF.E2E.OpStats off: nothing is recorded and no op stats line is built.
UCLASS()
class UMTFOpStats_KillSwitch_Off : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
