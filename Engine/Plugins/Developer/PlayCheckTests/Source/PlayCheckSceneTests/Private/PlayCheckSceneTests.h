// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"
#include "PlayCheckSceneTypes.h"

#include "PlayCheckSceneTests.generated.h"

class AActor;

/**
 * Scene snapshots of the suite's transient Game world, holding actors at known places, so every distance, bearing,
 * filter and count can be asserted exactly. Each test destroys the actors it spawned.
 */
UCLASS(Abstract)
class UPlayCheckSceneTestBase : public UModularTest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	/** Spawns ActorClass (a static mesh actor by default) named Name at Location, carrying Tags. */
	AActor* Spawn(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const TArray<FName>& Tags = {}, UClass* ActorClass = nullptr);

	/** Gives a spawned static mesh actor the engine's 100 cm cube, for tests that measure against bounds. */
	void GiveCube(AActor* Actor);

	/** Takes a snapshot that must succeed. */
	FPlayCheckSceneSnapshot Snap(UModularTestSuite* Suite, const FPlayCheckSceneQuery& Query);

	/** The error a snapshot that must fail gives, or empty when it succeeded. */
	FString SnapError(UModularTestSuite* Suite, const FPlayCheckSceneQuery& Query);

	static FPlayCheckSceneQuery MakeQuery(const TCHAR* Subject, EPlayCheckSceneDetail Detail = EPlayCheckSceneDetail::Standard);

	/** The listed actors' names in order, comma-separated. */
	static FString ActorNames(const FPlayCheckSceneSnapshot& Snapshot);

	/** The listed actor named Name, or null. */
	static const FPlayCheckSceneActor* FindActor(const FPlayCheckSceneSnapshot& Snapshot, const FString& Name);

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> SpawnedActors;
};

UCLASS()
class UPlayCheckSceneTest_WritesVersionedHeader : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes the versioned header")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_MeasuresFromPointSubject : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Measures distance, bearing and direction from a point subject")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_TurnsBearingsWithYaw : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Turns bearings with the subject's yaw")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_SortsAndHonoursRadius : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Sorts nearest first and honours Radius against the bounds")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_FiltersByClassTagAndName : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Filters by class, tag and name")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_TruncatesAtMaxActors : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Truncates at MaxActors and says so")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_LeavesEnvironmentOut : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Leaves environment actors out unless asked")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_DetailLevels : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Says more per actor at each level of detail")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ResolvesActorSubject : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Resolves an actor subject by name and leaves it out of the list")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RefusesWithReason : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Refuses what it cannot answer, with a reason")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_NoSubjectSortsByName : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Sorts by name and omits bearings with no subject")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_WritesCompactJson : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes compact JSON with whole numbers")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_FindsWorlds : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Finds its world by name and lists it")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReturnsActorReferences : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Returns each actor as a reference other tools can take")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReadsActorProperties : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads named game properties from listed actors")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReadsSubjectProperties : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads the subject's own properties, and says when every property was found")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_GivesObjectNameAsId : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Gives the object name as Id at every detail, for tools that match names")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
