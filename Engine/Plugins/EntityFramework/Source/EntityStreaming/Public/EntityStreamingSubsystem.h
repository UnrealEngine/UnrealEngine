// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Streaming/EntityStreamingStateInterface.h"
#include "Streaming/EntityStreamingCellInterface.h"
#include "Streaming/EntityStreamingContainerInterface.h"
#include "Streaming/StreamingWorldSubsystemInterface.h"
#include "EntityContainerInterface.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "UObject/ObjectKey.h"

#if WITH_EDITOR
#include "WorldCookPackageSplitter.h"
#endif

#include "EntityStreamingSubsystem.generated.h"

#define UE_API ENTITYSTREAMING_API

namespace UE::EntityStreaming
{
#if WITH_EDITOR
	UE_API bool IsEntityStreamingEnabledForWorld(TNotNull<const UWorld*> InWorld);
	UE_API bool IsEntityStreamingEnabled();
#endif // WITH_EDITOR
};

class ALevelEntity;

UCLASS(MinimalAPI)
class UEntityStreamingSubsystem : public UTickableWorldSubsystem, public IStreamingWorldSubsystemInterface
{
	GENERATED_BODY()

	//~ Begin UObject Interface
	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	//~ End UObject Interface

	friend class FEntityStreamingCookPackageSplitter;
	friend struct FEntityStreamingSubsystemTestAccess;

public:
	UEntityStreamingSubsystem(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());	

	void OnAddEntitiesToScene(TNotNull<IEntityContainerInterface*> InEntityContainer);
	void OnRemoveEntitiesFromScene(TNotNull<IEntityContainerInterface*> InEntityContainer);

private:
#if WITH_EDITOR
	//~Begin UObject interface
	virtual void BeginDestroy() override;
	//~End UObject interface
#endif // WITH_EDITOR

	//~Begin USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* InOuter) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type InWorldType) const override;
	virtual void PostInitialize() override;
	virtual void Deinitialize() override;
	//~End USubsystem interface

	//~ Begin FTickableObjectBase interface
	virtual TStatId GetStatId() const override;
	virtual void Tick(float InDeltaTime) override;
	//~ End FTickableObjectBase interface

	//~Begin IStreamingWorldSubsystemInterface interface
	virtual void OnUpdateStreamingState() override;
	virtual void OnFlushStreaming() override;
	//~End IStreamingWorldSubsystemInterface interface

	bool HasPendingStreamingWork();

	/** Backstop for a level that leaves the world without a remove notification: a level entity whose scene add was deferred never sends one. */
	void OnLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld);

	/** Stops streaming the entities of a level, and destroys its container. */
	void RemoveContainer(TNotNull<ULevel*> InLevel);

	/** True when the state machine or the async loader still refers to a cell of the container of this level. */
	bool HasCellsInTransit(TNotNull<const ULevel*> InLevel) const;

	/**
	 * Makes the state machine and the async loader forget the cells of the container of this level, so the container can be destroyed.
	 * Must not be called from the closed code of a transaction.
	 */
	void DiscardCellsInTransit(TNotNull<const ULevel*> InLevel);

	/** Lets the streaming update task finish. It reads the containers under the lock, and uses their cells after releasing it. */
	void WaitForUpdateStreamingTask();

	struct FContainerInstance
	{
		TUniquePtr<IEntityStreamingContainerInterface> ContainerInterface;
		TUniquePtr<IEntityStreamingCellInterface> CellInterface;
	};

#if WITH_EDITOR
	FContainerInstance GenerateStreaming(EStreamingGenerationType InType, ULevel* InLevel);

	FWorldCookPackageSplitter::ISubSplitter* MakeCookPackageSplitter();
	void ReleaseCookPackageSplitter(FWorldCookPackageSplitter::ISubSplitter* CookPackageSplitter);

	/**
	 * This is used to track editor instances of the subsystem, to allow streaming generation to happen on the
	 * duplicated version of the world in PIE. Not keyed by world name: names are not unique (every NewMap world is
	 * "Untitled") and change on save as, so the editor world is matched by its current name at lookup time.
	 */
	static TArray<TWeakObjectPtr<UEntityStreamingSubsystem>> EditorInstances;
#endif // WITH_EDITOR

	const ENetMode NetMode = ENetMode::NM_Standalone;

	TArray<IEntityStreamingContainerInterface::FStreamContext> StreamContexts;
	TMap<TWeakObjectPtr<APlayerController>, int32> StreamContextSourceMap;

	/** 
	 * Streaming container interfaces, one for each entity container
	 */
	TMap<FObjectKey, FContainerInstance> EntityContainersStreamingData;
	FTransactionallySafeCriticalSection EntityContainersStreamingDataLock;

	/**
	 * Streaming state interface
	 */
	TUniquePtr<IEntityStreamingStateInterface> StreamingStateInterface;

	// Update task
	UE::Tasks::FTask UpdateStreamingTask;
	uint32 UpdateStreamingTaskFrame = 0;

	double DeltaSeconds = 0.0;

	bool bIsFlushingStreaming = false;
};

#undef UE_API