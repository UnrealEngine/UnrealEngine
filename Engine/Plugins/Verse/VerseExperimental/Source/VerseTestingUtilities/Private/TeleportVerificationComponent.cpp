// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TeleportVerificationComponent.h"
#include "TransformEntityComponent.h"

#include "Engine/World.h"

#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

#include "EntityReplicationUtil.h"

#include "VerseTestingUtilitiesLog.h"

namespace TeleportVerification::Private
{
	static bool HasEnoughStableFrames(int32 StableFrames)
	{
		constexpr int32 RequiredStableFrames = 3;
		return StableFrames >= RequiredStableFrames;
	}
}

void UTeleportVerificationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION_NOTIFY(UTeleportVerificationComponent, ClientTeleportData, COND_None, REPNOTIFY_OnChanged);
}

UTeleportVerificationComponent::UTeleportVerificationComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

void UTeleportVerificationComponent::BeginPlay()
{
	Super::BeginPlay();

	if (IsNetMode(NM_DedicatedServer))
	{
		SetComponentTickEnabled(false);
	}
}

void UTeleportVerificationComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (!ServerTeleportData.IsEmpty())
	{
		for (FServerTeleportData& TeleportData : ServerTeleportData)
		{
			if (UWorld* World = GetWorld())
			{
				World->GetTimerManager().ClearTimer(TeleportData.TimeoutHandle);
			}

			TeleportData.VerseCallPtr->Return(verse::FExecutionContext::GetActiveContext(), false);
		}
		ServerTeleportData.Empty();
	}

	ClientTeleportData.Empty();
	ClientOnlyTeleportDataMap.Empty();
	DeferredRemoveIDSet.Empty();

	Super::EndPlay(EndPlayReason);
}

void UTeleportVerificationComponent::VerifyTeleport(
	TVerseCall<bool> Call,
	const FVector& ExpectedPosition,
	const FQuat& ExpectedRotation,
	float PositionTolerance,
	float RotationToleranceDegrees,
	bool bIgnoreUp,
	float VelocityTolerance,
	float InTimeout, float InServerTimeout)
{
	if (UWorld* World = GetWorld())
	{
		FServerTeleportData& TeleportData = ServerTeleportData.Emplace_GetRef(FServerTeleportData{
				.VerificationID = VerificationIDCounter,
				.VerseCallPtr = MakeShared< TStrongVerseCall<bool> >(Call),
			});

		ensureMsgf(InServerTimeout >= InTimeout, TEXT("Server Timeout(%.2f) should be greater than or equal to Client Timeout(%.2f)."), InServerTimeout, InTimeout);
		World->GetTimerManager().SetTimer(TeleportData.TimeoutHandle,
			[this, VerificationID = VerificationIDCounter]()
			{
				RemoveFromVerification(VerificationID, ETeleportVerifyResult::TimedOut);
			},
			InServerTimeout, false);

		ClientTeleportData.Emplace(FClientTeleportData {
				.VerificationID = VerificationIDCounter,
				.ExpectedPosition = ExpectedPosition,
				.ExpectedRotation = ExpectedRotation,
				.PositionTolerance = PositionTolerance,
				.RotationToleranceDegrees = RotationToleranceDegrees,
				.bIgnoreUp = bIgnoreUp,
				.VelocityTolerance = VelocityTolerance,
				.Timeout = InTimeout
			});

		VerificationIDCounter++;
		if (UE::Net::EntityReplicationUtil::IsServerWorld(World))
		{
			ValidateClientData();
		}
	}
}

void UTeleportVerificationComponent::RemoveFromVerification(uint64 VerificationID, ETeleportVerifyResult VerifyResult)
{
	if (UWorld* World = GetWorld())
	{
		int32 ClientDataIndex = ClientTeleportData.IndexOfByPredicate([VerificationID](const FClientTeleportData& TeleportData) {return TeleportData.VerificationID == VerificationID; });

		int32 ServerDataIndex = ServerTeleportData.IndexOfByPredicate([VerificationID](const FServerTeleportData& TeleportData) {return TeleportData.VerificationID == VerificationID; });

		if (ServerTeleportData.IsValidIndex(ServerDataIndex))
		{
			FServerTeleportData& TeleportData = ServerTeleportData[ServerDataIndex];
			if (TeleportData.TimeoutHandle.IsValid())
			{
				World->GetTimerManager().ClearTimer(TeleportData.TimeoutHandle);
			}

			// Return true only if the verification result was reported as Succeeded.
			TeleportData.VerseCallPtr->Return(verse::FExecutionContext::GetActiveContext(), VerifyResult == ETeleportVerifyResult::Success);
			ServerTeleportData.RemoveAt(ServerDataIndex);
		}

		if (ClientTeleportData.IsValidIndex(ClientDataIndex))
		{
			ClientTeleportData.RemoveAt(ClientDataIndex);
		}
	}
}

void UTeleportVerificationComponent::ServerReportTeleportVerification_Implementation(uint64 VerificationID, ETeleportVerifyResult VerifyResult)
{
	RemoveFromVerification(VerificationID, VerifyResult);
}

void UTeleportVerificationComponent::ValidateClientData()
{
	if (UWorld* World = GetWorld())
	{
		TSet<uint64> RemoveEntitiesID;
		TArray<uint64> ClientOnlyDataMapKeys;
		ClientOnlyTeleportDataMap.GetKeys(ClientOnlyDataMapKeys);
		for (const uint64& VerificationID : ClientOnlyDataMapKeys)
		{
			RemoveEntitiesID.Add(VerificationID);
		}

		for (const FClientTeleportData& TeleportData : ClientTeleportData)
		{
			if (!ClientOnlyTeleportDataMap.Contains(TeleportData.VerificationID))
			{
				FClientOnlyTeleportData ClientOnlyData;
				{
						ClientOnlyData.ExpectedPosition = TeleportData.ExpectedPosition;
						ClientOnlyData.ExpectedRotation = TeleportData.ExpectedRotation;
						ClientOnlyData.PositionTolerance = TeleportData.PositionTolerance;
						ClientOnlyData.RotationToleranceDegrees = TeleportData.RotationToleranceDegrees;
						ClientOnlyData.bIgnoreUp = TeleportData.bIgnoreUp;
						ClientOnlyData.VelocityTolerance = TeleportData.VelocityTolerance;
						ClientOnlyData.Timeout = TeleportData.Timeout;
						ClientOnlyData.bPawnEverResolved = false;
						ClientOnlyData.Result = ETeleportVerifyResult::Unverified;
				}
				ClientOnlyTeleportDataMap.Emplace(TeleportData.VerificationID, MoveTemp(ClientOnlyData));
			}
			else
			{
				RemoveEntitiesID.Remove(TeleportData.VerificationID);
			}
		}

		if (!RemoveEntitiesID.IsEmpty())
		{
			DeferredRemoveIDSet.Append(RemoveEntitiesID);
		}
	}
}

void UTeleportVerificationComponent::OnRep_ClientTeleportData()
{
	ValidateClientData();
}

void UTeleportVerificationComponent::TickComponent(
	float DeltaTime,
	ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (UWorld* World = GetWorld())
	{
		const APlayerController* PlayerController = Cast<APlayerController>(GetOwner());
		const APawn* Pawn = PlayerController ? ToRawPtr(PlayerController->GetPawn()) : nullptr;

		for (TPair<uint64, FClientOnlyTeleportData>& TeleportDataPair : ClientOnlyTeleportDataMap)
		{
			FClientOnlyTeleportData& TeleportData = TeleportDataPair.Value;
			if (Pawn)
			{
				TeleportData.bPawnEverResolved = true;

				FVector PositionDelta = Pawn->GetActorLocation() - TeleportData.ExpectedPosition;
				if (TeleportData.bIgnoreUp)
				{
					PositionDelta.Z = 0.0;
				}
				const bool bPositionReached = PositionDelta.SizeSquared() <= FMath::Square(TeleportData.PositionTolerance);

				const double AngularDistanceRadians = Pawn->GetActorQuat().AngularDistance(TeleportData.ExpectedRotation);
				const bool bRotationReached = AngularDistanceRadians <= FMath::DegreesToRadians(TeleportData.RotationToleranceDegrees);

				const bool bPhysicsSettled = [VelocityTolerance = TeleportData.VelocityTolerance, &Pawn]() 
				{
					if (const ACharacter* Character = Cast<ACharacter>(Pawn))
					{
						if (const UCharacterMovementComponent* MovementComponent = Character->GetCharacterMovement())
						{
							return MovementComponent->IsMovingOnGround()
								&& MovementComponent->Velocity.IsNearlyZero(VelocityTolerance);
						}
					}

					return false;
				}();

				if (bPositionReached && bRotationReached && bPhysicsSettled)
				{
					TeleportData.StableFrames++;
					UE_LOGF(LogVerseTestingUtilities, Verbose, "Pawn [%p] : Stable Frames : %d", Pawn, TeleportData.StableFrames)
					if (TeleportVerification::Private::HasEnoughStableFrames(TeleportData.StableFrames))
					{
						TeleportData.Result = ETeleportVerifyResult::Success;
					}
				}
				else
				{
					TeleportData.StableFrames = 0;
				}
			}

			if (TeleportData.Result != ETeleportVerifyResult::Unverified)
			{
				continue;
			}

			TeleportData.Timeout -= DeltaTime;
			if (TeleportData.Timeout <= 0.0f)
			{
				TeleportData.Result = TeleportData.bPawnEverResolved
					? ETeleportVerifyResult::TimedOut
					: ETeleportVerifyResult::PawnNotResolved;
			}
		}

		for (TPair<uint64, FClientOnlyTeleportData>& TeleportDataPair : ClientOnlyTeleportDataMap)
		{
			FClientOnlyTeleportData& TeleportData = TeleportDataPair.Value;
			if (TeleportData.Result != ETeleportVerifyResult::Unverified)
			{
				DeferredRemoveIDSet.Add(TeleportDataPair.Key);
			}
		}

		if (!DeferredRemoveIDSet.IsEmpty())
		{
			for (uint64 RemoveID : DeferredRemoveIDSet)
			{
				if (FClientOnlyTeleportData* ClientOnlyData = ClientOnlyTeleportDataMap.Find(RemoveID))
				{
					ServerReportTeleportVerification(RemoveID, ClientOnlyData->Result);
				}
				ClientOnlyTeleportDataMap.Remove(RemoveID);
			}

			DeferredRemoveIDSet.Empty();
		}
	}
}
