// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityStreamingStateMachine.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Streaming/EntityStreamingCellInterface.h"
#include "EntityStreamingLog.h"
#include "AutoRTFM.h"
#include "Entity.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/Timeout.h"
#include "UObject/LinkerInstancingContext.h"

#if WITH_EDITOR
#include "UnrealEngine.h"
#endif // WITH_EDITOR

namespace UE::EntityStreaming::Config
{
	static float UpdateTimeLimit = 5.0f;
	static FAutoConsoleVariableRef CVarEntityStreamingUpdateTimeLimit(
		TEXT("Entity.StreamingGame.UpdateTimeLimit"),
		UpdateTimeLimit,
		TEXT("Maximum allowed time to spend for entity initialization steps during streaming (ms per frame)."),
		ECVF_Default);

	static int32 MaxConcurrentEntityAsyncLoadRequests = 4;
	static FAutoConsoleVariableRef CVarMaxConcurrentEntityAsyncLoadRequests(
		TEXT("Entity.StreamingGame.MaxConcurrentEntityAsyncLoadRequests"),
		MaxConcurrentEntityAsyncLoadRequests,
		TEXT("Maximum number of concurrent entity streaming requests allowed at a single time."),
		ECVF_Default);

#if !UE_BUILD_SHIPPING
	static int32 DebugMissingCellPackageEvery = 0;
	static FAutoConsoleVariableRef CVarDebugMissingCellPackageEvery(
		TEXT("Entity.Streaming.Debug.MissingCellPackageEvery"),
		DebugMissingCellPackageEvery,
		TEXT("Testing: when N > 0, one streaming cell out of N (by GUID hash) requests a package that does not exist."),
		ECVF_Default);
#endif // !UE_BUILD_SHIPPING
};

FEntityStreamingStateMachine::FEntityStreamingStateMachine(ULevel* InLevel)
	: IEntityStreamingStateInterface(InLevel)
{}

void FEntityStreamingStateMachine::UpdateStreamingState_GameThread(uint32 InUpdateStreamingTaskFrame)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingStateMachine::UpdateStreamingState_GameThread);
	
	SET_DWORD_STAT(STAT_ES_ConcurrentAsyncLoadRequests, NumConcurrentEntityAsyncLoadRequests);
	SET_DWORD_STAT(STAT_ES_LoadedQueue, LoadedQueue.Num());
	SET_DWORD_STAT(STAT_ES_PendingInitQueue, PendingInitQueue.Num());
	SET_DWORD_STAT(STAT_ES_PendingUninitQueue, PendingUninitQueue.Num());

	const UPackage* LevelPackage = Level->GetPackage();
	const int32 WorldPIEInstanceID = LevelPackage->GetPIEInstanceID();
	const EPackageFlags WorldPackageFlags = (WorldPIEInstanceID != INDEX_NONE) ? PKG_PlayInEditor : PKG_None;

	const UE::FTimeout Timeout(UE::EntityStreaming::Config::UpdateTimeLimit / 1000.0f);
	{
		while (!Timeout.IsExpired() && (EntityInitializer || !PendingInitQueue.IsEmpty()))
		{
			check(!!EntityInitializer == !!InitializeCell);

			if (EntityInitializer)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(InitializeCell);

				if (EntityInitializer->Update(Timeout))
				{
					EntityInitializer.Reset();

					SetStreamingCellState(InitializeCell, FStreamingCellInstance::EState::Initialized);

					check(!InitializeCell);
				}
			}
			else if (PendingInitQueue.Dequeue(InitializeCell))
			{
				check(InitializeCell->State == FStreamingCellInstance::EState::PendingInit);
				check(InitializeCell->LoadedEntities.IsEmpty());

				if ((InUpdateStreamingTaskFrame - InitializeCell->InitFrame) <= 1)
				{
					SetStreamingCellState(InitializeCell, FStreamingCellInstance::EState::Initialize);
						
					InitializeCell->LoadedEntities.Reserve(InitializeCell->StreamingContext->GetLoadedObjects().Num());
#if WITH_EDITOR
					FTemporaryPlayInEditorIDOverride PlayInEditorIDOverride(WorldPIEInstanceID);

					check(InitializeCell->AssetUserData->UncookedContext);
					const UEntityStreamingAssetUserData::FUncookedContext::FCell& UncookedCell = InitializeCell->AssetUserData->UncookedContext->CellEntityMap.FindChecked(InitializeCell->StreamingCell.Guid);

					FString UncookGeneratedPackageName = InitializeCell->PackageName.ToString();
					if (WorldPIEInstanceID != INDEX_NONE)
					{
						UncookGeneratedPackageName = UWorld::ConvertToPIEPackageName(UncookGeneratedPackageName, WorldPIEInstanceID);
						FSoftObjectPath::AddPIEPackageName(*UncookGeneratedPackageName);
					}

					UPackage* UncookGeneratedPackage = CreatePackage(*UncookGeneratedPackageName);

					if (WorldPIEInstanceID != INDEX_NONE)
					{
						UncookGeneratedPackage->SetPackageFlags(PKG_PlayInEditor);
						UncookGeneratedPackage->SetPIEInstanceID(WorldPIEInstanceID);
					}

					for (const FName& PackageName : UncookedCell.Packages)
					{
						const FName CellPackageName = UncookedCell.InstancingContext ? UncookedCell.InstancingContext->RemapPackage(PackageName) : PackageName;
						const FString CellPackageNameStr = CellPackageName.ToString();
						UEntityStreamingAssetUserData::FUncookedContext::FPackage& Package = InitializeCell->AssetUserData->UncookedContext->LoadedPackagesMap.FindOrAdd(*CellPackageNameStr);

						if (!Package.RefCount)
						{
							Package.Package = FindPackage(nullptr, *CellPackageNameStr);
							check(Package.Package);

							// This could be optimized by only gathering root entities from cells requiring this package, but also child entities that have
							// their parents in another package. Note: this must be done before changing the inner entities external package.
							ForEachObjectWithPackage(Package.Package,
								[&Package](UObject* LoadedObject)
								{
									if (verse::entity* LoadedEntity = Cast<verse::entity>(LoadedObject))
									{
										Package.Entities.Add(LoadedEntity);
									}
									return true;
								});

							// Make sure that all entities are assigned to the parent external package, needed if they are not part of the same streaming cells.
							for (verse::entity* LoadedEntity : Package.Entities)
							{
								LoadedEntity->SetExternalPackage(Package.Package);
							}
						}

						Package.RefCount++;
					}

					// Assign the cell's package to entities part of this cell, leaving other entities in their original package.
					for (const UEntityStreamingAssetUserData::FUncookedContext::FEntity& Entity : UncookedCell.Entities)
					{
						verse::entity* LoadedEntity = CastChecked<verse::entity>(Entity.Path.ResolveObject());
						LoadedEntity->SetExternalPackage(UncookGeneratedPackage);
						InitializeCell->LoadedEntities.Add(LoadedEntity);
					}

					// Match resolved objects: stored paths are editor-world paths and never equal a PIE object's path.
					TSet<verse::entity*> CellInnerEntities;
					CellInnerEntities.Reserve(UncookedCell.InnerEntities.Num());
					for (const UEntityStreamingAssetUserData::FUncookedContext::FEntity& Entity : UncookedCell.InnerEntities)
					{
						verse::entity* LoadedEntity = CastChecked<verse::entity>(Entity.Path.ResolveObject());
						LoadedEntity->SetExternalPackage(nullptr);
						CellInnerEntities.Add(LoadedEntity);
					}

					// Here we need to do two things:
					//	1. From the root entities, relink entities down the chain, as OFPE was disabled when streaming in their packages from disk and their child 
					//     might not be set if they were from different packages on disk.
					//	2. Break links from leaf entities as they potentially come from the same package on disk, in which case they will have their child set.
					if (UncookedCell.InnerEntities.Num())
					{
						TArray<verse::entity*> LoadedEntitiesStack;
						LoadedEntitiesStack.Reserve(InitializeCell->LoadedEntities.Num());

						for (verse::entity* LoadedEntity : InitializeCell->LoadedEntities)
						{
							LoadedEntitiesStack.Add(LoadedEntity);
						}

						while (LoadedEntitiesStack.Num())
						{
							verse::entity* LoadedEntity = LoadedEntitiesStack.Pop();

							ForEachObjectWithOuter(LoadedEntity,
								[&CellInnerEntities, LoadedEntity, &LoadedEntitiesStack](UObject* LoadedObject)
								{
									if (verse::entity* SubEntity = Cast<verse::entity>(LoadedObject))
									{
										if (CellInnerEntities.Contains(SubEntity))
										{
											FEntityOwnedEntitiesAccess::Get(CastChecked<verse::entity>(SubEntity->GetOuter())).AddUnique(SubEntity);
											LoadedEntitiesStack.Push(SubEntity);
										}
									}
								}, EGetObjectsFlags::None);

							// Only the entities of this cell stay linked. A child from the same package that is in another cell
							// (a child with other streaming filters, for one) would otherwise enter the scene with its parent,
							// whatever the state of its own cell, which adds it when it initializes.
							FEntityOwnedEntitiesAccess::Get(LoadedEntity).RemoveAll([&CellInnerEntities](const TObjectPtr<UObject>& OwnedEntity)
							{
								return !CellInnerEntities.Contains(Cast<verse::entity>(OwnedEntity));
							});
						}
					}
					else
					{
						for (verse::entity* LoadedEntity : InitializeCell->LoadedEntities)
						{
							FEntityOwnedEntitiesAccess::Get(LoadedEntity).Empty();
						}
					}
#else // WITH_EDITOR
					FName CellPackageName = InitializeCell->PackageName;
					if (const FLinkerInstancingContext* InstancingContext = InitializeCell->StreamingContext->GetInstancingContext())
					{
						CellPackageName = InstancingContext->RemapPackage(InitializeCell->PackageName);
					}
					const UPackage* Package = InitializeCell->StreamingContext->GetLoadedPackage(CellPackageName);
					check(Package);

					InitializeCell->AssetUserData->PopulateLoadedEntities(*InitializeCell, Package);
#endif // WITH_EDITOR

					const IEntityInitializer::FParams InitParams = 
					{
						.Mode = IEntityInitializer::EMode::Initialize,
						.InitializeCell = InitializeCell,
#if WITH_EDITOR
						.PIEInstanceID = WorldPIEInstanceID,
#endif // WITH_EDITOR
						.World = Level->GetWorld()
					};

					EntityInitializer = InitializeCell->AssetUserData->MakeEntityInitializer(InitParams);
				}
				else if (InitializeCell->LoadFrame == InUpdateStreamingTaskFrame)
				{
					SetStreamingCellState(InitializeCell, FStreamingCellInstance::EState::Loaded);
				}
				else
				{
					SetStreamingCellState(InitializeCell, FStreamingCellInstance::EState::Unloaded);
				}
			}
		}

		while (!Timeout.IsExpired() && (EntityUninitializer || !PendingUninitQueue.IsEmpty()))
		{
			check(!!EntityUninitializer == !!UninitializeCell);

			if (EntityUninitializer)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UninitializeCell);

				if (EntityUninitializer->Update(Timeout))
				{
					OnCellUninitialized(InUpdateStreamingTaskFrame);

					check(!UninitializeCell);
				}
			}
			else if (PendingUninitQueue.Dequeue(UninitializeCell))
			{
				check(UninitializeCell->State == FStreamingCellInstance::EState::PendingUninit);

				SetStreamingCellState(UninitializeCell, FStreamingCellInstance::EState::Uninitialize);

				check(!UninitializeCell->LoadedEntities.IsEmpty());
				const IEntityInitializer::FParams UninitParams = 
				{
					.Mode = IEntityInitializer::EMode::Uninitialize,
					.InitializeCell = UninitializeCell,
#if WITH_EDITOR
					.PIEInstanceID = WorldPIEInstanceID,
#endif // WITH_EDITOR
					.World = Level->GetWorld(),
				};

				EntityUninitializer = UninitializeCell->AssetUserData->MakeEntityInitializer(UninitParams);
			}
		}
	}
}

void FEntityStreamingStateMachine::UpdateStreamingState_TaskThread(uint32 InUpdateStreamingTaskFrame, const TSet<FStreamingCellInstance*>& InUnloadedIntersectingSet, const TSet<FStreamingCellInstance*>& InInitializedNonIntersectingSet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingStateMachine::UpdateStreamingState_TaskThread);

	const UPackage* LevelPackage = Level->GetPackage();
	const int32 WorldPIEInstanceID = LevelPackage->GetPIEInstanceID();
	const EPackageFlags WorldPackageFlags = (WorldPIEInstanceID != INDEX_NONE) ? PKG_PlayInEditor : PKG_None;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UnloadedIntersectingSet);

		// Trigger async loads for unloaded entities
		for (FStreamingCellInstance* IntersectingCell : InUnloadedIntersectingSet)
		{
			if (IntersectingCell->bLoadFailed)
			{
				continue;
			}

			// Handle throttling concurrent async load requests
			check(NumConcurrentEntityAsyncLoadRequests <= UE::EntityStreaming::Config::MaxConcurrentEntityAsyncLoadRequests);
			if (NumConcurrentEntityAsyncLoadRequests == UE::EntityStreaming::Config::MaxConcurrentEntityAsyncLoadRequests)
			{
				break;
			}

			TArray<FEntityStreamingContext::FAsyncLoadRequest> AsyncLoadRequests;
			AsyncLoadRequests.Reserve(IntersectingCell->StreamingCell.Assets.Num() + 1);

			FLinkerInstancingContext* InstancingContext = nullptr;

#if WITH_EDITOR
			check(IntersectingCell->AssetUserData->UncookedContext);
			const UEntityStreamingAssetUserData::FUncookedContext::FCell& UncookedCell = IntersectingCell->AssetUserData->UncookedContext->CellEntityMap.FindChecked(IntersectingCell->StreamingCell.Guid);

			InstancingContext = UncookedCell.InstancingContext;

			for (FName UncookedPackage : UncookedCell.Packages)
			{
				AsyncLoadRequests.Add(
				{
					.PackageToLoad = UncookedPackage,
					.PackageFlags = WorldPackageFlags,
					.PIEInstanceID = WorldPIEInstanceID,
					.bNeedInstancingContext = !!InstancingContext
				});
			}
#else // WITH_EDITOR
			InstancingContext = IntersectingCell->AssetUserData->InstancingContext.Get();

			AsyncLoadRequests.Add(
			{
				.PackageToLoad = IntersectingCell->PackageName,
				.bNeedInstancingContext = !!InstancingContext
			});
#endif // WITH_EDITOR

#if !UE_BUILD_SHIPPING
			// Read once: the cvar can change under this task.
			const int32 DebugMissingCellPackageEvery = UE::EntityStreaming::Config::DebugMissingCellPackageEvery;
			if (DebugMissingCellPackageEvery > 0 && !AsyncLoadRequests.IsEmpty() && (GetTypeHash(IntersectingCell->StreamingCell.Guid) % DebugMissingCellPackageEvery) == 0)
			{
				AsyncLoadRequests.Last().PackageToLoad = FName(*(AsyncLoadRequests.Last().PackageToLoad.ToString() + TEXT("_DebugMissing")));
			}
#endif // !UE_BUILD_SHIPPING

			for (int32 CellAssetIndex = 0; CellAssetIndex < IntersectingCell->StreamingCell.Assets.Num(); CellAssetIndex++)
			{
				AsyncLoadRequests.Add(
				{
					.PackageToLoad = IntersectingCell->StreamingCell.Assets[CellAssetIndex].GetPackageName(),
					.bNeedInstancingContext = false
				});
			}

			check(IntersectingCell->LoadedEntities.IsEmpty());

			check(!IntersectingCell->StreamingContext.IsValid());
			{
				FGCScopeGuard Guard;
				IntersectingCell->StreamingContext = MakeUnique<FEntityStreamingContext>(AsyncLoadRequests, TEXT("FEntityStreamingStateMachine::UpdateStreaming"));
			}
			SetStreamingCellState(IntersectingCell, FStreamingCellInstance::EState::Loading);

			NumConcurrentEntityAsyncLoadRequests++;

			IntersectingCell->StreamingContext->AsyncLoad(
				FEntityStreamingContext::FAsyncLoadCompletionDelegate()
					.SetDelegate(FEntityStreamingContext::FAsyncLoadCompletionDelegate::DelegateType::CreateLambda(
						[this, IntersectingCell](FEntityStreamingContext::EResult Result)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingStateMachine::OnUpdateStreamingState::AsyncLoad_Completion);

							check(IsInGameThread());
							check(IntersectingCell->State == FStreamingCellInstance::EState::Loading);

							switch (Result)
							{
								case FEntityStreamingContext::EResult::Succeeded:
									SetStreamingCellState(IntersectingCell, FStreamingCellInstance::EState::Loaded);
									break;

								case FEntityStreamingContext::EResult::Canceled:
									SetStreamingCellState(IntersectingCell, FStreamingCellInstance::EState::Unloaded);
									break;

								case FEntityStreamingContext::EResult::Failed:
									UE_LOGF(LogEntityStreaming, Error, "Streaming cell '%ls' failed to load; it and the cells that depend on it will not stream", *IntersectingCell->StreamingCell.Guid.ToString(EGuidFormats::Base36Encoded));
									IntersectingCell->bLoadFailed = true;
									SetStreamingCellState(IntersectingCell, FStreamingCellInstance::EState::Unloaded);
									break;

								default:
									checkNoEntry();
							}
						})),
				FEntityStreamingContext::FAsyncLoadSerializedDelegate()
					.SetDelegate(FEntityStreamingContext::FAsyncLoadSerializedDelegate::DelegateType::CreateLambda(
						[this, IntersectingCell](FEntityStreamingContext::EResult Result)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingStateMachine::OnUpdateStreamingState::AsyncLoad_Serialized);
							
							check(IntersectingCell->State == FStreamingCellInstance::EState::Loading);

							// Allow more async load request after serialization while loaded entities and assets are still waiting for post loading on the game thread.
							verify(--NumConcurrentEntityAsyncLoadRequests >= 0);
						})),
				InstancingContext);
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(InitializedNonIntersectingSet);

		// Trigger uninit for initialized entities
		for (FStreamingCellInstance* InitializedCell : InInitializedNonIntersectingSet)
		{
			SetStreamingCellState(InitializedCell, FStreamingCellInstance::EState::PendingUninit);
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(KeepLoadedCells);

		TArray<FStreamingCellInstance*> KeepLoadedCells;
		KeepLoadedCells.Reserve(LoadedQueue.Num());

		FStreamingCellInstance* LoadedCell;
		while (LoadedQueue.Dequeue(LoadedCell))
		{
			check(LoadedCell->State == FStreamingCellInstance::EState::Loaded);

			if (LoadedCell->LoadFrame != InUpdateStreamingTaskFrame)
			{
				SetStreamingCellState(LoadedCell, FStreamingCellInstance::EState::Unloaded);
			}
			else if (LoadedCell->InitFrame == InUpdateStreamingTaskFrame)
			{
				SetStreamingCellState(LoadedCell, FStreamingCellInstance::EState::PendingInit);
			}
			else
			{
				if (LoadedCell->bIsTransitioning)
				{
					LoadedCell->bIsTransitioning = false;
					verify(LoadedCell->AssetUserData->NumTransitioningCells--);
				}
				KeepLoadedCells.Add(LoadedCell);
			}
		}

		while (KeepLoadedCells.Num())
		{
			LoadedQueue.Enqueue(KeepLoadedCells.Pop());
		}
	}
}

void FEntityStreamingStateMachine::OnCellUninitialized(TOptional<uint32> InKeepLoadedFrame)
{
#if WITH_EDITOR
	const int32 WorldPIEInstanceID = Level->GetPackage()->GetPIEInstanceID();

	FTemporaryPlayInEditorIDOverride PlayInEditorIDOverride(WorldPIEInstanceID);

	check(UninitializeCell->AssetUserData->UncookedContext);
	const UEntityStreamingAssetUserData::FUncookedContext::FCell& UncookedCell = UninitializeCell->AssetUserData->UncookedContext->CellEntityMap.FindChecked(UninitializeCell->StreamingCell.Guid);

	for (const UEntityStreamingAssetUserData::FUncookedContext::FEntity& Entity : UncookedCell.Entities)
	{
		verse::entity* LoadedEntity = CastChecked<verse::entity>(Entity.Path.ResolveObject());

		const FName EntityPackageName = UncookedCell.InstancingContext ? UncookedCell.InstancingContext->RemapPackage(Entity.Package) : Entity.Package;
		const FString EntityPackageNameStr = EntityPackageName.ToString();
		UPackage* EntityPackage = FindPackage(nullptr, *EntityPackageNameStr);
		check(EntityPackage);

		LoadedEntity->SetExternalPackage(EntityPackage);
	}

	for (const UEntityStreamingAssetUserData::FUncookedContext::FEntity& Entity : UncookedCell.InnerEntities)
	{
		verse::entity* LoadedEntity = CastChecked<verse::entity>(Entity.Path.ResolveObject());

		const FName EntityPackageName = UncookedCell.InstancingContext ? UncookedCell.InstancingContext->RemapPackage(Entity.Package) : Entity.Package;
		const FString EntityPackageNameStr = EntityPackageName.ToString();
		UPackage* EntityPackage = FindPackage(nullptr, *EntityPackageNameStr);
		check(EntityPackage);

		LoadedEntity->SetExternalPackage(EntityPackage);
	}

	for (const FName& PackageName : UncookedCell.Packages)
	{
		const FName CellPackageName = UncookedCell.InstancingContext ? UncookedCell.InstancingContext->RemapPackage(PackageName) : PackageName;
		const FString CellPackageNameStr = CellPackageName.ToString();
		UEntityStreamingAssetUserData::FUncookedContext::FPackage& Package = UninitializeCell->AssetUserData->UncookedContext->LoadedPackagesMap.FindChecked(*CellPackageNameStr);

		check(Package.RefCount);
		Package.RefCount--;

		if (!Package.RefCount)
		{
			UninitializeCell->AssetUserData->UncookedContext->LoadedPackagesMap.Remove(*CellPackageNameStr);
		}
	}
#endif // WITH_EDITOR
	EntityUninitializer.Reset();

	// The update task can ask for the cell again while this runs: look at its load frame last.
	const bool bKeepLoaded = InKeepLoadedFrame.IsSet() && (UninitializeCell->LoadFrame == InKeepLoadedFrame.GetValue());

	// Go directly to unloaded when the cell is not kept loaded: without an active streaming context, the referenced assets can be garbage collected at any moment
	SetStreamingCellState(UninitializeCell, bKeepLoaded ? FStreamingCellInstance::EState::Loaded : FStreamingCellInstance::EState::Unloaded);
}

void FEntityStreamingStateMachine::DiscardCells_GameThread(TConstArrayView<FStreamingCellInstance*> InCells)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingStateMachine::DiscardCells_GameThread);

	check(IsInGameThread());
	check(!AutoRTFM::IsClosed());

	// No update task is running, so this thread stands in for it, as it does during a flush.
	TGuardValue<bool> GuardIsFlushingStreaming(bIsFlushingStreaming, true);

	TSet<FStreamingCellInstance*> Cells;
	Cells.Append(InCells);

	// An initializer tells the server that its cell is visible when it is destroyed, and an uninitializer that it is not when it is created.
	// Running them to their end keeps the cell, its entities and the server in agreement.
	if (InitializeCell && Cells.Contains(InitializeCell))
	{
		check(EntityInitializer);
		verify(EntityInitializer->Update(UE::FTimeout::Never()));
		EntityInitializer.Reset();

		SetStreamingCellState(InitializeCell, FStreamingCellInstance::EState::Initialized);
	}

	if (UninitializeCell && Cells.Contains(UninitializeCell))
	{
		check(EntityUninitializer);
		verify(EntityUninitializer->Update(UE::FTimeout::Never()));

		OnCellUninitialized(/*InKeepLoadedFrame=*/NullOpt);
	}

	auto RemoveFromQueue = [&Cells](TSpscQueue<FStreamingCellInstance*>& Queue)
	{
		TArray<FStreamingCellInstance*> KeptCells;

		FStreamingCellInstance* Cell = nullptr;
		while (Queue.Dequeue(Cell))
		{
			if (!Cells.Contains(Cell))
			{
				KeptCells.Add(Cell);
			}
		}

		for (FStreamingCellInstance* KeptCell : KeptCells)
		{
			Queue.Enqueue(KeptCell);
		}
	};

	RemoveFromQueue(LoadedQueue);
	RemoveFromQueue(PendingInitQueue);
	RemoveFromQueue(PendingUninitQueue);

	for (FStreamingCellInstance* Cell : InCells)
	{
		switch (Cell->State)
		{
			case FStreamingCellInstance::EState::Unloaded:
			case FStreamingCellInstance::EState::Initialized:
				break;

			case FStreamingCellInstance::EState::Loading:
				// The delegates of the context capture this state machine and the cell. A load that was not serialized yet still counts as a
				// concurrent request, and its serialized delegate will not be invoked to say otherwise. The loader carries on with the requests
				// of an abandoned load, uncounted: the limit on concurrent requests can be exceeded by those until they are done.
				if (!Cell->StreamingContext->Abandon())
				{
					verify(--NumConcurrentEntityAsyncLoadRequests >= 0);
				}
				SetStreamingCellState(Cell, FStreamingCellInstance::EState::Unloaded);
				break;

			case FStreamingCellInstance::EState::Loaded:
				SetStreamingCellState(Cell, FStreamingCellInstance::EState::Unloaded);
				break;

			case FStreamingCellInstance::EState::PendingInit:
			{
				// The cell left its queue above without becoming the cell being initialized, which the transition expects it to be.
				TGuardValue<FStreamingCellInstance*> GuardInitializeCell(InitializeCell, Cell);
				SetStreamingCellState(Cell, FStreamingCellInstance::EState::Unloaded);
				break;
			}

			case FStreamingCellInstance::EState::PendingUninit:
			{
				// Same as above. Its entities stay in the scene, as those of any initialized cell of a container that is removed.
				TGuardValue<FStreamingCellInstance*> GuardUninitializeCell(UninitializeCell, Cell);
				SetStreamingCellState(Cell, FStreamingCellInstance::EState::Initialized);
				break;
			}

			default:
				// Initialize and Uninitialize: only the cells handled above can be in these states.
				checkNoEntry();
		}
	}
}

void FEntityStreamingStateMachine::SetStreamingCellState(TNotNull<FStreamingCellInstance*> InStreamingCell, FStreamingCellInstance::EState InTargetState)
{
	check(InStreamingCell->State != InTargetState);

	struct FIsValidThreadParams
	{
		bool bAllowInGameThread = false;
		bool bAllowInAsyncLoadingThread = false;
		bool bAllowInWorkerthread = false;
	};

	auto IsValidThread = [this](const FIsValidThreadParams& IsValidThreadParams) -> bool
	{
#if DO_CHECK
		const bool bIsInGameThread = IsInGameThread();
		const bool bIsInAsyncLoadingThread = IsInAsyncLoadingThread();
		const bool bIsInWorkerThread = IsInWorkerThread();

		// When flushing streaming, we allow running all streaming state changes from the game thread.
		return (bIsFlushingStreaming && bIsInGameThread) 
			|| (IsValidThreadParams.bAllowInGameThread && bIsInGameThread) 
			|| (IsValidThreadParams.bAllowInAsyncLoadingThread && bIsInAsyncLoadingThread) 
			|| (IsValidThreadParams.bAllowInWorkerthread && bIsInWorkerThread);
#else // DO_CHECK
		return true;
#endif // DO_CHECK
	};

	auto IsValidStreamingContext = [](TNotNull<FStreamingCellInstance*> EntityStreamingCell, bool bShouldBeValid) -> bool
	{
#if DO_CHECK
		return EntityStreamingCell->StreamingContext.IsValid() == bShouldBeValid;
#else // DO_CHECK
		return true;
#endif // DO_CHECK
	};

	// Queue consumers check the cell state on another thread, so enqueue only after the state is written.
	TSpscQueue<FStreamingCellInstance*>* TargetQueue = nullptr;

	switch (InStreamingCell->State)
	{
		case FStreamingCellInstance::EState::Unloaded:
			check(IsValidThread({ .bAllowInWorkerthread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Loading:
					check(!InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = true;
					InStreamingCell->AssetUserData->NumTransitioningCells++;
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::Loading:
			check(IsValidThread({ .bAllowInGameThread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Loaded:
					TargetQueue = &LoadedQueue;
					break;
				case FStreamingCellInstance::EState::Unloaded:
					check(InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = false;
					verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					InStreamingCell->StreamingContext.Reset();
					InStreamingCell->LoadedEntities.Empty();
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::Loaded:
			check(IsValidThread({ .bAllowInWorkerthread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Unloaded:
				{
					if (InStreamingCell->bIsTransitioning)
					{
						InStreamingCell->bIsTransitioning = false;
						verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					}

					FGCScopeGuard Guard;
					InStreamingCell->StreamingContext.Reset();
					InStreamingCell->LoadedEntities.Empty();
					break;
				}
				case FStreamingCellInstance::EState::PendingInit:
					if (!InStreamingCell->bIsTransitioning)
					{
						InStreamingCell->bIsTransitioning = true;
						InStreamingCell->AssetUserData->NumTransitioningCells++;
					}
					TargetQueue = &PendingInitQueue;
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::PendingInit:
			check(IsValidThread({ .bAllowInGameThread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));
			check(InitializeCell == InStreamingCell);

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Loaded:
					TargetQueue = &LoadedQueue;
					InitializeCell = nullptr;
					break;
				case FStreamingCellInstance::EState::Initialize:
					break;
				case FStreamingCellInstance::EState::Unloaded:
					check(InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = false;
					verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					InStreamingCell->StreamingContext.Reset();
					InStreamingCell->LoadedEntities.Empty();
					InitializeCell = nullptr;
					break;
				default:
					checkNoEntry();
			}

			break;

		case FStreamingCellInstance::EState::Initialize:
			check(IsValidThread({ .bAllowInGameThread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));
			check(InitializeCell == InStreamingCell);

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Initialized:
					check(InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = false;
					verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					InitializeCell = nullptr;
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::Initialized:
			check(IsValidThread({ .bAllowInWorkerthread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::PendingUninit:
					check(!InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = true;
					InStreamingCell->AssetUserData->NumTransitioningCells++;
					TargetQueue = &PendingUninitQueue;
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::PendingUninit:
			check(IsValidThread({ .bAllowInGameThread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));
			check(UninitializeCell == InStreamingCell);

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Uninitialize:
					break;
				case FStreamingCellInstance::EState::Initialized:
					check(InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = false;
					verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					UninitializeCell = nullptr;
					break;
				default:
					checkNoEntry();
			}
			break;

		case FStreamingCellInstance::EState::Uninitialize:
			check(IsValidThread({ .bAllowInGameThread = true }));
			check(IsValidStreamingContext(InStreamingCell, true));
			check(UninitializeCell == InStreamingCell);

			switch (InTargetState)
			{
				case FStreamingCellInstance::EState::Unloaded:
					check(InStreamingCell->bIsTransitioning);
					InStreamingCell->bIsTransitioning = false;
					verify(InStreamingCell->AssetUserData->NumTransitioningCells--);
					InStreamingCell->StreamingContext.Reset();
					InStreamingCell->LoadedEntities.Empty();
					UninitializeCell = nullptr;
					break;
				case FStreamingCellInstance::EState::Loaded:
					InStreamingCell->LoadedEntities.Empty();
					TargetQueue = &LoadedQueue;
					UninitializeCell = nullptr;
					break;
				default:
					checkNoEntry();
			}
			break;
	}

	UE_LOGF(LogEntityStreaming, Verbose, "Streaming cell '%ls' state change: '%ls'->'%ls'", *InStreamingCell->StreamingCell.Guid.ToString(EGuidFormats::Base36Encoded), *LexToString(InStreamingCell->State), *LexToString(InTargetState));

	InStreamingCell->State = InTargetState;

	if (TargetQueue)
	{
		TargetQueue->Enqueue(InStreamingCell);
	}
}
