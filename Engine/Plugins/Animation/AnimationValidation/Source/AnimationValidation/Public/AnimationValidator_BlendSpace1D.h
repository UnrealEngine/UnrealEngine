// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidator_BlendSpace.h"

#include "AnimationValidator_BlendSpace1D.generated.h"

#define UE_API ANIMATIONVALIDATION_API

class UBlendSpace1D;

/** The BlendSpace validator for UBlendSpace1D assets */
UCLASS(MinimalAPI)
class UAnimationValidator_BlendSpace1D : public UAnimationValidator_BlendSpace
{
	GENERATED_BODY()

public:
	// Inherited settings can retain values that this asset type never reads.
	static UE_API void ValidateSettingsFor1D(const UBlendSpace1D& BlendSpace, UAnimationValidatorBase& Validator);

protected:
	UE_API virtual const UClass* GetValidatedClass() const override;
	UE_API virtual void ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext) override;
};

#undef UE_API
