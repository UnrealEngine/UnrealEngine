// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"

#include "Entity.h"
#include "Net/NetIDVariant.h"
#include "TimerManager.h"
#include "VerseCoroutine.h"
#include "Logging/LogMacros.h"

#include "TransformVerificationComponent.generated.h"

#define UE_API VERSETESTINGUTILITIES_API

DECLARE_LOG_CATEGORY_EXTERN(LogVerseTransformVerification, Log, All);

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

UCLASS()
class UE_API UTransformVerificationComponent : public UActorComponent
{
	GENERATED_BODY()
	
public:
	UTransformVerificationComponent();

	void VerifyTransform(
		TVerseCall<bool> Call,
		verse::entity* InEntity,
		const FTransform& InExpectedTransform,
		bool bIsLocalTransform,
		float InTimeout, float InServerTimeout);

	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	
	UFUNCTION(Server, Reliable)
	void ServerReportTransformVerification(uint64 VerificationID, ETransformVerifyResult VerifyResult);

	void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	
	void RemoveEntityFromVerification(uint64 VerificationID, ETransformVerifyResult VerifyResult);

	UFUNCTION()
	void OnRep_ClientEntityData();

	void ValidateClientData();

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
