// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"

#include "Entity.h"
#include "Net/NetIDVariant.h"
#include "TimerManager.h"
#include "VerseVM/VVMCoroutine.h"

#include "TransformVerificationComponent.generated.h"

#define UE_API VERSETESTINGUTILITIES_API

class UWorld;

// This would be replicated on clients and would be iterated on the client and would be reported back
USTRUCT()
struct FClientEntityData
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 VerificationID = 0;

	UPROPERTY()
	FNetIDVariantWrapper EntityID;

	UPROPERTY()
	FTransform ExpectedTransform;

	UPROPERTY()
	bool bIsLocalTransform = false;

	UPROPERTY()
	float Timeout = 0.0f;

};

UENUM()
enum class ETransformVerifyResult : uint8
{
	Unverified,
	TimedOut,
	EntityNotResolved,
	Success
};

UCLASS(MinimalAPI)
class UTransformVerificationComponent : public UActorComponent
{
	GENERATED_BODY()
	
public:
	UE_API UTransformVerificationComponent();

	UE_API void VerifyTransform(
		TVerseCall<bool> Call,
		verse::entity* InEntity,
		const FTransform& InExpectedTransform,
		bool bIsLocalTransform,
		float InTimeout, float InServerTimeout);

	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	
	UFUNCTION(Server, Reliable)
	UE_API void ServerReportTransformVerification(uint64 VerificationID, ETransformVerifyResult VerifyResult);

	UE_API void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	
	UE_API void RemoveEntityFromVerification(uint64 VerificationID, ETransformVerifyResult VerifyResult);

	UFUNCTION()
	UE_API void OnRep_ClientEntityData();

	UE_API void ValidateClientData();

private:
	static verse::entity* GetEntityFromNetIDVariant(const UWorld* World, const UE::Net::FNetIDVariant& NetIDVariant);
	
protected:
	// This should only be used on server to handle the callbacks and resume the suspends.
	struct FServerEntityData
	{
		uint64 VerificationID = 0;

		UE::Net::FNetIDVariant EntityID;

		TSharedPtr< TStrongVerseCall<bool> > VerseCallPtr;

		FTimerHandle TimeoutHandle;
	};
	
	uint64 VerificationIDCounter = 1;
	
	TArray<FServerEntityData> ServerEntityData;
	
	UPROPERTY(Replicated, ReplicatedUsing=OnRep_ClientEntityData)
	TArray<FClientEntityData> ClientEntityData;

	// Stores the state of the verification and timeout counter on the client side.
	struct FClientOnlyEntityData
	{
		bool bEntityEverResolved = false;

		FNetIDVariantWrapper EntityID;
		FTransform ExpectedTransform;
		bool bIsLocalTransform = false;
		float Timeout = 0.0f;

		ETransformVerifyResult Result = ETransformVerifyResult::Unverified;
	};
	TMap<uint64, FClientOnlyEntityData> ClientOnlyEntityDataMap;
	TSet<uint64> DeferredRemoveIDSet;
};

#undef UE_API
