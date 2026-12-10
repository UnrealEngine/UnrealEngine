// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "MassSignalProcessorBase.h"

#include "MassEngineActiveSoundProcessors.generated.h"

struct FMassEntityManager;
struct FMassExecutionContext;

/**
 * Gives every entity that has audio fragments and no playback state yet the state the other audio passes address it through.
 *
 * Runs in the CreateRenderState group of the Apply stage of the Mass end-of-frame pass, after the update group like the render state passes.
 * A sound in a paused or TimeOnly world therefore starts and follows its entity like a mesh does.
 * There is no separate setup pass as the light path has: an FActiveSound is built straight from the fragments,
 * with no cold desc worth deriving once and keeping.
 * Entities stay in the query until tagged, so an entity is picked up exactly once.
 */
UCLASS()
class UMassActiveSoundCreateProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassActiveSoundCreateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Starts the sound of every entity whose playback state has landed and whose authored play state has not been applied yet.
 *
 * Separate from the create pass because the FActiveSound must not exist before the fragment that holds the id it is stopped through:
 * the create pass defers that fragment, and a deferred add is dropped whole when the entity or its audio fragments go away in the same flush.
 * The first start therefore lands in the end-of-frame pass after the create pass, once the flush has put the two on the entity together.
 * Runs in the UpdateRenderState group of the Apply stage of the Mass end-of-frame pass, so it also runs in paused and TimeOnly worlds.
 *
 * Separate from the update pass because that one is signal-driven and only visits entities signalled that frame,
 * while the first start has no signal: the pre-scene publish raises none, and the pending tag picks every new entity up in one batch instead.
 * Both passes drive the sound through the same ApplyPlayState; only the trigger differs.
 */
UCLASS()
class UMassActiveSoundStartProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassActiveSoundStartProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Applies a change of the authored audio state to the live sound.
 * Runs in the UpdateRenderState group of the Apply stage of the Mass end-of-frame pass.
 *
 * Listens for:
 * - the signals of UE::MassEngine::RenderPose::GetSignals, which move the sound to its entity's render pose
 * - UE::Mass::Signals::ActiveSoundPlaybackChanged, which starts or stops it and applies volume, pitch and priority
 * - UE::Mass::Signals::ActiveSoundParametersChanged, which pushes audio parameter values and drains the queued triggers
 * A stopped entity still accepts parameter writes: they land in the fragment and reach the next sound it starts.
 */
UCLASS()
class UMassActiveSoundUpdateProcessor : public UMassSignalProcessorBase
{
	GENERATED_BODY()

public:
	UMassActiveSoundUpdateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassSignalNameLookup& EntitySignals) override;
};

/**
 * Stops the sound when an entity's playback state goes away, whether through explicit removal or entity destruction.
 * The audio device owns the FActiveSound, so this only asks it to stop.
 * Nothing here is deleted.
 */
UCLASS()
class UMassActiveSoundStopProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassActiveSoundStopProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};

/**
 * Strips the derived playback state once the authored audio fragments are removed, so an entity that stops being a sound stops sounding.
 * Mirrors UMassStripRenderStateProcessor.
 */
UCLASS()
class UMassActiveSoundDestroyStateProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassActiveSoundDestroyStateProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;
};
