// Copyright Epic Games, Inc. All Rights Reserved.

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
	virtual void Deinitialize();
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

	struct FContainerInstance
	{
		TUniquePtr<IEntityStreamingContainerInterface> ContainerInterface;
		TUniquePtr<IEntityStreamingCellInterface> CellInterface;
	};

#if WITH_EDITOR
	// Events
	void OnPostWorldRenamed(UWorld* InWorld);
	FContainerInstance GenerateStreaming(EStreamingGenerationType InType, ULevel* InLevel);

	FWorldCookPackageSplitter::ISubSplitter* MakeCookPackageSplitter();
	void ReleaseCookPackageSplitter(FWorldCookPackageSplitter::ISubSplitter* CookPackageSplitter);

	/** 
	 * This is used to track editor instances of the subsystem, to allow streaming generation to happen on the 
	 * duplicated version of the world in PIE.
	 */
	static TMap<FName, TWeakObjectPtr<UEntityStreamingSubsystem>> EditorInstances;

	/** 
	  * Name of the current world into the EditorInstances map. This is used to properly handle renaming worlds
	  * during save as operations, etc.
	  */
	FName EditorInstanceName;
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