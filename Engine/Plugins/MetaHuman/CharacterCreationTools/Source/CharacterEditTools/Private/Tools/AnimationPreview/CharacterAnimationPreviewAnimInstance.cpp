// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/AnimationPreview/CharacterAnimationPreviewAnimInstance.h"

#include "Animation/AnimSequenceBase.h"
#include "CharacterEditToolsLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterAnimationPreviewAnimInstance)

float UCharacterAnimationPreviewAnimInstance::GetAnimationLength() const
{
	if (IsValid(PrimaryAnimation))
	{
		return PrimaryAnimation->GetPlayLength();
	}

	return 0.0f;
}

float UCharacterAnimationPreviewAnimInstance::GetCurrentPlayTime() const
{
	return CurrentPlayTime;
}

void UCharacterAnimationPreviewAnimInstance::SetAnimation(UAnimSequenceBase* InPrimaryAnimation, UAnimSequenceBase* InSecondaryAnimation)
{
	PrimaryAnimation = InPrimaryAnimation;
	SecondaryAnimation = InSecondaryAnimation;
	NumberOfKeys = IsValid(PrimaryAnimation) ? PrimaryAnimation->GetNumberOfSampledKeys() : 0;
	bHasWarnedPlaybackStalled = false;
	StalledUpdateCount = 0;
}

void UCharacterAnimationPreviewAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();

	// Transport state is owned by the tool and survives reinitialization, which the retargeter triggers while binding.
	bHasLoggedFirstUpdate = false;
	bHasWarnedPlaybackStalled = false;
	LastObservedPlayTime = 0.0f;
	StalledUpdateCount = 0;

	UE_LOGF(LogCharacterEditTools, Log, "Animation preview instance '%ls' initialized on '%ls'.",
		*GetClass()->GetName(), *GetNameSafe(GetSkelMeshComponent()));
}

void UCharacterAnimationPreviewAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	// Absence of this line means the driving mesh is not ticking its animation in the preview world.
	if (!bHasLoggedFirstUpdate)
	{
		bHasLoggedFirstUpdate = true;
		UE_LOGF(LogCharacterEditTools, Log, "Animation preview instance '%ls' received its first animation update.", *GetClass()->GetName());
	}

	UE_LOGF(LogCharacterEditTools, VeryVerbose, "Animation preview update: playing %d, paused %d, scrubbing %d, rate %.2f, time %.3f, primary '%ls'.",
		static_cast<int32>(bIsAnimationPlaying), static_cast<int32>(bIsPaused), static_cast<int32>(bIsScrubbing), PlayRate, CurrentPlayTime, *GetNameSafe(PrimaryAnimation));

	CheckPlaybackAdvancing(DeltaSeconds);
}

void UCharacterAnimationPreviewAnimInstance::CheckPlaybackAdvancing(float InDeltaSeconds)
{
	// Native update runs before the Blueprint update, so an unchanged time here means the previous Blueprint update
	// did not advance it.
	constexpr int32 StalledUpdateThreshold = 30;

	// Time legitimately holds still at the end of the timeline in the playback direction, or when no time has passed.
	const bool bIsAtTimelineEnd = PlayRate > 0.0f
		? CurrentPlayTime >= GetAnimationLength() - UE_KINDA_SMALL_NUMBER
		: CurrentPlayTime <= UE_KINDA_SMALL_NUMBER;
	const bool bShouldAdvance = PrimaryAnimation && bIsAnimationPlaying && !bIsPaused && !bIsScrubbing && PlayRate != 0.0f
		&& InDeltaSeconds > 0.0f && !bIsAtTimelineEnd;
	if (!bShouldAdvance || CurrentPlayTime != LastObservedPlayTime)
	{
		StalledUpdateCount = 0;
		bHasWarnedPlaybackStalled = false;
	}
	else if (++StalledUpdateCount == StalledUpdateThreshold && !bHasWarnedPlaybackStalled)
	{
		bHasWarnedPlaybackStalled = true;
		UE_LOGF(LogCharacterEditTools, Warning,
			"Animation preview is playing '%ls' but CurrentPlayTime stayed at %.3f for %d updates. Animation Blueprint '%ls' must advance CurrentPlayTime by DeltaSeconds * PlayRate and sample PrimaryAnimation at it.",
			*GetNameSafe(PrimaryAnimation), CurrentPlayTime, StalledUpdateThreshold, *GetClass()->GetName());
	}

	LastObservedPlayTime = CurrentPlayTime;
}
