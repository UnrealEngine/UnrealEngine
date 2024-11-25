// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionValidator.h"
#include "PoseSearch/PoseSearchInteractionSubsystem.h"

namespace UE::PoseSearch
{
#if ENABLE_ANIM_DEBUG

FInteractionValidator::FInteractionValidator(UObject* AnimContext, EPhase Phase)
	: ValidatingAnimContext(AnimContext)
{
	check(AnimContext);
	UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext);
	if (!InteractionSubsystem)
	{
		return;
	}

	ValidatingIsland = InteractionSubsystem->FindIsland(AnimContext);
	if (!ValidatingIsland)
	{
		return;
	}

	const UAnimInstance* AnimInstance = Cast<UAnimInstance>(AnimContext);
	if (!AnimInstance)
	{
		// @todo: implement AnimNext support (AnimContext is not an UAnimInstance)
		unimplemented();
		return;
	}

	const AActor* Actor = AnimInstance->GetOwningActor();
	check(Actor);

	const AActor* MainActor = ValidatingIsland->GetMainActor();
	if (!MainActor)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FInteractionValidator invalid MainActor! How did he died? Did you rebuild the animation blue print while PIE was running?"));
		return;
	}

	if (Actor == MainActor)
	{
		const int32 PreviousCounter = ValidatingIsland->InteractionIslandThreadSafeCounter.Set(-1);
		if (PreviousCounter != 0)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("Non thread safe call! Why is there any other actor running while we schedule the MainActor? %d"), PreviousCounter);
		}
	}
	else
	{
		// not the main actor
		const int32 PreviousCounter = ValidatingIsland->InteractionIslandThreadSafeCounter.Add(1);
		if (PreviousCounter < 0)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("Non thread safe call! The MainActor is running! Nobody else in the same island should be running! %d"), PreviousCounter);
		}
	}
}

FInteractionValidator::~FInteractionValidator()
{
	if (!ValidatingIsland)
	{
		return;
	}

	UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(ValidatingAnimContext);
	if (!InteractionSubsystem)
	{
		return;
	}

	FInteractionIsland* Island = InteractionSubsystem->FindIsland(ValidatingAnimContext);
	if (Island != ValidatingIsland)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FInteractionValidator why did the InteractionIsland changed?"));
		return;
	}

	const UAnimInstance* AnimInstance = Cast<UAnimInstance>(ValidatingAnimContext);
	if (!AnimInstance)
	{
		// @todo: implement AnimNext support (AnimContext is not an UAnimInstance)
		unimplemented();
		return;
	}

	const AActor* Actor = AnimInstance->GetOwningActor();
	check(Actor);

	const AActor* MainActor = Island->GetMainActor();
	if (!MainActor)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FInteractionValidator invalid MainActor! How did he died? Did you rebuild the animation blue print while PIE was running?"));
		return;
	}
	
	if (Actor == MainActor)
	{
		const int32 PreviousCounter = Island->InteractionIslandThreadSafeCounter.Set(0);
		if (PreviousCounter >= 0)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("Non thread safe call! Why was there some other actor running while we ended the scheduling the MainActor? %d"), PreviousCounter);
		}
	}
	else
	{
		// not the main actor
		const int32 PreviousCounter = Island->InteractionIslandThreadSafeCounter.Add(-1);
		if (PreviousCounter <= 0)
		{
			UE_LOG(LogPoseSearch, Error, TEXT("Non thread safe call! The MainActor is running! Nobody else in the same island should be running! %d"), PreviousCounter);
		}
	}
}

#endif // ENABLE_ANIM_DEBUG

} // namespace UE::PoseSearch