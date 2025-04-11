// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tasks/MassLookAtTask.h"
#include "MassAIBehaviorTypes.h"
#include "MassLookAtFragments.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "MassStateTreeDependency.h"

bool FMassLookAtTask::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(MassSignalSubsystemHandle);
	Linker.LinkExternalData(LookAtHandle);
	
	return true;
}

void FMassLookAtTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const
{
	Builder.AddReadWrite<FMassLookAtFragment>();
	// @todo LookAt: this is only needed when InstanceData.Duration, but there's no way to tell at this point.
	Builder.AddReadWrite<UMassSignalSubsystem>();
}

EStateTreeRunStatus FMassLookAtTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
	
	InstanceData.Time = 0.f;
	
	const FMassStateTreeExecutionContext& MassStateTreeContext = static_cast<FMassStateTreeExecutionContext&>(Context);
	FMassLookAtFragment* LookAtFragment = MassStateTreeContext.GetExternalDataPtr(LookAtHandle);
	if (LookAtFragment != nullptr)
	{
		MassStateTreeContext.GetMassEntityExecutionContext().Defer()
			.PushCommand<FMassDeferredCreateCommand>(
				[&Context, SelfEntity = MassStateTreeContext.GetEntity()
				, &InstanceData
				, Mode = LookAtMode
				, Priority = Priority
				, InterpolationSpeed = InterpolationSpeed
				, CustomInterpolationSpeed = CustomInterpolationSpeed]
				(FMassEntityManager& InEntityManager)
				{
					const FMassArchetypeCompositionDescriptor Composition{FMassFragmentBitSet(*FMassLookAtRequestFragment::StaticStruct())};

					constexpr int32 NumRequestsToCreate = 1;
					TArray<FMassEntityHandle> Requests;
					const TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext =
						InEntityManager.BatchCreateEntities(InEntityManager.CreateArchetype(Composition), NumRequestsToCreate, Requests);

					if (Requests.Num() == NumRequestsToCreate)
					{
						InstanceData.Request = Requests.Top();
						FMassLookAtRequestFragment RequestFragment
						{
							SelfEntity
							, Priority
							, Mode
							, InstanceData.TargetEntity
							, InterpolationSpeed
							, CustomInterpolationSpeed
						};

						// When using 'LookAtEntity' we validate the target entity to use it,
						// or we use the default 'LookForward' as fallback.
						if (Mode == EMassLookAtMode::LookAtEntity)
						{
							if (!InstanceData.TargetEntity.IsSet())
							{
								MASSBEHAVIOR_LOG(Error, TEXT("Failed LookAt: invalid target entity"));
								RequestFragment.LookAtMode = EMassLookAtMode::LookForward;
								RequestFragment.TargetEntity = {};
							}
						}

						InEntityManager.SetEntityFragmentValues(InstanceData.Request, { FInstancedStruct::Make(RequestFragment) });
					}
				});

		LookAtFragment->RandomGazeMode = RandomGazeMode;
		LookAtFragment->RandomGazeYawVariation = RandomGazeYawVariation;
		LookAtFragment->RandomGazePitchVariation = RandomGazePitchVariation;
		LookAtFragment->bRandomGazeEntities = bRandomGazeEntities;

		// A Duration <= 0 indicates that the task runs until a transition in the state tree stops it.
		// Otherwise we schedule a signal to end the task.
		if (InstanceData.Duration > 0.0f)
		{
			UMassSignalSubsystem& MassSignalSubsystem = MassStateTreeContext.GetExternalData(MassSignalSubsystemHandle);
			MassSignalSubsystem.DelaySignalEntityDeferred(MassStateTreeContext.GetMassEntityExecutionContext(), UE::Mass::Signals::LookAtFinished, MassStateTreeContext.GetEntity(), InstanceData.Duration);
		}
	}

	// LookAt are considered optional so we are returning an immediate success when fragment is missing and a specific duration was specified.
	if (LookAtFragment == nullptr && InstanceData.Duration > 0.0f)
	{
		return EStateTreeRunStatus::Succeeded;
	}

	return EStateTreeRunStatus::Running;
}

void FMassLookAtTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	const FMassStateTreeExecutionContext& MassStateTreeContext = static_cast<FMassStateTreeExecutionContext&>(Context);

	// Reset gaze directly since it is used only by the task and not by the requests
	if (FMassLookAtFragment* LookAtFragment = MassStateTreeContext.GetExternalDataPtr(LookAtHandle))
	{
		LookAtFragment->ResetGaze();

		// Destroy any associated request for the main LookAt
		FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
		if (InstanceData.Request.IsSet())
		{
			MassStateTreeContext.GetMassEntityExecutionContext().Defer()
				.PushCommand<FMassDeferredDestroyCommand>([Request = InstanceData.Request](FMassEntityManager& InEntityManager)
				{
					InEntityManager.DestroyEntity(Request);
				});

			InstanceData.Request.Reset();
		}
	}
}

EStateTreeRunStatus FMassLookAtTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	FInstanceDataType& InstanceData = Context.GetInstanceData(*this);
	
	InstanceData.Time += DeltaTime;
	
	return InstanceData.Duration <= 0.0f ? EStateTreeRunStatus::Running : (InstanceData.Time < InstanceData.Duration ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded);
}
