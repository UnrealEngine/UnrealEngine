// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoveLibrary/PlayMoverMontageCallbackProxy.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "MoverComponent.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionConsumerLayeredMove.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayMoverMontageCallbackProxy)

FAutoConsoleVariable CVarMoverUseConsumerForRootMotionMontages(
	TEXT("mover.anim.UseRootMotionMontageConsumer"),
	false,
	TEXT("If enabled, use a consumer-style layered move for root motion montages. If disabled, use the basic extractive style.  Only enable for non-player characters and when animation and movement will tick at the same rate. Corrections will occur otherwise."),
	ECVF_Cheat);

UPlayMoverMontageCallbackProxy::UPlayMoverMontageCallbackProxy(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UPlayMoverMontageCallbackProxy* UPlayMoverMontageCallbackProxy::CreateProxyObjectForPlayMoverMontage(
	class UMoverComponent* InMoverComponent,
	class UAnimMontage* MontageToPlay,
	float PlayRate,
	float StartingPosition,
	FName StartingSection,
	bool bShouldStopAllMontages)
{
	USkeletalMeshComponent* SkelMeshComp = nullptr; 
	
	if (InMoverComponent)
	{
		SkelMeshComp = Cast<USkeletalMeshComponent>(InMoverComponent->GetPrimaryVisualComponent());

		if (!SkelMeshComp)
		{
			SkelMeshComp = InMoverComponent->GetOwner()->GetComponentByClass<USkeletalMeshComponent>();
		}
	}

	UPlayMoverMontageCallbackProxy* Proxy = NewObject<UPlayMoverMontageCallbackProxy>();
	Proxy->SetFlags(RF_StrongRefOnFrame);
	Proxy->PlayMoverMontage(InMoverComponent, SkelMeshComp, MontageToPlay, PlayRate, StartingPosition, StartingSection, bShouldStopAllMontages);

	return Proxy;
}


bool UPlayMoverMontageCallbackProxy::PlayMoverMontage(
	UMoverComponent* InMoverComponent,
	USkeletalMeshComponent* InSkeletalMeshComponent,
	UAnimMontage* MontageToPlay,
	float PlayRate,
	float StartingPosition,
	FName StartingSection,
	bool bShouldStopAllMontages)
{
	bool bDidPlay = PlayMontage(InSkeletalMeshComponent, MontageToPlay, PlayRate, StartingPosition, StartingSection, bShouldStopAllMontages);

	if (bDidPlay && PlayRate != 0.f && MontageToPlay->HasRootMotion())
	{
		// Only one montage layered move can be active at a time, so cancel any others.  This will NOT cancel the skeletal mesh counterparts.
		InMoverComponent->CancelFeaturesWithTag(Mover_AnimRootMotion_Montage, /* bExactMatch? */false);

		if (UAnimInstance* AnimInstance = InSkeletalMeshComponent->GetAnimInstance())
		{
			if (FAnimMontageInstance* MontageInstance = AnimInstance->GetActiveInstanceForMontage(MontageToPlay))
			{
				// Listen for possible ways the montage could end
				OnCompleted.AddUniqueDynamic(this, &UPlayMoverMontageCallbackProxy::OnMoverMontageEnded);
				OnInterrupted.AddUniqueDynamic(this, &UPlayMoverMontageCallbackProxy::OnMoverMontageEnded);

				const float StartingMontagePosition = MontageInstance->GetPosition();	// position in seconds, disregarding PlayRate

				if (CVarMoverUseConsumerForRootMotionMontages->GetBool())
				{
					TSharedPtr<FLayeredMove_AnimRootMotionConsumer> ConsumerMove = MakeShared<FLayeredMove_AnimRootMotionConsumer>();
					ConsumerMove->MontageState.Montage = MontageToPlay;
					ConsumerMove->MontageState.PlayRate = PlayRate;
					ConsumerMove->MontageState.StartingMontagePosition = StartingMontagePosition;
					ConsumerMove->MontageState.CurrentPosition = StartingMontagePosition;

					InMoverComponent->QueueLayeredMove(ConsumerMove);

				}
				else
				{
					// Disable the actual animation-driven root motion, in favor of our own layered move
					MontageInstance->PushDisableRootMotion();

					// Queue a layered move to perform the same anim root motion over the same time span
					TSharedPtr<FLayeredMove_AnimRootMotion> AnimRootMotionMove = MakeShared<FLayeredMove_AnimRootMotion>();
					AnimRootMotionMove->MontageState.Montage = MontageToPlay;
					AnimRootMotionMove->MontageState.PlayRate = PlayRate;
					AnimRootMotionMove->MontageState.StartingMontagePosition = StartingMontagePosition;
					AnimRootMotionMove->MontageState.CurrentPosition = StartingMontagePosition;
				
					float RemainingUnscaledMontageSeconds(0.f);

					if (PlayRate > 0.f)
					{
						// playing forwards, so working towards the end of the montage
						RemainingUnscaledMontageSeconds = MontageToPlay->GetPlayLength() - StartingMontagePosition;
					}
					else
					{
						// playing backwards, so working towards the start of the montage
						RemainingUnscaledMontageSeconds = StartingMontagePosition;	
					}

					AnimRootMotionMove->DurationMs = (RemainingUnscaledMontageSeconds / FMath::Abs(PlayRate)) * 1000.f;

					InMoverComponent->QueueLayeredMove(AnimRootMotionMove);
				}
			}
		}
	}

	return bDidPlay;
}

void UPlayMoverMontageCallbackProxy::OnMoverMontageEnded(FName IgnoredNotifyName)
{
	// TODO: this is where we'd want to schedule the ending of the associated move, whether the montage instance was interrupted or ended

	UnbindMontageDelegates();
}

void UPlayMoverMontageCallbackProxy::UnbindMontageDelegates()
{
	OnCompleted.RemoveDynamic(this, &UPlayMoverMontageCallbackProxy::OnMoverMontageEnded);
	OnInterrupted.RemoveDynamic(this, &UPlayMoverMontageCallbackProxy::OnMoverMontageEnded);
}


void UPlayMoverMontageCallbackProxy::BeginDestroy()
{
	UnbindMontageDelegates();

	Super::BeginDestroy();
}
