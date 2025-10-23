// Copyright Epic Games, Inc. All Rights Reserved.

#include "Injection/UAFMontageComponent.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/AnimNextSkeletalMeshComponentReferenceComponent.h"
#include "Component/AnimNextComponent.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Traits/NotifyDispatcher.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Engine/Level.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFMontageComponent)

void FUAFUpdateMontageTickFunction::ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	if (!WeakAnimInstance.IsValid() || !MontageComponent)
	{
		return;
	}

	USkeletalMeshComponent* SkelMeshComponent = WeakAnimInstance->GetSkelMeshComponent();
	if (!ensureMsgf(SkelMeshComponent != nullptr, TEXT("UAF Tick Montages: The SkelMeshComponent was unexpectedly null. Montages won't get ticked.")))
	{
		return;
	}

	// If the skelmesh component hasn't been ticked already (which can happen in CMC's PerformMovement if the animation has root motion) we make sure to tick it now to update montages 
	SkelMeshComponent->TickMontagesOnly(DeltaTime, true);

	FAnimNextModuleInstance* ModuleInstance = MontageComponent->GetModuleInstancePtr();
	if (ensureMsgf(ModuleInstance != nullptr, TEXT("UAF TickMontages: Module Instance was not valid during tick, cannot send notify trait events!")))
	{
		// Queue up montage notifies, these will be fired no matter the slot weight. 
		if (WeakAnimInstance->NotifyQueue.AnimNotifies.Num() > 0)
		{
			TSharedPtr<UE::UAF::FNotifyDispatchEvent> NotifyDispatchEvent = MakeTraitEvent<UE::UAF::FNotifyDispatchEvent>();
			NotifyDispatchEvent->Notifies = WeakAnimInstance->NotifyQueue.AnimNotifies;
			NotifyDispatchEvent->Weight = 1.0f;
			ModuleInstance->QueueOutputTraitEvent(NotifyDispatchEvent);
		}
	}
	
	// Cache montage animation notifies, these will be fired only if the animation has weight. 
	// Each slot will handle their notifies within the trait. 
	// If you have more than one slot with the same name, these notifies might fire multiple times and may require manual filtering.
	MontageComponent->ActiveSlotNotifies.Reset();
	MontageComponent->ActiveSlotNotifies = WeakAnimInstance->NotifyQueue.UnfilteredMontageAnimNotifies;

	MontageComponent->MontageEvalData.Reset();
	for (FAnimMontageInstance* MontageInstance : WeakAnimInstance->MontageInstances)
	{
		// although montage can advance with 0.f weight, it is fine to filter by weight here
		// because we don't want to evaluate them if 0 weight
		if (MontageInstance->Montage && MontageInstance->GetWeight() > ZERO_ANIMWEIGHT_THRESH)
		{
			MontageComponent->MontageEvalData.Add(
				FUAFMontageEvalData
				(
					MontageInstance->Montage,
					MontageInstance->GetPosition(),
					MontageInstance->GetPlayRate(),
					MontageInstance->GetBlendStartAlpha(),
					MontageInstance->GetBlend(),
					MontageInstance->GetActiveBlendProfile()
				));
		}
	}
}

FString FUAFUpdateMontageTickFunction::DiagnosticMessage()
{
	return GetFullNameSafe(Target.Get()) + TEXT("[UAFUpdateMontageTickFunction]");
}

FName FUAFUpdateMontageTickFunction::DiagnosticContext(bool bDetailed)
{
	if (bDetailed)
	{
		return FName(*FString::Printf(TEXT("UAFUpdateMontageTickFunction/%s"), *GetFullNameSafe(Target.Get())));
	}

	static const FName UAFUpdateMontageTickFunctionFName(TEXT("UAFUpdateMontageTickFunction"));
	return UAFUpdateMontageTickFunctionFName;
}

FUAFMontageComponent::~FUAFMontageComponent()
{
	// This component should only ever get destroyed from the game thread
	// If this changes in the future we will need to revisit how to safely remove the tick prerequisite
	check(IsInGameThread());

	if (FAnimNextModuleInstance* ModuleInstance = GetModuleInstancePtr())
	{
		if (UAnimNextComponent* UAFComponent = Cast<UAnimNextComponent>(ModuleInstance->GetObject()))
		{
			UAFComponent->RemovePrerequisite(UAFComponent, MontageTickFunction, TickDependecyEventName);
		}
	}
}

bool FUAFMontageComponent::GetActiveNotifiesForSlot(FName SlotName, TArray<FAnimNotifyEventReference>& OutNotifies) const
{
	const FAnimNotifyArray* FoundEntry = ActiveSlotNotifies.Find(SlotName);
	if (FoundEntry && FoundEntry->Notifies.Num() > 0)
	{
		OutNotifies = FoundEntry->Notifies;
		return true;
	}

	return false;
}

void FUAFMontageComponent::OnBindToInstance()
{
	FAnimNextModuleInstance* ModuleInstance = GetModuleInstancePtr();
	if (!ModuleInstance)
	{
		return;
	}

	const FAnimNextSkeletalMeshComponentReferenceComponent& ComponentReference = ModuleInstance->GetComponent<FAnimNextSkeletalMeshComponentReferenceComponent>();
	USkeletalMeshComponent* SkeletalMeshComponent = ComponentReference.GetComponent();

	if (!SkeletalMeshComponent || SkeletalMeshComponent->bEnableAnimation)
	{
		return;
	}

	UAnimNextComponent* UAFComponent = Cast<UAnimNextComponent>(ModuleInstance->GetObject());
	if (!UAFComponent)
	{
		return;
	}

	MontageTickFunction.bRunOnAnyThread = false;
	MontageTickFunction.bCanEverTick = true;
	MontageTickFunction.bStartWithTickEnabled = true;
	MontageTickFunction.MontageComponent = this;
	MontageTickFunction.Target = UAFComponent;

	FAnimNextModuleInstance::RunTaskOnGameThread(
		[WeakSkelMeshComponent = TWeakObjectPtr<USkeletalMeshComponent>(SkeletalMeshComponent), WeakUAFComponent = TWeakObjectPtr<UAnimNextComponent>(UAFComponent), this]()
		{

			UAnimNextComponent* UAFComponent = WeakUAFComponent.Get();
			if (!UAFComponent)
			{
				return;
			}

			AActor* UAFActor = UAFComponent->GetOwner();
			if (!UAFActor)
			{
				return;
			}

			USkeletalMeshComponent* SkelMeshComponent = WeakSkelMeshComponent.Get();
			if (!SkelMeshComponent)
			{
				return;
			}

			// Create a new anim instance if the skelmesh component doesn't have one already (which it should not if UAF is used) 
			UAnimInstance* UsedAnimInstance = SkelMeshComponent->GetAnimInstance();
			if (UsedAnimInstance == nullptr)
			{
				// Create a new AnimInstance that we can use to update our montages. 
				SkelMeshComponent->AnimClass = UAnimInstance::StaticClass();
				SkelMeshComponent->ClearAnimScriptInstance();
				SkelMeshComponent->AnimScriptInstance = NewObject<UAnimInstance>(SkelMeshComponent, UAnimInstance::StaticClass());

				UsedAnimInstance = SkelMeshComponent->GetAnimInstance();
			}

			// Do a lightweight init of the AnimInstance for montages only
			UsedAnimInstance->InitializeMontageOnly();

			// Setup and register tick function
			MontageTickFunction.WeakAnimInstance = UsedAnimInstance;

			if (UWorld* World = UAFComponent->GetWorld())
			{
				ULevel* Level = World->PersistentLevel;
				MontageTickFunction.RegisterTickFunction(Level);

				UAFComponent->AddPrerequisite(UAFComponent, MontageTickFunction, TickDependecyEventName);
			}
		});
}

