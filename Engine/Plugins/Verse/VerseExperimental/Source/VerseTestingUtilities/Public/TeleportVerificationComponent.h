// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"

#include "Entity.h"
#include "TimerManager.h"
#include "VerseVM/VVMCoroutine.h"

#include "TeleportVerificationComponent.generated.h"

#define UE_API VERSETESTINGUTILITIES_API

class UWorld;

// This would be replicated on clients and would be iterated on the client and would be reported back
USTRUCT()
struct FClientTeleportData
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 VerificationID = 0;

	UPROPERTY()
	FVector ExpectedPosition = FVector::ZeroVector;

	UPROPERTY()
	FQuat ExpectedRotation = FQuat::Identity;

	UPROPERTY()
	float PositionTolerance = 0.0f;

	UPROPERTY()
	float RotationToleranceDegrees = 0.0f;

	UPROPERTY()
	bool bIgnoreUp = false;

	UPROPERTY()
	float VelocityTolerance = 0.0f;

	UPROPERTY()
	float Timeout = 0.0f;
};

UENUM()
enum class ETeleportVerifyResult : uint8
{
	Unverified,
	TimedOut,
	PawnNotResolved,
	Success
};

UCLASS(MinimalAPI)
class UTeleportVerificationComponent : public UActorComponent
{
	GENERATED_BODY()
	
public:
	UE_API UTeleportVerificationComponent();

	UE_API void VerifyTeleport(
		TVerseCall<bool> Call,
		const FVector& ExpectedPosition,
		const FQuat& ExpectedRotation,
		float PositionTolerance,
		float RotationToleranceDegrees,
		bool bIgnoreUp,
		float VelocityTolerance,
		float Timeout, float ServerTimeout);

	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	
	UFUNCTION(Server, Reliable)
	UE_API void ServerReportTeleportVerification(uint64 VerificationID, ETeleportVerifyResult VerifyResult);

	UE_API void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	
	UE_API void RemoveFromVerification(uint64 VerificationID, ETeleportVerifyResult VerifyResult);

	UFUNCTION()
	UE_API void OnRep_ClientTeleportData();

	UE_API void ValidateClientData();
	
protected:
	// This should only be used on server to handle the callbacks and resume the suspends.
	struct FServerTeleportData
	{
		uint64 VerificationID = 0;

		TSharedPtr< TStrongVerseCall<bool> > VerseCallPtr;

		FTimerHandle TimeoutHandle;
	};
	
	uint64 VerificationIDCounter = 1;
	
	TArray<FServerTeleportData> ServerTeleportData;
	
	UPROPERTY(Replicated, ReplicatedUsing=OnRep_ClientTeleportData)
	TArray<FClientTeleportData> ClientTeleportData;

	// Stores the state of the verification and timeout counter on the client side.
	struct FClientOnlyTeleportData : public FClientTeleportData
	{
		bool bPawnEverResolved = false;
		
		int32 StableFrames = 0;

		ETeleportVerifyResult Result = ETeleportVerifyResult::Unverified;
	};

	TMap<uint64, FClientOnlyTeleportData> ClientOnlyTeleportDataMap;
	TSet<uint64> DeferredRemoveIDSet;
};

#undef UE_API
