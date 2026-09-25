// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// CoreUObject
#include "UObject/SoftObjectPtr.h"

// Engine
#include "Engine/DataAsset.h"

#include "CharacterAnimationPreviewConfig.generated.h"

class UIKRetargeter;
class USkeletalMesh;

/** Assets used to evaluate preview animations and retarget the driving pose onto a character. */
UCLASS(BlueprintType, MinimalAPI)
class UCharacterAnimationPreviewConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Source mesh on which the invisible driving actor evaluates animations. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	TSoftObjectPtr<USkeletalMesh> DrivingSkeletalMesh;

	/** Retargeter used by the target to transfer the driving pose to the visible character. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation Preview")
	TSoftObjectPtr<UIKRetargeter> IKRetargeter;
};
