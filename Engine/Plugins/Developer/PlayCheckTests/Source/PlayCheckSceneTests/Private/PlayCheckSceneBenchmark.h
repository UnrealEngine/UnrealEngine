// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTests.h"

#include "PlayCheckSceneBenchmark.generated.h"

/**
 * Where a scene snapshot spends its time, and what the same data costs in other formats, for a world of 100, 1000
 * and 5000 moving cubes. Times each stage on its own (walking actors, sampling transforms, classifying, measuring
 * bounds), the snapshot's own phases, serialization, and the alternatives: streamed JSON with no DOM, raw binary,
 * and T3D through the editor's copy-paste exporter. Results are logged as "[PlayCheckSceneBench]" lines and as
 * telemetry. Opt-in: run it with -ModularTest.Filter=Benchmark.
 */
UCLASS()
class UPlayCheckSceneTest_Benchmark : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Benchmark")); }
	virtual FString GetTags_Implementation() const override { return TEXT("[PlayCheck][PlayCheckScene][Perf]"); }
	virtual bool ShouldRunByDefault_Implementation() const override { return false; }
	virtual float GetPhaseTimeout_Implementation() const override { return 900.0f; }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

private:
	/** Measures every stage with ActorCount cubes in the world. */
	void Measure(UModularTestSuite* Suite, int32 ActorCount);
};
