// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationSpecBase.h"
#include "AnimBlueprintTestFixtures.h"
#include "BlendSpaceTestFixtures.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/UniquePtr.h"

#include "BlendSpaceIntegrationSpec.generated.h"

/** Blend spaces in combination with their users: every Describe pairs a blend space with an asset or graph that depends on it and checks that both stay in step. */
UCLASS()
class UAnimationValidationSpec_BlendSpaceIntegration : public UAnimationValidationSpecBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;

private:
	TUniquePtr<UE::AnimationValidation::Tests::AnimBlueprint::FFixture> Fixture;
	UE::AnimationValidation::Tests::FBlendSpaceHandle Source;
};
