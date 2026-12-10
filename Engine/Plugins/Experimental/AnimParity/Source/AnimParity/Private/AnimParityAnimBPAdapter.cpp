// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityAnimBPAdapter.h"

#include "AnimParityLog.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimParityAnimBPAdapter)

bool UAnimParityAnimBPAdapter::Setup(const FAnimParitySetupContext& InContext)
{
	USkeletalMeshComponent* const TargetMesh = InContext.Mesh;
	if (TargetMesh == nullptr)
	{
		return false;
	}

	Mesh = TargetMesh;

	if (InContext.Role == EAnimParityMeshRole::Shadow)
	{
		if (!AnimClass)
		{
			UE_LOGF(LogAnimParity, Warning, "%ls needs an AnimClass to run on a shadow mesh.", *GetPathName());
			return false;
		}

		TargetMesh->bSuppressNotifyEventDispatch = true;
		TargetMesh->SetAnimInstanceClass(AnimClass);
		return true;
	}

	if (AnimClass && (TargetMesh->GetAnimClass() != AnimClass || !TargetMesh->bEnableAnimation))
	{
		PreviousAnimClass = TargetMesh->GetAnimClass();
		PreviousAnimationMode = TargetMesh->GetAnimationMode();
		bPreviousEnableAnimation = TargetMesh->bEnableAnimation;

		// A registered mesh turns animation on at the end of the frame, so the anim instance starts on the next one.
		TargetMesh->SetAnimInstanceClass(AnimClass);
		if (TargetMesh->GetAnimClass() != AnimClass)
		{
			UE_LOGF(LogAnimParity, Warning, "%ls refused the anim class change while it was evaluating.", *TargetMesh->GetPathName());
			return false;
		}
		bChangedOwnerMesh = true;

		if (!TargetMesh->bEnableAnimation)
		{
			TargetMesh->SetEnableAnimation(true);
		}
		return true;
	}

	if (TargetMesh->GetAnimInstance() == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "%ls has no anim instance to compare.", *TargetMesh->GetPathName());
		return false;
	}

	return true;
}

void UAnimParityAnimBPAdapter::Teardown()
{
	if (bChangedOwnerMesh)
	{
		if (USkeletalMeshComponent* const OwnerMesh = Mesh.Get())
		{
			OwnerMesh->SetAnimInstanceClass(PreviousAnimClass);
			if (PreviousAnimationMode != EAnimationMode::AnimationBlueprint && OwnerMesh->bEnableAnimation)
			{
				OwnerMesh->SetAnimationMode(PreviousAnimationMode);
			}
			OwnerMesh->SetEnableAnimation(bPreviousEnableAnimation);
		}
		bChangedOwnerMesh = false;
	}

	Mesh.Reset();
}

const UObject* UAnimParityAnimBPAdapter::GetInstance() const
{
	const USkeletalMeshComponent* const TargetMesh = Mesh.Get();
	return TargetMesh ? TargetMesh->GetAnimInstance() : nullptr;
}
