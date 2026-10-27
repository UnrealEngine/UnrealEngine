// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadencePawnTrackingProvider.h"

#include "CadenceLog.h"
#include "Cadence/CadenceActorStateSource.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarCadenceAutoTrackPawns(
		TEXT("cadence.StateCache.AutoTrackPawns"),
		1,
		TEXT("When non-zero, every player's pawn that Cadence predicts (a tick enrolled with RegisterPredictedTick), that\n")
		TEXT("replicates movement and whose root neither simulates physics nor is attached, is tracked by the state cache\n")
		TEXT("automatically on server and clients. Characters (UCharacterMovementComponent) are never tracked. 0 = only\n")
		TEXT("explicit RegisterSource / RegisterActorSource registrations are tracked."),
		ECVF_Default);

	bool HasPredictedTick(const APawn& Pawn, const UCadenceSubsystem& Cadence)
	{
		if (Cadence.IsPredictedTickRegistered(&Pawn.PrimaryActorTick))
		{
			return true;
		}
		for (const UActorComponent* Component : Pawn.GetComponents())
		{
			if (Component != nullptr && Cadence.IsPredictedTickRegistered(&Component->PrimaryComponentTick))
			{
				return true;
			}
		}
		return false;
	}
}

void FCadencePawnTrackingProvider::GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates)
{
	const UCadenceSubsystem* Cadence = World.GetSubsystem<UCadenceSubsystem>();
	const AGameStateBase* GameState = World.GetGameState();
	if (CVarCadenceAutoTrackPawns.GetValueOnGameThread() == 0 || Cadence == nullptr || GameState == nullptr)
	{
		return;
	}

	for (const APlayerState* PlayerState : GameState->PlayerArray)
	{
		/** An unassigned id means the player is not registered yet; bots have no input to replay. */
		if (PlayerState == nullptr || PlayerState->IsABot() || !UE::Cadence::IsAssignedPlayerId(PlayerState->GetPlayerId()))
		{
			continue;
		}

		APawn* Pawn = PlayerState->GetPawn();
		if (!IsValid(Pawn) || Pawn->GetWorld() != &World || !IsCandidate(*Pawn, *Cadence))
		{
			continue;
		}

		FCadenceTrackedCandidate& Candidate = OutCandidates.AddDefaulted_GetRef();
		Candidate.CorrelationObject = Pawn;
		Candidate.MakeSource = [Pawn]() -> TSharedRef<ICadenceStateSource> { return MakeShared<FCadenceActorStateSource>(Pawn); };
	}
}

bool FCadencePawnTrackingProvider::IsCandidate(const APawn& Pawn, const UCadenceSubsystem& Cadence)
{
	const USceneComponent* Root = Pawn.GetRootComponent();
	if (Root == nullptr || Root->GetAttachParent() != nullptr || !Pawn.IsReplicatingMovement())
	{
		return false;
	}

	/** ShouldInstanceSimulatingPhysics, not IsSimulatingPhysics: the latter also needs a created body, so it would flip during registration. */
	const UPrimitiveComponent* RootPrimitive = Cast<UPrimitiveComponent>(Root);
	if (RootPrimitive != nullptr && RootPrimitive->BodyInstance.ShouldInstanceSimulatingPhysics())
	{
		return false;
	}

	/** Without a predicted tick nothing re-derives the pawn's movement on a replayed frame, so a rewind would only freeze it. */
	if (!HasPredictedTick(Pawn, Cadence))
	{
		return false;
	}

	if (Pawn.IsA<ACharacter>() || Pawn.FindComponentByClass<UCharacterMovementComponent>() != nullptr)
	{
		const TWeakObjectPtr<const APawn> WarnKey(&Pawn);
		if (!WarnedCharacterPawns.Contains(WarnKey))
		{
			WarnedCharacterPawns.Add(WarnKey);
			UE_CADENCE_LOG(Warning, "[statecache] '%ls' has a Cadence predicted tick but is a character (UCharacterMovementComponent): characters are out of Cadence's scope and are NOT tracked.",
				*GetNameSafe(&Pawn));
		}
		return false;
	}

	return true;
}
