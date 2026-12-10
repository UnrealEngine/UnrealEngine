// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTests.h"

#include "PlayCheckSceneTraceTests.generated.h"

/**
 * Trace queries against boxes of known size at known places in the suite's transient world: every hit distance,
 * normal, visible fraction, ground height and overlap is asserted exactly. Built from the engine's 100 cm cube.
 */
UCLASS(Abstract)
class UPlayCheckSceneTraceTestBase : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

protected:
	/** A cube actor named Name at Location, scaled, rotated, with its collision in the physics scene's query structure. */
	AActor* SpawnBox(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FVector& Scale = FVector::OneVector, const FRotator& Rotation = FRotator::ZeroRotator);

	/** An actor named Name with the engine's 100 cm sphere (a sphere collision of radius 50) at Location, rotated. */
	AActor* SpawnSphere(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FRotator& Rotation);

	/**
	 * Makes what was spawned visible to queries. The transient world never ticks physics, so new bodies wait in the
	 * solver's command queue until this flushes it; a ticking game world does this every frame.
	 */
	void FlushPhysics(UModularTestSuite* Suite);
};

UCLASS()
class UPlayCheckSceneTraceTest_HitsNearestBlockerFirst : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: TraceScene stops at the nearest blocker, and AllHits lists every box")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_SaysWhatIsInTheWay : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: TraceScene to an actor says whether something else is in the way")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_TracesAlongFacingAndSweeps : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: TraceScene follows the subject's facing, and a sphere sweep catches a near miss")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_MeasuresCover : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: CheckLineOfSight tells open, partly covered and fully covered targets apart")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_ProbesGround : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: ProbeGround finds resting, floating and unsupported actors, and slopes")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_ListsWhoABlastReaches : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: OverlapScene lists actors in a sphere and box, with line of sight from the centre")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_RejectsBadQueries : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Trace queries reject bad limits, shapes and subjects with a message")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTraceTest_ConsoleWritesFile : public UPlayCheckSceneTraceTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: scene.overlap writes its result as a JSON file")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
