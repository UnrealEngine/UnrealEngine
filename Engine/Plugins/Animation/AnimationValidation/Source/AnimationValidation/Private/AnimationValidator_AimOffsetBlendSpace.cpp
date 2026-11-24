// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimationValidator_AimOffsetBlendSpace.h"

#include "Animation/AimOffsetBlendSpace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidator_AimOffsetBlendSpace)

const UClass* UAnimationValidator_AimOffsetBlendSpace::GetValidatedClass() const
{
	return UAimOffsetBlendSpace::StaticClass();
}
