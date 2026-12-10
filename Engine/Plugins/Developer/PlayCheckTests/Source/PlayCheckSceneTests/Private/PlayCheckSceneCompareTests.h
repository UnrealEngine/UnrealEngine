// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "FXSystemAsset.h"
#include "FXSystemComponent.h"
#include "PlayCheckSceneRecordingTests.h"

#include "PlayCheckSceneCompareTests.generated.h"

/** An effect asset for tests: effects are counted by asset name. */
UCLASS(Transient)
class UPlayCheckSceneTestEffectAsset : public UFXSystemAsset
{
	GENERATED_BODY()
};

/** The smallest effect component: plays when activated and names its asset, as Niagara's and Cascade's do. */
UCLASS(Transient)
class UPlayCheckSceneTestEffect : public UFXSystemComponent
{
	GENERATED_BODY()

public:
	virtual UFXSystemAsset* GetFXSystemAsset() const override { return Asset; }

	UPROPERTY(Transient)
	TObjectPtr<UFXSystemAsset> Asset;
};

/**
 * Per-machine state: material parameters read through property paths, effects that belong to no actor, and the same
 * actors compared across two worlds, as the host and a client are under multiplayer PIE.
 */
UCLASS(Abstract)
class UPlayCheckSceneCompareTestBase : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FString GetTags_Implementation() const override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	/** An effect asset named Name, in the transient package or the package at PackagePath. */
	UFXSystemAsset* MakeEffectAsset(const TCHAR* Name, const TCHAR* PackagePath = nullptr);

	/**
	 * An effect at Location in World, registered and playing unless bActive is false: outered to the world with no actor,
	 * as one spawned at a location is, or attached to Owner's root when given. Outer overrides its outer, as a pool's
	 * WorldSettings does.
	 */
	UPlayCheckSceneTestEffect* MakeEffect(UWorld& World, UFXSystemAsset* Asset, const FVector& Location, bool bActive = true, AActor* Owner = nullptr, UObject* Outer = nullptr);

	/** A new Game world with an engine context, named Name in a package with the PIE prefix for PIEInstance. Destroyed at teardown. */
	UWorld* MakeWorld(const TCHAR* Name, int32 PIEInstance);

	/** A level of its own world's, added to World as a streamed level is. Removed and destroyed at teardown. */
	ULevel* MakeStreamedLevel(UWorld& World, const TCHAR* Name);

	/** Spawns a static mesh actor named Name into World. */
	AActor* SpawnIn(UWorld& World, const TCHAR* Name, const FVector& Location, UClass* ActorClass = nullptr);

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UFXSystemComponent>> Effects;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWorld>> Worlds;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWorld>> StreamedWorlds;
};

UCLASS()
class UPlayCheckSceneTest_ReadsMaterialParameters : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads material parameters through Materials[N] in property paths")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ListsEffectsWithoutActors : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Snapshots list playing effects, including ones that belong to no actor")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsEffects : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Recordings count each effect played, and read back from the file the same")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ChecksEffectRecordingFiles : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Effect reads from a file say when it has no effects, and reject a corrupt one")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ComparesWorlds : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: CompareWorlds matches actors across worlds and flags what differs")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReadsMaterialCollections : public UPlayCheckSceneCompareTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads a material parameter collection per world")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
