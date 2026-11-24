// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationRuleTests.h"

#include "BlendSpaceRuleTests.generated.h"

/** The blend space family definition of the generic tests (AnimationValidationRuleTests.h) */
UCLASS()
class UAnimationValidationTest_BlendSpaceValidAsset : public UAnimationValidationTest_ValidAsset
{
	GENERATED_BODY()

protected:
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const override;
};

UCLASS()
class UAnimationValidationTest_BlendSpaceRules : public UAnimationValidationTest_Rules
{
	GENERATED_BODY()

protected:
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const override;
};

UCLASS()
class UAnimationValidationTest_BlendSpaceRuleCoverage : public UAnimationValidationTest_RuleCoverage
{
	GENERATED_BODY()

protected:
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const override;
};

UCLASS()
class UAnimationValidationTest_BlendSpaceCatalogueDrift : public UAnimationValidationTest_CatalogueDrift
{
	GENERATED_BODY()

protected:
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const override;
};

UCLASS()
class UAnimationValidationTest_BlendSpaceSchemaDrift : public UAnimationValidationTest_SchemaDrift
{
	GENERATED_BODY()

protected:
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const override;
};
