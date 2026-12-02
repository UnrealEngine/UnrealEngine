// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationValidationSpecBase.h"
#include "Containers/UnrealString.h"
#include "CookedAnimationTestFixtures.h"
#include "Internationalization/Text.h"
#include "Templates/UniquePtr.h"

#include "CookedAnimationSequenceSpec.generated.h"

/**
 * Expected results of a cooked animation sequence loaded in an editor build: it has no data model and reports runtime key counts, survives duplication and raw-data pose extraction,
 * each It on a fresh cooked fixture.
 */
UCLASS()
class UAnimationValidationSpec_CookedAnimationSequence : public UAnimationValidationSpecBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;

protected:
	TUniquePtr<UE::AnimationValidation::Tests::CookedAnimation::FFixture> Fixture;
};
