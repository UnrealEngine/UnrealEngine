// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceCharacterMovementPredictor.h"

#include "ActorEntitySubsystem.h"
#include "Components/SceneComponent.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

DEFINE_LOG_CATEGORY(LogCadenceExternalPose);

static bool GExternalPoseCacheSimulatedProxies = true;
static FAutoConsoleVariableRef CVarExternalPoseCacheSimulatedProxies(TEXT("cadence.ExternalPoseCache.SimulatedProxies"), GExternalPoseCacheSimulatedProxies,
	TEXT("The pose recording of cadence.ExternalPoseCache also runs for the root of a simulated proxy character, so a resim reads another player's character ")
	TEXT("where the forward frame read it. Off, it runs for the owning client's pawn alone."),
	ECVF_Default);

namespace UE::CadenceSceneGraph::Private
{
	/** The world's actor entity subsystem, looked up once per world per frame: a world without one answers every lookup with a scan of all its subsystems. */
	static UActorEntitySubsystem* FindActorEntitySubsystem(const verse::entity& Entity)
	{
		static TWeakObjectPtr<const UWorld> CachedWorld;
		static TWeakObjectPtr<UActorEntitySubsystem> CachedSubsystem;
		static uint64 CachedFrame = TNumericLimits<uint64>::Max();
		check(IsInGameThread());
		const UWorld* World = Entity.GetWorld();
		if (CachedFrame != GFrameCounter || CachedWorld.Get() != World)
		{
			CachedWorld = World;
			CachedFrame = GFrameCounter;
			CachedSubsystem = UActorEntitySubsystem::Get(&Entity);
		}
		return CachedSubsystem.Get();
	}
}

TUniquePtr<FCadenceCharacterMovementPredictor> FCadenceCharacterMovementPredictor::Create(const verse::entity& Entity)
{
	if (UActorEntitySubsystem* ActorEntities = UE::CadenceSceneGraph::Private::FindActorEntitySubsystem(Entity))
	{
		APawn* Pawn = Cast<APawn>(ActorEntities->FindActorForEntity(&Entity));
		if (Pawn && ActorEntities->FindEntityForActor(Pawn, false) == &Entity)
		{
			// A root entity maps to the actor even when its root component has no separate entity mapping.
			const USceneComponent* RootComponent = Pawn->GetRootComponent();
			UCharacterMovementComponent* CharacterMovement = Cast<UCharacterMovementComponent>(Pawn->GetMovementComponent());
			if (CharacterMovement && RootComponent && CharacterMovement->UpdatedComponent == RootComponent)
			{
				return MakeUnique<FCadenceCharacterMovementPredictor>(*CharacterMovement);
			}
		}
	}
	return nullptr;
}

FCadenceCharacterMovementPredictor::FCadenceCharacterMovementPredictor(UCharacterMovementComponent& InMovement)
	: Movement(&InMovement)
{
	CorrectionAppliedHandle = InMovement.OnClientCorrectionApplied.AddRaw(this, &FCadenceCharacterMovementPredictor::HandleCorrectionApplied, TNonNullPtr<UCharacterMovementComponent>(&InMovement));
}

FCadenceCharacterMovementPredictor::~FCadenceCharacterMovementPredictor()
{
	if (UCharacterMovementComponent* CharacterMovement = Movement.Get())
	{
		CharacterMovement->OnClientCorrectionApplied.Remove(CorrectionAppliedHandle);
	}
}

bool FCadenceCharacterMovementPredictor::IsMovingRoot(const verse::transform_component& Transform) const
{
	const UCharacterMovementComponent* CharacterMovement = Movement.Get();
	if (const APawn* Pawn = CharacterMovement ? CharacterMovement->GetPawnOwner() : nullptr)
	{
		const USceneComponent* RootComponent = Pawn->GetRootComponent();
		/** Not a pawn this client has authority over: there the entity can drive the actor, and a pose put on it for a resimulated frame would move the pawn. */
		const bool bReplicatedHere = Pawn->GetLocalRole() == ROLE_AutonomousProxy || (GExternalPoseCacheSimulatedProxies && Pawn->GetLocalRole() == ROLE_SimulatedProxy);
		if (bReplicatedHere && Pawn->GetMovementComponent() == CharacterMovement && RootComponent && CharacterMovement->UpdatedComponent == RootComponent)
		{
			const verse::entity* Entity = Transform.GetEntity();
			const UActorEntitySubsystem* ActorEntities = Entity ? UE::CadenceSceneGraph::Private::FindActorEntitySubsystem(*Entity) : nullptr;
			return ActorEntities && ActorEntities->IsTransformBridgedTo(Transform, *RootComponent);
		}
	}
	return false;
}

TOptional<double> FCadenceCharacterMovementPredictor::GetMoveKey()
{
	const UCharacterMovementComponent* CharacterMovement = Movement.Get();
	const APawn* Pawn = CharacterMovement ? CharacterMovement->GetPawnOwner() : nullptr;
	if (Pawn != nullptr && Pawn->GetLocalRole() == ROLE_AutonomousProxy && CharacterMovement->HasPredictionData_Client())
	{
		const float TimeStamp = CharacterMovement->GetPredictionData_Client_Character()->CurrentTimeStamp;
		NoteTimeStamp(TimeStamp);
		return ToMoveKey(TimeStamp, false);
	}
	return {};
}

FTransform FCadenceCharacterMovementPredictor::GetPredictedPose() const
{
	const UCharacterMovementComponent* CharacterMovement = Movement.Get();
	if (const USceneComponent* UpdatedComponent = CharacterMovement ? CharacterMovement->UpdatedComponent.Get() : nullptr)
	{
		return FTransform(UpdatedComponent->GetComponentQuat(), UpdatedComponent->GetComponentLocation());
	}
	return FTransform::Identity;
}

double FCadenceCharacterMovementPredictor::GetMaxTravel(float DeltaSeconds) const
{
	const UCharacterMovementComponent* CharacterMovement = Movement.Get();
	if (const USceneComponent* UpdatedComponent = CharacterMovement ? CharacterMovement->UpdatedComponent.Get() : nullptr)
	{
		// A substep can move the pawn and then end the frame at rest, so the end velocity alone can undercount the frame's travel.
		const double Speed = FMath::Max(CharacterMovement->Velocity.Size(), static_cast<double>(CharacterMovement->GetMaxSpeed()));
		return Speed * DeltaSeconds + UpdatedComponent->Bounds.SphereRadius;
	}
	return 0.0;
}

void FCadenceCharacterMovementPredictor::NoteTimeStamp(float TimeStamp)
{
	if (const UCharacterMovementComponent* CharacterMovement = Movement.Get())
	{
		if (LastTimeStamp >= 0.0f && TimeStamp + 0.5f * CharacterMovement->MinTimeBetweenTimeStampResets < LastTimeStamp)
		{
			ResetSeconds += CharacterMovement->MinTimeBetweenTimeStampResets;
		}
		LastTimeStamp = TimeStamp;
	}
}

double FCadenceCharacterMovementPredictor::ToMoveKey(float TimeStamp, bool bBeforeLastReset) const
{
	const UCharacterMovementComponent* CharacterMovement = Movement.Get();
	const double Offset = bBeforeLastReset && CharacterMovement ? ResetSeconds - CharacterMovement->MinTimeBetweenTimeStampResets : ResetSeconds;
	return static_cast<double>(TimeStamp) + Offset;
}

void FCadenceCharacterMovementPredictor::HandleCorrectionApplied(TNonNullPtr<UCharacterMovementComponent> InMovement)
{
	const FNetworkPredictionData_Client_Character* ClientData = InMovement->HasPredictionData_Client() ? InMovement->GetPredictionData_Client_Character() : nullptr;
	const FSavedMove_Character* AckedMove = ClientData ? ClientData->LastAckedMove.Get() : nullptr;
	const USceneComponent* UpdatedComponent = InMovement->UpdatedComponent;
	if (AckedMove && UpdatedComponent)
	{
		NoteTimeStamp(ClientData->CurrentTimeStamp);

		// The CMC only owns the pawn's pose while its UpdatedComponent is unattached and not in MOVE_None. A correction spanning any move
		// where it didn't (seated in a vehicle, say) says nothing about where the pawn was.
		bool bMovementOwnsPose = InMovement->MovementMode != MOVE_None && !UpdatedComponent->GetAttachParent();
		for (const FSavedMovePtr& SavedMove : ClientData->SavedMoves)
		{
			if (!bMovementOwnsPose)
			{
				break;
			}

			TEnumAsByte<EMovementMode> StartMode;
			TEnumAsByte<EMovementMode> EndMode;
			TEnumAsByte<EMovementMode> GroundMode;
			uint8 CustomMode = 0;
			InMovement->UnpackNetworkMovementMode(SavedMove->StartPackedMovementMode, StartMode, CustomMode, GroundMode);
			InMovement->UnpackNetworkMovementMode(SavedMove->EndPackedMovementMode, EndMode, CustomMode, GroundMode);
			bMovementOwnsPose = StartMode != MOVE_None && EndMode != MOVE_None && !SavedMove->StartAttachParent.IsValid() && !SavedMove->EndAttachParent.IsValid();
		}

		if (bMovementOwnsPose)
		{
			FCorrection Correction;
			Correction.AckedMoveKey = ToMoveKey(AckedMove->TimeStamp, AckedMove->bOldTimeStampBeforeReset);

			// With nothing predicted again, the current pose is the corrected end of the acknowledged move.
			if (ClientData->SavedMoves.IsEmpty())
			{
				Correction.Moves.Add({ Correction.AckedMoveKey, UpdatedComponent->GetComponentLocation(), UpdatedComponent->GetComponentQuat() });
			}
			for (const FSavedMovePtr& SavedMove : ClientData->SavedMoves)
			{
				Correction.Moves.Add({ ToMoveKey(SavedMove->TimeStamp, SavedMove->bOldTimeStampBeforeReset), SavedMove->SavedLocation, SavedMove->SavedRotation.Quaternion() });
			}

			OnCorrectionApplied.ExecuteIfBound(Correction);
		}
		else
		{
			UE_LOGF(LogCadenceExternalPose, Verbose, "%ls applied a correction, but doesn't own its pawn's pose. The cached poses stay as they were.", *GetNameSafe(InMovement.Get()));
		}
	}
}
