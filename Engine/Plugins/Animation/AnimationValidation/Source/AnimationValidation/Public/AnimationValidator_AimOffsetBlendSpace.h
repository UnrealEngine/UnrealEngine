// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidator_BlendSpace.h"

#include "AnimationValidator_AimOffsetBlendSpace.generated.h"

#define UE_API ANIMATIONVALIDATION_API

/** The BlendSpace validator for UAimOffsetBlendSpace assets */
UCLASS(MinimalAPI)
class UAnimationValidator_AimOffsetBlendSpace : public UAnimationValidator_BlendSpace
{
	GENERATED_BODY()

protected:
	UE_API virtual const UClass* GetValidatedClass() const override;
};

#undef UE_API
