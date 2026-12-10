// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidator_AimOffsetBlendSpace.h"

#include "Animation/AimOffsetBlendSpace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidator_AimOffsetBlendSpace)

const UClass* UAnimationValidator_AimOffsetBlendSpace::GetValidatedClass() const
{
	return UAimOffsetBlendSpace::StaticClass();
}
