// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParitySystemAdapter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AnimParityAnimBPAdapter.generated.h"

class UAnimInstance;

/**
 * Runs an anim instance class. Notifies are suppressed on the shadow mesh, but its event graph still runs against the
 * pawn, so an anim class that writes gameplay state writes it twice.
 */
UCLASS(MinimalAPI, Experimental, meta = (DisplayName = "Animation Blueprint"))
class UAnimParityAnimBPAdapter : public UAnimParitySystemAdapter
{
	GENERATED_BODY()

public:
	/** Required on the shadow mesh. On the owner mesh, unset measures the anim instance it already runs. */
	UPROPERTY(EditAnywhere, Category = "AnimParity")
	TSubclassOf<UAnimInstance> AnimClass;

	//~ Begin UAnimParitySystemAdapter interface
	ANIMPARITY_API virtual bool Setup(const FAnimParitySetupContext& InContext) override;
	ANIMPARITY_API virtual void Teardown() override;
	ANIMPARITY_API virtual const UObject* GetInstance() const override;
	//~ End UAnimParitySystemAdapter interface

private:
	TWeakObjectPtr<USkeletalMeshComponent> Mesh;

	// Owner mesh state that Teardown puts back.
	UPROPERTY(Transient)
	TSubclassOf<UAnimInstance> PreviousAnimClass;
	TEnumAsByte<EAnimationMode::Type> PreviousAnimationMode = EAnimationMode::AnimationBlueprint;
	bool bPreviousEnableAnimation = false;
	bool bChangedOwnerMesh = false;
};
