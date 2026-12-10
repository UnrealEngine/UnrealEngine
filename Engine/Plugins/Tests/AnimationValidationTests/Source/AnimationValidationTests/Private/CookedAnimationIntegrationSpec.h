// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationSpecBase.h"
#include "Containers/UnrealString.h"
#include "CookedAnimationTestFixtures.h"
#include "Internationalization/Text.h"
#include "Templates/UniquePtr.h"

#include "CookedAnimationIntegrationSpec.generated.h"

/**
 * A cooked animation sequence in combination with editable assets that depend on it: every Describe pairs the cooked sequence with an editable asset or skeleton edit
 * and checks that the editable side carries on while the cooked side stays cooked, each It on a fresh cooked fixture.
 */
UCLASS()
class UAnimationValidationSpec_CookedAnimationIntegration : public UAnimationValidationSpecBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;

protected:
	TUniquePtr<UE::AnimationValidation::Tests::CookedAnimation::FFixture> Fixture;
};
