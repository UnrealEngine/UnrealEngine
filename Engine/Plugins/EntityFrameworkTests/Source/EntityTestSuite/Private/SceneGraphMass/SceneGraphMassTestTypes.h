// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/Function.h"
#include "SceneGraphMassTestTypes.generated.h"

namespace verse
{
	class entity;
}

/**
 * Test-only creation observer raising a SceneGraph Mass signal from inside a build's creation observers,
 * exercising the mid-build Signal() window (see SceneGraphMassTest.cpp).
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes;
 * it never auto-registers and is only ever registered explicitly by the tests.
 * Supports one entity per observer run only (see EntityToSignal); a run observing any other count trips an ensure and signals nothing.
 */
UCLASS(MinimalAPI)
class UEntityMassSignalOnCreationTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassSignalOnCreationTestProcessor();

public:
	/** Signal raised when the observer executes; ignored while unset. */
	FName SignalToRaise;

	/**
	 * Entity to signal, supplied by the test.
	 * The observed FVerseEntityFragment cannot provide it: on the synchronous path the creation observers run
	 * before the initial fragment values are applied, so the back-pointer is still default here.
	 * Because the target is fixed rather than derived from the observed entities, a run must observe exactly
	 * one entity for signal counts to track entities - Execute ensures on anything else.
	 */
	TWeakObjectPtr<verse::entity> EntityToSignal;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/** Test-only fragment contributed by UEntityMassSiblingMutationTestProcessor. */
USTRUCT()
struct FEntityMassSiblingMutationTestFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** Test-only fragment pre-contributed to a member so it groups separately from otherwise-identical siblings. */
USTRUCT()
struct FEntityMassGroupSplitTestFragment : public FMassFragment
{
	GENERATED_BODY()
};

/**
 * Test-only creation observer that contributes to a SIBLING entity from inside a creation broadcast, exercising the same-group mutation window:
 * the sibling's aggregator still reads BuildPending while its Mass entity is already built,
 * so the contributions must reconcile onto the built entity at finalize (see the BatchCreation.SiblingMutation scenario in SceneGraphMassTest.cpp).
 * One-shot: the target is cleared on the first run, so reconcile-triggered rebroadcasts do not re-mutate.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes; it never auto-registers and is only ever registered explicitly by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassSiblingMutationTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassSiblingMutationTestProcessor();

public:
	/** Sibling entity to contribute to when the observer runs; ignored while unset. */
	TWeakObjectPtr<verse::entity> SiblingToMutate;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/**
 * Test-only creation observer that destroys every observed entity from inside the creation broadcast via deferred commands,
 * exercising the destroyed-before-the-batched-call-returns window: the creation notification's context flushes deferred commands on destruction,
 * so the destroys execute inside the batched create and the finalize loop must tolerate invalid handles.
 * One-shot: disarmed on the first run, so later creations are unaffected.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes; it never auto-registers and is only ever registered explicitly by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassDestroyObservedTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassDestroyObservedTestProcessor();

public:
	/** Destroys the observed entities on the next run only; the run disarms it. */
	bool bArmed = false;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/**
 * Test-only creation observer that removes a SIBLING entity from its parent from inside a creation broadcast,
 * reentering full SceneGraph teardown while the sibling's group build is mid-flight (the disown window at finalize).
 * One-shot: the target is cleared on the first run.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes; it never auto-registers and is only ever registered explicitly by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassRemoveFromParentTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassRemoveFromParentTestProcessor();

public:
	/** Sibling entity to remove from its parent when the observer runs; ignored while unset. */
	TWeakObjectPtr<verse::entity> SiblingToRemove;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/**
 * Test-only creation observer that removes an interned const-shared type from a SIBLING entity from inside a
 * creation broadcast, exercising the accumulating removal's interned-strip branch and the resulting drift rebuild.
 * One-shot: the target is cleared on the first run.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes; it never auto-registers and is only ever registered explicitly by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassConstSharedStripTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassConstSharedStripTestProcessor();

public:
	/** Sibling entity to strip the collision settings const-shared type from; ignored while unset. */
	TWeakObjectPtr<verse::entity> SiblingToStrip;

	/**
	 * Retargets the trigger to fire when FragmentType is added instead of at every entity creation, so a test can
	 * chain the strip off a specific rebuild (see the BatchCreation.DriftCascadeConverges scenario).
	 * Call before registering.
	 */
	void SetObservedFragmentType(const UScriptStruct& FragmentType);

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/**
 * Test-only creation observer counting its runs and the entities they observed, for asserting how creation broadcasts batch:
 * one run covering N entities under batched creation, N single-entity runs without it (see the BatchCreation scenarios in SceneGraphMassTest.cpp).
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes; it never auto-registers and is only ever registered explicitly by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassCreationCountingTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassCreationCountingTestProcessor();

public:
	/** Number of observer runs since registration: one per creation broadcast, however many entities it covers. */
	int32 ExecutionCount = 0;

	/** Total entities observed across all runs. */
	int32 ObservedEntityCount = 0;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};

/**
 * Test-only end-of-frame stage processor recording every execution and the DeltaTime the pass handed out.
 * It owns no query and answers the stage work gate with bHasPendingWork, true unless a test flips it.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes.
 * It never auto-registers and is only ever appended to a stage by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassEndOfFrameRecordingTestProcessor : public UMassProcessor
{
	GENERATED_BODY()

	UEntityMassEndOfFrameRecordingTestProcessor();

public:
	int32 ExecutionCount = 0;
	float LastDeltaTime = -1.f;
	bool bHasPendingWork = true;

	virtual bool HasPendingWork(const FMassEntityManager& EntityManager) override
	{
		return bHasPendingWork;
	}

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override {}
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
};

/** Test-only fragment UEntityMassEndOfFrameQueryTestProcessor requires. */
USTRUCT()
struct FEntityMassEndOfFrameTestFragment : public FMassFragment
{
	GENERATED_BODY()
};

/**
 * Test-only end-of-frame stage processor whose query requires FEntityMassEndOfFrameTestFragment, counting its executions.
 * Pruning is off, so its execution proves its stage ran rather than that its query matched.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes.
 * It never auto-registers and is only ever appended to a stage by the tests.
 */
UCLASS(MinimalAPI)
class UEntityMassEndOfFrameQueryTestProcessor : public UMassProcessor
{
	GENERATED_BODY()

	UEntityMassEndOfFrameQueryTestProcessor();

public:
	int32 ExecutionCount = 0;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor, since the query registers with its owning processor.
	FMassEntityQuery Query;
};

/** Test-only fragment UEntityMassManagerPostInitializeRecordingTestProcessor observes, which nothing adds to an entity. */
USTRUCT()
struct FEntityMassManagerPostInitializeTestFragment : public FMassFragment
{
	GENERATED_BODY()
};

/**
 * Test-only observer reporting the moment an entity manager instantiates its registered observers, which FMassEntityManager::PostInitialize does.
 * It registers with the observer registry, since that is the only way into that moment.
 * It supports no world while OnInitialized is unset, so only a manager post-initialized under a test instantiates it.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes.
 */
UCLASS(MinimalAPI)
class UEntityMassManagerPostInitializeRecordingTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassManagerPostInitializeRecordingTestProcessor();

public:
	/** Called with the owner of the entity manager that is instantiating its observers, unset outside the test that sets it. */
	inline static TFunction<void(UObject& Owner)> OnInitialized;

protected:
	virtual EProcessorExecutionFlags GetExecutionFlagsInternal(TNotNull<const UObject*> Owner) const override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override
	{
	}

	// Initialized as Query(*this) in the constructor, since the query registers with its owning processor.
	FMassEntityQuery Query;
};

/** Where UEntityMassCoreRequestingTestSubsystem requests its world's Mass core from. */
enum class EEntityMassCoreRequestPoint : uint8
{
	/** In PostInitialize before Super. */
	PostInitializeBeforeSuper,
	/** In PostInitialize after Super. */
	PostInitializeAfterSuper,
	/** At the end of Initialize. */
	Initialize,
	/** In PostInitialize after Super, by adding a mesh entity under the root entity, which is how content makes the request. */
	SceneEntryInPostInitialize,
};

/**
 * Test-only world subsystem that requests its world's Mass core from its own Initialize or PostInitialize.
 * Created with a world, it pins a request made while the world dispatches PostInitialize.
 * Activated in a world that is already initialized, it pins a request made from a subsystem that is added late.
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes.
 * It is created only in editor preview worlds, either made while bCreateInNewWorlds is set or named by LateCreationWorld, which only the tests do.
 */
UCLASS(MinimalAPI)
class UEntityMassCoreRequestingTestSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Off outside the test that creates its world under it. */
	inline static bool bCreateInNewWorlds = false;

	/** The one initialized world an activation of the class adds the subsystem to, null outside the test that activates it. */
	inline static const UWorld* LateCreationWorld = nullptr;

	inline static EEntityMassCoreRequestPoint RequestPoint = EEntityMassCoreRequestPoint::PostInitializeBeforeSuper;

	bool bHasRequested = false;
	bool bRequestResult = false;

	/** The verse::entity a scene entry request added, which its parent keeps alive. */
	TWeakObjectPtr<UObject> AddedEntity;

protected:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void PostInitialize() override;

private:
	void RequestCore();
	void AddMeshEntityToScene();
};
