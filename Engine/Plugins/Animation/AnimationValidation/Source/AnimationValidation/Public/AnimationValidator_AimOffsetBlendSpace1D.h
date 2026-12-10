// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidator_BlendSpace1D.h"

#include "AnimationValidator_AimOffsetBlendSpace1D.generated.h"

#define UE_API ANIMATIONVALIDATION_API

/** The BlendSpace1D validator for UAimOffsetBlendSpace1D assets */
UCLASS(MinimalAPI)
class UAnimationValidator_AimOffsetBlendSpace1D : public UAnimationValidator_BlendSpace1D
{
	GENERATED_BODY()

protected:
	UE_API virtual const UClass* GetValidatedClass() const override;
};

#undef UE_API
