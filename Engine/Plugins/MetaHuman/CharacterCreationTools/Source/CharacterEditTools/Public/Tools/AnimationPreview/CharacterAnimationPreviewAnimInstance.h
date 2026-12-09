// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimInstance.h"
#include "UObject/ObjectPtr.h"

#include "CharacterAnimationPreviewAnimInstance.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UAnimSequenceBase;

/** Transport state for a preview Animation Blueprint, which evaluates the pose and advances playback time. */
UCLASS(Abstract, Blueprintable, MinimalAPI)
class UCharacterAnimationPreviewAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	TObjectPtr<UAnimSequenceBase> PrimaryAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	TObjectPtr<UAnimSequenceBase> SecondaryAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	bool bIsPaused = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	bool bIsScrubbing = false;

	/** The sign determines playback direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	float PlayRate = 1.0f;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	bool bIsAnimationPlaying = false;

	/** Playback position in seconds, shared with the Animation Blueprint. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	float CurrentPlayTime = 0.0f;

	/** Sampled key count of the primary animation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	int32 NumberOfKeys = 0;

	UE_API float GetAnimationLength() const;
	UE_API float GetCurrentPlayTime() const;

	/** Sets the animation assets; the primary animation defines the timeline. */
	UE_API void SetAnimation(UAnimSequenceBase* InPrimaryAnimation, UAnimSequenceBase* InSecondaryAnimation);

protected:
	UE_API virtual void NativeInitializeAnimation() override;
	UE_API virtual void NativeUpdateAnimation(float DeltaSeconds) override;

private:
	/** Warns once when playback is active but the Animation Blueprint is not advancing CurrentPlayTime. */
	void CheckPlaybackAdvancing(float InDeltaSeconds);

	bool bHasLoggedFirstUpdate = false;
	bool bHasWarnedPlaybackStalled = false;
	float LastObservedPlayTime = 0.0f;
	int32 StalledUpdateCount = 0;
};

#undef UE_API
