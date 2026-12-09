// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/SkeletalMeshActor.h"
#include "Misc/NotNull.h"
#include "Templates/SubclassOf.h"

#include "CharacterAnimationPreviewDrivingActor.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterAnimationPreviewAnimInstance;
class USkeletalMesh;

/** Evaluates a source pose independently of the visible preview character. */
UCLASS(Transient, NotPlaceable, MinimalAPI)
class ACharacterAnimationPreviewDrivingActor : public ASkeletalMeshActor
{
	GENERATED_BODY()

public:
	UE_API ACharacterAnimationPreviewDrivingActor();

	/** Requires a registered component in a preview world. Failure must not be bound to a target. */
	UE_API bool Initialize(TNotNull<USkeletalMesh*> InDrivingMesh, TSubclassOf<UCharacterAnimationPreviewAnimInstance> InAnimInstanceClass);
	UE_API UCharacterAnimationPreviewAnimInstance* GetPreviewAnimInstance() const;
};

#undef UE_API
