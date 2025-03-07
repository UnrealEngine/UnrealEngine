// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassLookAtSubsystem.h"
#include "GameFramework/Pawn.h"
#include "MassActorSubsystem.h"
#include "MassAIBehaviorTypes.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Debugger/StateTreeDebuggerTypes.h"

namespace UE::Mass::LookAt::Private
{

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdSendLookAtPlayerRequestToAll(
	TEXT("ai.debug.mass.SendLookAtPlayerRequestToAll"),
	TEXT(""),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, const UWorld* World, FOutputDevice& OutputDevice)
		{
			UMassActorSubsystem* ActorSubsystem = World->GetSubsystem<UMassActorSubsystem>();
			if (ActorSubsystem == nullptr)
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("%hs failure: unable to find MassActorSubsystem"));
				return;
			}

			const APlayerController* PlayerController = World->GetFirstPlayerController();
			if (PlayerController == nullptr)
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("%hs failure: unable to find the player controller"));
				return;
			}

			const APawn* PlayerPawn = PlayerController->GetPawn();
			if (PlayerPawn == nullptr)
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("%hs failure: unable to find the player pawn"));
				return;
			}

			UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
			if (ActorSubsystem == nullptr)
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("%hs failure: unable to find UMassEntitySubsystem"));
				return;
			}

			const FMassEntityHandle PlayerEntity = ActorSubsystem->GetEntityHandleFromActor(PlayerPawn);
			if (!PlayerEntity.IsSet())
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("%hs failure: unable to find a MassEntity associated to the player"));
				return;
			}

			// Create requests for all entities with a MassLookAtFragment
			TSharedPtr<FMassCommandBuffer> CommandBuffer = MakeShareable(new FMassCommandBuffer());
			CommandBuffer->PushCommand<FMassDeferredCreateCommand>([PlayerEntity](FMassEntityManager& InEntityManager)
				{
					FMassEntityQuery EntityQuery(InEntityManager.AsShared());
					EntityQuery.AddRequirement<FMassLookAtFragment>(EMassFragmentAccess::ReadOnly);

					// @todo LookAt: replace this part by FMassEntityQuery::GetMatchingEntityHandles() once available
					TArray<FMassEntityHandle> Viewers;
					FMassExecutionContext Context(InEntityManager, 0.0f);
					EntityQuery.ForEachEntityChunk(Context, [&Viewers](const FMassExecutionContext& Context)
						{
							Viewers.Append(Context.GetEntities());
						});

					FMassArchetypeCompositionDescriptor Composition;
					Composition.Fragments.Add(*FMassLookAtRequestFragment::StaticStruct());

					TArray<FMassEntityHandle> Requests;
					const TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext =
						InEntityManager.BatchCreateEntities(InEntityManager.CreateArchetype(Composition), Viewers.Num(), Requests);

					check(Viewers.Num() == Requests.Num());
					for (int Index = 0; Index < Requests.Num(); ++Index)
					{
						InEntityManager.SetEntityFragmentValues(Requests[Index]
							, { FInstancedStruct::Make(FMassLookAtRequestFragment{Viewers[Index], PlayerEntity}) });
					}
				});

			ExecuteOnGameThread(UE_SOURCE_LOCATION, [WeakEntityManager = EntitySubsystem->GetMutableEntityManager().AsWeak(), CommandBuffer]()
				{
					if (const TSharedPtr<FMassEntityManager> SharedEntityManager = WeakEntityManager.Pin())
					{
						SharedEntityManager->FlushCommands(CommandBuffer);
					}
					else
					{
						CommandBuffer->CancelCommands();
					}
				});
		}
	));

} // UE::Mass::LookAt::Private

//----------------------------------------------------------------------//
//  UMassLookAtSubsystem
//----------------------------------------------------------------------//
void UMassLookAtSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	OverrideSubsystemTraits<UMassLookAtSubsystem>(Collection);
}

TStatId UMassLookAtSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMassLookAtSubsystem, STATGROUP_Tickables);
}

void UMassLookAtSubsystem::RegisterRequests(const FMassExecutionContext& InContext, TArray<FRequest>&& InRequests)
{
	TArray<int32> DirtyViewers;
	DirtyViewers.Reserve(InRequests.Num());

	{
		UE_MT_SCOPED_WRITE_ACCESS(RequestsAccessDetector);

		ActiveRequests.Reserve(ActiveRequests.Num() + (InRequests.Num() - ActiveRequestsFreeList.Num()));

		for (const FRequest& NewRequest : InRequests)
		{
			if (!NewRequest.Parameters.TargetEntity.IsSet())
			{
				UE_VLOG_UELOG(this, LogMassBehavior, Error, TEXT("Ignoring LookAt request: invalid target entity"));
				continue;
			}

			int32 NewRequestIndex = INDEX_NONE;
			if (ActiveRequestsFreeList.Num())
			{
				NewRequestIndex = ActiveRequestsFreeList.Pop();
				ActiveRequests[NewRequestIndex] = NewRequest;
			}
			else
			{
				NewRequestIndex = ActiveRequests.Add(NewRequest);
			}

			int32 ViewerDataIndex = PerViewerRequests.IndexOfByPredicate([ViewerEntity = NewRequest.Parameters.ViewerEntity](const FViewerRequest& ViewerRequest)
			{
				return ViewerEntity == ViewerRequest.Viewer;
			});

			if (ViewerDataIndex == INDEX_NONE)
			{
				ViewerDataIndex = PerViewerRequests.Num();
				PerViewerRequests.AddDefaulted_GetRef().Viewer = NewRequest.Parameters.ViewerEntity;
			}

			DirtyViewers.Add(ViewerDataIndex);
			PerViewerRequests[ViewerDataIndex].RequestIndices.Add(NewRequestIndex);
		}
	}

	UpdateLookAts(InContext, DirtyViewers);
}

void UMassLookAtSubsystem::UnregisterRequests(const FMassExecutionContext& InContext, const TConstArrayView<FMassEntityHandle> InRequests)
{
	TArray<int32> DirtyViewers;
	DirtyViewers.Reserve(InRequests.Num());

	{
		UE_MT_SCOPED_WRITE_ACCESS(RequestsAccessDetector);

		for (const FMassEntityHandle& RemovedRequest : InRequests)
		{
			int32 InvalidatedIndex = INDEX_NONE;
			FMassEntityHandle ViewerEntity;

			for (int32 ActiveRequestIndex = 0; ActiveRequestIndex < ActiveRequests.Num(); ++ActiveRequestIndex)
			{
				if (ActiveRequests[ActiveRequestIndex].RequestHandle == RemovedRequest)
				{
					InvalidatedIndex = ActiveRequestIndex;

					// Invalidate entry and add to the free list
					ViewerEntity = ActiveRequests[ActiveRequestIndex].Parameters.ViewerEntity;
					ActiveRequests[ActiveRequestIndex].RequestHandle = FMassEntityHandle();
					ActiveRequestsFreeList.Push(ActiveRequestIndex);
					break;
				}
			}

			if (ensureMsgf(InvalidatedIndex != INDEX_NONE, TEXT("Trying to remove a request that was never registered")))
			{
				const int32 ViewerDataIndex = PerViewerRequests.IndexOfByPredicate([ViewerEntity](const FViewerRequest& ViewerRequest)
					{
						return ViewerEntity == ViewerRequest.Viewer;
					});

				if (ensureMsgf(ViewerDataIndex != INDEX_NONE, TEXT("Unable to find the per viewer data; looks like a bookkeeping issue")))
				{
					DirtyViewers.Add(ViewerDataIndex);
					PerViewerRequests[ViewerDataIndex].RequestIndices.Remove(InvalidatedIndex);
				}
			}
		}
	}

	UpdateLookAts(InContext, DirtyViewers);
}

void UMassLookAtSubsystem::UpdateLookAts(const FMassExecutionContext& Context, const TConstArrayView<int32> DirtyViewers)
{
	TArray<TPair<FMassEntityHandle, FMassLookAtRequestFragment>> Updated;
	for (int32 DirtyViewerIndex : DirtyViewers)
	{
		check(PerViewerRequests.IsValidIndex(DirtyViewerIndex));

		int32 SelectedRequestIndex = INDEX_NONE;

		for (const int32 RequestIndex : PerViewerRequests[DirtyViewerIndex].RequestIndices)
		{
			check(ActiveRequests.IsValidIndex(RequestIndex));

			SelectedRequestIndex = RequestIndex;
			break;

			// @todo LookAt: Add and handle priorities
			//if (SelectedRequestIndex == INDEX_NONE)
			//{
			//	SelectedRequestIndex = RequestIndex;
			//	continue;
			//}


			//if (ActiveRequests[RequestIndex].Parameters.Priority
			//	> ActiveRequests[SelectedRequestIndex].Parameters.Priority)
			//{
			//	SelectedRequestIndex = RequestIndex;
			//}
		}

		Updated.Add(
			{
				PerViewerRequests[DirtyViewerIndex].Viewer
				, SelectedRequestIndex != INDEX_NONE ? ActiveRequests[SelectedRequestIndex].Parameters : FMassLookAtRequestFragment{}
			});
	}

	Context.Defer().PushCommand<FMassDeferredSetCommand>([Updated = MoveTemp(Updated)](const FMassEntityManager& Manager)
		{
			for (const TPair<FMassEntityHandle, FMassLookAtRequestFragment>& Pair : Updated)
			{
				if (FMassLookAtFragment* LookAtFragment = Manager.GetFragmentDataPtr<FMassLookAtFragment>(Pair.Key))
				{
					if (LookAtFragment->TrackedEntity == Pair.Value.TargetEntity)
					{
						continue;
					}

					// Only update main LookAt information and don't modify gaze related one
					if (Pair.Value.TargetEntity.IsSet())
					{
						LookAtFragment->LookAtMode = EMassLookAtMode::LookAtEntity;
						LookAtFragment->TrackedEntity = Pair.Value.TargetEntity;
					}
					else
					{
						LookAtFragment->LookAtMode = EMassLookAtMode::LookForward;
					}
				}
			}
		});
}
