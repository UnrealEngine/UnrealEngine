// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/AnimationPreview/CharacterAnimationPreviewDrivingActor.h"

#include "CharacterEditToolsLog.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Tools/AnimationPreview/CharacterAnimationPreviewAnimInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterAnimationPreviewDrivingActor)

ACharacterAnimationPreviewDrivingActor::ACharacterAnimationPreviewDrivingActor()
{
	SetActorEnableCollision(false);
	USkeletalMeshComponent* SourceComponent = GetSkeletalMeshComponent();
	SourceComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SourceComponent->SetVisibility(false);
	SourceComponent->SetHiddenInGame(true);
	SourceComponent->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

bool ACharacterAnimationPreviewDrivingActor::Initialize(TNotNull<USkeletalMesh*> InDrivingMesh, TSubclassOf<UCharacterAnimationPreviewAnimInstance> InAnimInstanceClass)
{
	if (!InAnimInstanceClass || InAnimInstanceClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Animation preview requires a concrete CharacterAnimationPreviewAnimInstance class.");
		return false;
	}

	USkeletalMeshComponent* SourceComponent = GetSkeletalMeshComponent();
	SourceComponent->SetSkeletalMesh(InDrivingMesh);
	SourceComponent->SetAnimInstanceClass(InAnimInstanceClass);
#if WITH_EDITOR
	SourceComponent->SetUpdateAnimationInEditor(true);
#endif
	if (!GetPreviewAnimInstance())
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Animation preview mesh '%ls' did not create a typed animation instance from '%ls'. Check the mesh skeleton and Animation Blueprint compatibility.",
			*InDrivingMesh->GetPathName(), *InAnimInstanceClass->GetPathName());
		return false;
	}
	return true;
}

UCharacterAnimationPreviewAnimInstance* ACharacterAnimationPreviewDrivingActor::GetPreviewAnimInstance() const
{
	return Cast<UCharacterAnimationPreviewAnimInstance>(GetSkeletalMeshComponent()->GetAnimInstance());
}
