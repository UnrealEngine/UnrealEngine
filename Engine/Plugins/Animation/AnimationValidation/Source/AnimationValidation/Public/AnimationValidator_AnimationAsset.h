// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidatorBase.h"

#include "AnimationValidator_AnimationAsset.generated.h"

#define UE_API ANIMATIONVALIDATION_API

class UAnimationAsset;

/**
 * The AnimationAsset catalogue: state every animation asset class shares (rules UE::AnimationValidation::Rules::AnimationAsset_nnnn,
 * generated from Docs/Catalogue/AnimationAsset.catalogue.json). Abstract, as UAnimationAsset is: the validator of each covered
 * concrete class derives from it, keeps these groups and runs its own catalogue column.
 */
UCLASS(MinimalAPI, Abstract)
class UAnimationValidator_AnimationAsset : public UAnimationValidatorBase
{
	GENERATED_BODY()

public:
	static UE_API void ValidateSkeleton(const UAnimationAsset& Asset, UAnimationValidatorBase& Validator);
	static UE_API void ValidateParentAsset(const UAnimationAsset& Asset, UAnimationValidatorBase& Validator);
	static UE_API void ValidateMetaData(const UAnimationAsset& Asset, UAnimationValidatorBase& Validator);
	static UE_API void ValidateAssetUserData(const UAnimationAsset& Asset, UAnimationValidatorBase& Validator);
	static UE_API void ValidatePreviewAssets(const UAnimationAsset& Asset, UAnimationValidatorBase& Validator);

protected:
	UE_API virtual const UClass* GetValidatedClass() const override;
	UE_API virtual void ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext) override;
};

#undef UE_API
