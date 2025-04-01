// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosMoverSimulation.h"

#include "Chaos/Character/CharacterGroundConstraint.h"
#include "Chaos/Character/CharacterGroundConstraintContainer.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "ChaosMover/ChaosMovementMode.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Utilities/ChaosMoverQueryUtils.h"
#include "Framework/Threading.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoveLibrary/WaterMovementUtils.h"
#include "MovementModeStateMachine.h"
#include "MoverSimulationTypes.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/CharacterGroundConstraintProxy.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosMoverSimulation)

UChaosMoverSimulation::UChaosMoverSimulation()
{
	Blackboard = CreateDefaultSubobject<UMoverBlackboard>(TEXT("ChaosMoverSimulationBlackboard"));
}

const UBaseMovementMode* UChaosMoverSimulation::GetCurrentMovementMode() const
{
	return StateMachine.GetCurrentMode().Get();
}

const UBaseMovementMode* UChaosMoverSimulation::FindMovementModeByName(const FName& Name) const
{
	return StateMachine.FindMovementMode(Name).Get();
}

void UChaosMoverSimulation::InitNetInputData(const FMoverInputCmdContext& InNetInputCmd)
{
	InputCmd = InNetInputCmd;
}

void UChaosMoverSimulation::ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd)
{
	InputCmd = InNetInputCmd;
	bInputCmdOverridden = true;
}

void UChaosMoverSimulation::BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const
{
	OutNetInputCmd = InputCmd;
}

void UChaosMoverSimulation::ApplyNetStateData(const FMoverSyncState& InNetSyncState)
{
	CurrentSyncState = InNetSyncState;
}

void UChaosMoverSimulation::BuildNetStateData(FMoverSyncState& OutNetSyncState) const
{
	OutNetSyncState = CurrentSyncState;
}

void UChaosMoverSimulation::Init(const FInitParams& InitParams)
{
	MovementMixerWeakPtr = InitParams.MovementMixer.Get();
	CharacterConstraintProxy = InitParams.CharacterConstraintProxy;
	PhysicsObject = InitParams.PhysicsObject;
	Solver = InitParams.Solver;
	World = InitParams.World;

	CurrentSyncState = InitParams.InitialSyncState;

	StateMachine.InitDefaultModesAndTransitions(InitParams.ImmediateModeTransition, InitParams.NullMovementMode);
	StateMachine.ClearAllMovementModes();
	StateMachine.ClearAllGlobalTransitions();

	for (const TPair<FName, TWeakObjectPtr<UBaseMovementMode>>& Element : InitParams.ModesToRegister)
	{
		if (Element.Value.Get() == nullptr)
		{
			UE_LOG(LogChaosMover, Warning, TEXT("Invalid Movement Mode type '%s' detected. Mover actor will not function correctly."), *Element.Key.ToString());
			continue;
		}

		if (UChaosMovementMode* ChaosMode = Cast<UChaosMovementMode>(Element.Value.Get()))
		{
			ChaosMode->SetSimulation(this);
		}

		StateMachine.RegisterMovementMode(Element.Key, Element.Value);
	}

	if (InitParams.StartingMovementMode != NAME_None)
	{
		StateMachine.SetDefaultMode(InitParams.StartingMovementMode);
		StateMachine.SetModeImmediately(InitParams.StartingMovementMode);
	}

	for (const TWeakObjectPtr<UBaseMovementModeTransition>& Transition : InitParams.TransitionsToRegister)
	{
		if (UChaosMovementModeTransition* ChaosTransition= Cast<UChaosMovementModeTransition>(Transition.Get()))
		{
			ChaosTransition->SetSimulation(this);
		}

		StateMachine.RegisterGlobalTransition(Transition);
	}

	OnInit();
}

void UChaosMoverSimulation::Deinit()
{
	OnDeinit();
}

void UChaosMoverSimulation::OnInit()
{
	
}

void UChaosMoverSimulation::OnDeinit()
{

}

void UChaosMoverSimulation::SimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Chaos::EnsureIsInPhysicsThreadContext();

	OnPreSimulationTick(TimeStep, InputData);
	OnSimulationTick(TimeStep, InputData, OutputData);
	OnPostSimulationTick(TimeStep, OutputData);
}

void UChaosMoverSimulation::ModifyContacts(Chaos::FCollisionContactModifier& Modifier) const
{
	Chaos::EnsureIsInPhysicsThreadContext();

	OnModifyContacts(Modifier);
}

void UChaosMoverSimulation::PreSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData)
{
	const FMoverDefaultSyncState* DefaultSyncState = CurrentSyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	check(DefaultSyncState);
	check(Blackboard.Get());

	if (const FChaosMoverSimulationDefaultInputs* DefaultInputs = InputData.LocalInputParams.AuxStateCollection.FindDataByType<FChaosMoverSimulationDefaultInputs>())
	{
		UE::ChaosMover::Utils::FFloorSweepParams SweepParams{
			.ResponseParams = DefaultInputs->CollisionResponseParams,
			.QueryParams = DefaultInputs->CollisionQueryParams,
			.Location = DefaultSyncState->GetLocation_WorldSpace(),
			.DeltaPos = DefaultSyncState->GetVelocity_WorldSpace() * TimeStep.StepMs * 0.001f,
			.UpDir = DefaultInputs->UpDir,
			.World = World,
			.QueryDistance = 1.2f * CharacterMode.GetTargetHeight(),
			.QueryRadius = CharacterMode.GetGroundQueryRadius(),
			.MaxWalkSlopeCosine = CharacterMode.GetMaxWalkSlopeCosine(),
			.TargetHeight = CharacterMode.GetTargetHeight(),
			.CollisionChannel = DefaultInputs->CollisionChannel
		};

		FFloorCheckResult FloorResult;
		FWaterCheckResult WaterResult;
		UE::ChaosMover::Utils::FloorSweep_Internal(SweepParams, FloorResult, WaterResult);

		Blackboard->Set(CommonBlackboard::LastFloorResult, FloorResult);
		Blackboard->Set(CommonBlackboard::LastWaterResult, WaterResult);
	}
}

void UChaosMoverSimulation::OnPreSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData)
{
	if (bInputCmdOverridden)
	{
		InputData.InputCmd = InputCmd;
	}

	if (TimeStep.bIsResimulating)
	{
		check(Solver);
		if (Solver->GetEvolution()->IsResetting())
		{
			// Rollback blackboard on the first frame of resimulation
			Blackboard->Invalidate(EInvalidationReason::Rollback);
		}
	}

	// Update the sync state from the current physics state
	FMoverDefaultSyncState& DefaultSyncState = CurrentSyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	if (const Chaos::FPBDRigidParticleHandle* ParticleHandle = UChaosMoverSimulation::GetControlledParticle())
	{
		DefaultSyncState.SetTransforms_WorldSpace(ParticleHandle->GetX(), FRotator(ParticleHandle->GetR()), ParticleHandle->GetV());
	}

	// TODO - make this more extensible
	if (TStrongObjectPtr<UBaseMovementMode> CurrentModePtr = StateMachine.GetCurrentMode().Pin())
	{
		if (IChaosCharacterMovementModeInterface* CharacterMode = Cast<IChaosCharacterMovementModeInterface>(CurrentModePtr.Get()))
		{
			PreSimulationTickCharacter(*CharacterMode, TimeStep, InputData);
		}
	}
}

void UChaosMoverSimulation::OnSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	check(Blackboard.Get());

	FMoverTickStartData TickStartData(InputData.InputCmd, CurrentSyncState, InputData.LocalInputParams);
	FMoverTickEndData TickEndData(&CurrentSyncState, &InputData.LocalInputParams);
	StateMachine.OnSimulationTick(TimeStep, TickStartData, Blackboard.Get(), MovementMixerWeakPtr.Get(), TickEndData);

	// Copy the sync state locally and to the output data
	OutputData.SyncState = TickEndData.SyncState;
	OutputData.LastUsedInputCmd = InputData.InputCmd;

	// Store the delta position and rotation locally
	if (Chaos::FPBDRigidParticleHandle* ParticleHandle = UChaosMoverSimulation::GetControlledParticle())
	{
		const FMoverDefaultSyncState* DefaultSyncState = OutputData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
		check(DefaultSyncState);

		FRotator TmpRotation = DefaultSyncState->GetOrientation_WorldSpace() - FRotator(ParticleHandle->GetR());
		FRotator Winding;
		TmpRotation.GetWindingAndRemainder(Winding, DeltaRotation);

		DeltaPosition = DefaultSyncState->GetLocation_WorldSpace() - ParticleHandle->GetX();
	}
	else
	{
		DeltaPosition = FVector::ZeroVector;
		DeltaRotation = FRotator::ZeroRotator;
	}
}

void UChaosMoverSimulation::PostSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	const FMoverDefaultSyncState* DefaultSyncState = OutputData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	check(DefaultSyncState);

	// Set the particle velocity to hit the target sync state transform
	if (Chaos::FPBDRigidParticleHandle* ParticleHandle = UChaosMoverSimulation::GetControlledParticle())
	{
		ParticleHandle->SetV(DefaultSyncState->GetVelocity_WorldSpace());

		float TargetDeltaFacing = FMath::DegreesToRadians(DeltaRotation.Yaw);
		const float DeltaTimeSeconds = TimeStep.StepMs * 0.001f;
		if (DeltaTimeSeconds > UE_SMALL_NUMBER)
		{
			FVector AngularVelocity = (TargetDeltaFacing / DeltaTimeSeconds) * FVector::UpVector;

			if (!CharacterMode.ShouldCharacterRemainUpright())
			{
				FVector PreviousUp = ParticleHandle->GetR().RotateVector(FVector::UpVector).GetSafeNormal();
				FVector TargetUp = DefaultSyncState->GetOrientation_WorldSpace().Quaternion().RotateVector(FVector::UpVector).GetSafeNormal();
				AngularVelocity += (PreviousUp.Cross(TargetUp).GetSafeNormal() * FMath::Acos(TargetUp.Dot(PreviousUp))) / DeltaTimeSeconds;
			}

			ParticleHandle->SetW(AngularVelocity);
		}
	}
}

void UChaosMoverSimulation::PostSimulationTickCharacterConstraint(const IChaosCharacterConstraintMovementModeInterface& CharacterConstraintMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Chaos::FCharacterGroundConstraintHandle* ConstraintHandle = nullptr;
	if (CharacterConstraintProxy && CharacterConstraintProxy->IsInitialized())
	{
		ConstraintHandle = CharacterConstraintProxy->GetPhysicsThreadAPI();
	}
	if (!ConstraintHandle)
	{
		return;
	}

	if (CharacterConstraintMode.ShouldEnableConstraint() && !ConstraintHandle->IsEnabled())
	{
		EnableCharacterConstraint();
	}
	else if (!CharacterConstraintMode.ShouldEnableConstraint() && ConstraintHandle->IsEnabled())
	{
		DisableCharacterConstraint();
		return;
	}

	// Update the constraint settings if the mode changes
	// TODO - Add an initialize for this so we don't have to set it every frame
	//if (CurrentSyncState.MovementMode != OutputData.SyncState.MovementMode)
	{
		Chaos::FCharacterGroundConstraintSettings& Settings = ConstraintHandle->GetSettings_Mutable();
		CharacterConstraintMode.UpdateConstraintSettings(Settings);
	}

	FMoverDefaultSyncState* DefaultSyncState = OutputData.SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>();
	check(DefaultSyncState);
	check(Blackboard.Get());

	FFloorCheckResult FloorResult;

	// Update the constraint data based on the floor result
	if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.bBlockingHit)
	{
		// Set the ground particle on the constraint
		Chaos::FGeometryParticleHandle* GroundParticle = nullptr;

		if (Chaos::FPhysicsObjectHandle GroundPhysicsObject = FloorResult.HitResult.PhysicsObject)
		{
			Chaos::FReadPhysicsObjectInterface_Internal ReadInterface = Chaos::FPhysicsObjectInternalInterface::GetRead();
			if (!ReadInterface.AreAllDisabled({ GroundPhysicsObject }))
			{
				GroundParticle = ReadInterface.GetParticle(GroundPhysicsObject);
				if (ReadInterface.AreAllSleeping({ GroundPhysicsObject }))
				{
					Chaos::FWritePhysicsObjectInterface_Internal WriteInterface = Chaos::FPhysicsObjectInternalInterface::GetWrite();
					WriteInterface.WakeUp({ GroundPhysicsObject });
				}
			}
		}
		ConstraintHandle->SetGroundParticle(GroundParticle);

		// Set the max walkable slope angle using any override from the hit component
		float WalkableSlopeCosine = ConstraintHandle->GetSettings().CosMaxWalkableSlopeAngle;
		if (const TStrongObjectPtr<UPrimitiveComponent> PrimComp = FloorResult.HitResult.Component.Pin())
		{
			const FWalkableSlopeOverride& SlopeOverride = PrimComp->GetWalkableSlopeOverride();
			WalkableSlopeCosine = SlopeOverride.ModifyWalkableFloorZ(WalkableSlopeCosine);
		}

		if (!FloorResult.bWalkableFloor)
		{
			WalkableSlopeCosine = 2.0f;
		}

		ConstraintHandle->SetData({
			FloorResult.HitResult.ImpactNormal,
			DeltaPosition,
			DeltaRotation.Yaw,
			FloorResult.FloorDist,
			WalkableSlopeCosine
			});

		// Note: We want to record the movement base but we don't record the transform
		// so don't use this to get a relative transform for the sync state
		DefaultSyncState->SetMovementBase(FloorResult.HitResult.GetComponent());
	}
	else
	{
		ConstraintHandle->SetGroundParticle(nullptr);
		DefaultSyncState->SetMovementBase(nullptr);
		ConstraintHandle->SetData({
			ConstraintHandle->GetSettings().VerticalAxis,
			Chaos::FVec3::ZeroVector,
			0.0,
			1.0e10,
			0.5f
			});
	}
}

void UChaosMoverSimulation::OnPostSimulationTick(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	// TODO - make this more extensible
	if (TStrongObjectPtr<UBaseMovementMode> CurrentModePtr = StateMachine.GetCurrentMode().Pin())
	{
		if (IChaosCharacterMovementModeInterface* CharacterMode = Cast<IChaosCharacterMovementModeInterface>(CurrentModePtr.Get()))
		{
			PostSimulationTickCharacter(*CharacterMode, TimeStep, OutputData);
		}

		if (IChaosCharacterConstraintMovementModeInterface* CharacterConstraintMode = Cast<IChaosCharacterConstraintMovementModeInterface>(CurrentModePtr.Get()))
		{
			PostSimulationTickCharacterConstraint(*CharacterConstraintMode, TimeStep, OutputData);
		}
		else
		{
			DisableCharacterConstraint();
		}
	}

	CurrentSyncState = OutputData.SyncState;
}

void UChaosMoverSimulation::OnModifyContacts(Chaos::FCollisionContactModifier& Modifier) const
{
}

const TArray<UE::ChaosMover::FMovementModeChangeEvent>& UChaosMoverSimulation::GetQueuedModeChangeEvents() const
{
	return StateMachine.GetQueuedModeChangeEvents();
}

void UChaosMoverSimulation::ClearQueuedModeChangeEvents()
{
	return StateMachine.ClearQueuedModeChangeEvents();
}

Chaos::FPBDRigidParticleHandle* UChaosMoverSimulation::GetControlledParticle() const
{
	if (PhysicsObject)
	{
		Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
		return Interface.GetRigidParticle(PhysicsObject);
	}
	return nullptr;
}

void UChaosMoverSimulation::EnableCharacterConstraint()
{
	Chaos::FCharacterGroundConstraintHandle* ConstraintHandle;
	if (CharacterConstraintProxy && CharacterConstraintProxy->IsInitialized())
	{
		ConstraintHandle = CharacterConstraintProxy->GetPhysicsThreadAPI();

		if (ConstraintHandle->GetCharacterParticle())
		{
			ConstraintHandle->SetEnabled(true);
		}
	}
}

void UChaosMoverSimulation::DisableCharacterConstraint()
{
	Chaos::FCharacterGroundConstraintHandle* ConstraintHandle;
	if (CharacterConstraintProxy && CharacterConstraintProxy->IsInitialized())
	{
		ConstraintHandle = CharacterConstraintProxy->GetPhysicsThreadAPI();

		ConstraintHandle->SetEnabled(false);
	}
}