// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlendSpaceSpecBase.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

#include "BlendSpaceRuntimeSpec.generated.h"

/**
 * Expected results of evaluating blend spaces at runtime: sequences with known bone data, sampled into a blend space, and the pose the blend space blends at a blend input.
 */
UCLASS()
class UAnimationValidationSpec_BlendSpaceRuntime : public UAnimationValidationSpec_BlendSpaceFixtureBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;
};
