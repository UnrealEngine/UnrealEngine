// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidator_AnimationAsset.h"

#include "AnimationValidator_BlendSpace.generated.h"

#define UE_API ANIMATIONVALIDATION_API

class UBlendSpace;

/** Validates UBlendSpace assets against the AnimationAsset and BlendSpace catalogues; the validators of its subclasses derive from it and the rule groups below are plain checks. */
UCLASS(MinimalAPI)
class UAnimationValidator_BlendSpace : public UAnimationValidator_AnimationAsset
{
	GENERATED_BODY()

public:
	// Project validators can call each rule group; only called groups emit reports.
	static UE_API void ValidateSamples(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);
	static UE_API void ValidateAxes(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);
	static UE_API void ValidateLayout(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);
	static UE_API void ValidateSmoothing(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);
	static UE_API void ValidateMirroring(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);
	static UE_API void ValidateSync(const UBlendSpace& BlendSpace, UAnimationValidatorBase& Validator);

protected:
	UE_API virtual const UClass* GetValidatedClass() const override;
	UE_API virtual void ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext) override;
};

#undef UE_API
