// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosMoverSimulation.h"

#include "Chaos/Character/CharacterGroundConstraint.h"
#include "Chaos/Character/CharacterGroundConstraintContainer.h"
#include "Chaos/ContactModification.h"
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

const UMoverBlackboard* UChaosMoverSimulation::GetBlackboard() const
{
	return Blackboard;
}

UMoverBlackboard* UChaosMoverSimulation::GetBlackboard_Mutable()
{
	return Blackboard;
}

const FMoverDataCollection& UChaosMoverSimulation::GetLocalSimInput() const
{
	return LocalSimInput;
}

FMoverDataCollection& UChaosMoverSimulation::GetLocalSimInput_Mutable()
{
	// Only the Gameplay Thread is allowed to write to the local simulation input data collection
	Chaos::EnsureIsInGameThreadContext();

	return LocalSimInput;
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

void UChaosMoverSimulation::ModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const
{
	Chaos::EnsureIsInPhysicsThreadContext();

	if (TStrongObjectPtr<const UBaseMovementMode> CurrentModePtr = StateMachine.GetCurrentMode().Pin())
	{
		if (const UChaosMovementMode* ChaosMode = Cast<UChaosMovementMode>(CurrentModePtr.Get()))
		{
			// Base contact modification
			// Disable collisions for actors and components on the ignore list in the query params
			if (ChaosMode->IgnoredCollisionMode == EChaosMoverIgnoredCollisionMode::DisableCollisionsWithIgnored)
			{
				Chaos::FGeometryParticleHandle* UpdatedParticle = nullptr;
				const FChaosMoverSimulationDefaultInputs* SimInputs = InputData.LocalInputParams.AuxStateCollection.FindDataByType<FChaosMoverSimulationDefaultInputs>();
				if (SimInputs)
				{
					Chaos::FReadPhysicsObjectInterface_Internal ReadInterface = Chaos::FPhysicsObjectInternalInterface::GetRead();
					UpdatedParticle = ReadInterface.GetParticle(SimInputs->PhysicsObject);
				}

				if (!UpdatedParticle)
				{
					return;
				}

				for (Chaos::FContactPairModifier& PairModifier : Modifier.GetContacts(UpdatedParticle))
				{
					const int32 OtherIdx = UpdatedParticle == PairModifier.GetParticlePair()[0] ? 1 : 0;

					if (const Chaos::FShapeInstance* Shape = PairModifier.GetShape(OtherIdx))
					{
						uint32 ComponentID = ChaosInterface::GetSimulationFilterData(*Shape).Word2;
						if (SimInputs->CollisionQueryParams.GetIgnoredComponents().Contains(ComponentID))
						{
							PairModifier.Disable();
							continue;
						}

						uint32 ActorID = ChaosInterface::GetQueryFilterData(*Shape).Word0;
						if (SimInputs->CollisionQueryParams.GetIgnoredSourceObjects().Contains(ActorID))
						{
							PairModifier.Disable();
							continue;
						}

						FMaskFilter ShapeMaskFilter = ChaosInterface::GetQueryFilterData(*Shape).Word3 >> (32u - NumExtraFilterBits);
						if (SimInputs->CollisionQueryParams.IgnoreMask & ShapeMaskFilter)
						{
							PairModifier.Disable();
							continue;
						}
					}
				}
			}

			// Mode specific contact modification
			ChaosMode->ModifyContacts(TimeStep, InputData, OutputData, Modifier);
		}
	}

	OnModifyContacts(TimeStep, InputData, OutputData, Modifier);
}

void UChaosMoverSimulation::PreSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData)
{
	// Add inputs if we don't have them and make sure we have a valid input
	FCharacterDefaultInputs& CharacterDefaultInputs = InputData.InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
	if (CharacterDefaultInputs.GetMoveInputType() == EMoveInputType::Invalid)
	{
		CharacterDefaultInputs.SetMoveInput(EMoveInputType::DirectionalIntent, FVector::ZeroVector);
	}

	if (!CharacterDefaultInputs.SuggestedMovementMode.IsNone())
	{
		StateMachine.QueueNextMode(CharacterDefaultInputs.SuggestedMovementMode);
		CharacterDefaultInputs.SuggestedMovementMode = NAME_None;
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
}

void UChaosMoverSimulation::PostSimulationTickCharacter(const IChaosCharacterMovementModeInterface& CharacterMode, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	FChaosMoverCharacterSimState& CharacterSimState = InternalSimData.FindOrAddMutableDataByType<FChaosMoverCharacterSimState>();
	const FMoverDefaultSyncState* DefaultSyncState = OutputData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	check(DefaultSyncState);

	if (Chaos::FPBDRigidParticleHandle* ParticleHandle = UChaosMoverSimulation::GetControlledParticle())
	{
		// Store the delta position and rotation locally
		FRotator DeltaRotation = DefaultSyncState->GetOrientation_WorldSpace() - FRotator(ParticleHandle->GetR());
		FRotator Winding, Remainder;
		DeltaRotation.GetWindingAndRemainder(Winding, Remainder);

		CharacterSimState.TargetDeltaPosition = DefaultSyncState->GetLocation_WorldSpace() - ParticleHandle->GetX();
		CharacterSimState.TargetDeltaFacing = FMath::DegreesToRadians(Remainder.Yaw);

		// Set the particle velocity to hit the target sync state transform
		ParticleHandle->SetV(DefaultSyncState->GetVelocity_WorldSpace());
		const float DeltaTimeSeconds = TimeStep.StepMs * 0.001f;
		if (DeltaTimeSeconds > UE_SMALL_NUMBER)
		{
			FVector AngularVelocity = (CharacterSimState.TargetDeltaFacing / DeltaTimeSeconds) * FVector::UpVector;

			if (!CharacterMode.ShouldCharacterRemainUpright())
			{
				FVector PreviousUp = ParticleHandle->GetR().RotateVector(FVector::UpVector).GetSafeNormal();
				FVector TargetUp = DefaultSyncState->GetOrientation_WorldSpace().Quaternion().RotateVector(FVector::UpVector).GetSafeNormal();
				AngularVelocity += (PreviousUp.Cross(TargetUp).GetSafeNormal() * FMath::Acos(TargetUp.Dot(PreviousUp))) / DeltaTimeSeconds;
			}

			ParticleHandle->SetW(AngularVelocity);
		}
	}
	else
	{
		CharacterSimState.TargetDeltaPosition = FVector::ZeroVector;
		CharacterSimState.TargetDeltaFacing = 0.0f;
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

		FChaosMoverCharacterSimState* CharacterSimState = InternalSimData.FindMutableDataByType<FChaosMoverCharacterSimState>();
		check(CharacterSimState);

		ConstraintHandle->SetData({
			FloorResult.HitResult.ImpactNormal,
			CharacterSimState->TargetDeltaPosition,
			CharacterSimState->TargetDeltaFacing,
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

void UChaosMoverSimulation::OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) const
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

void UChaosMoverSimulation::K2_QueueInstantMovementEffect(const int32& EffectAsRawData)
{
	// This will never be called, the exec version below will be hit instead
	checkNoEntry();
}

DEFINE_FUNCTION(UChaosMoverSimulation::execK2_QueueInstantMovementEffect)
{
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	void* EffectPtr = Stack.MostRecentPropertyAddress;
	FStructProperty* StructProp = CastField<FStructProperty>(Stack.MostRecentProperty);

	P_FINISH;

	P_NATIVE_BEGIN;

	const bool bHasValidStructProp = StructProp && StructProp->Struct && StructProp->Struct->IsChildOf(FInstantMovementEffect::StaticStruct());

	if (ensureMsgf((bHasValidStructProp && EffectPtr), TEXT("An invalid type (%s) was sent to a QueueInstantMovementEffect node. A struct derived from FInstantMovementEffect is required. No Movement Effect will be queued."),
		StructProp ? *GetNameSafe(StructProp->Struct) : *Stack.MostRecentProperty->GetClass()->GetName()))
	{
		// Could we steal this instead of cloning? (move semantics)
		FInstantMovementEffect* EffectAsBasePtr = reinterpret_cast<FInstantMovementEffect*>(EffectPtr);
		FInstantMovementEffect* ClonedMove = EffectAsBasePtr->Clone();

		P_THIS->QueueInstantMovementEffect(TSharedPtr<FInstantMovementEffect>(ClonedMove));
	}

	P_NATIVE_END;
}


void UChaosMoverSimulation::QueueInstantMovementEffect(TSharedPtr<FInstantMovementEffect> InstantMovementEffect)
{
	StateMachine.QueueInstantMovementEffect(InstantMovementEffect);
}
