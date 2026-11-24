// Copyright Epic Games, Inc. All Rights Reserved.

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
