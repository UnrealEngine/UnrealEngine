// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidator_AimOffsetBlendSpace1D.h"

#include "Animation/AimOffsetBlendSpace1D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidator_AimOffsetBlendSpace1D)

const UClass* UAnimationValidator_AimOffsetBlendSpace1D::GetValidatedClass() const
{
	return UAimOffsetBlendSpace1D::StaticClass();
}
