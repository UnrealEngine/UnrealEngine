// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlendSpaceSpecBase.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

#include "BlendSpaceSpec.generated.h"

/**
 * Expected results of UBlendSpace's own scripting surface: the controller accessor, the readers, the two compatibility and validity questions, and the scripting library's Setup hoisted onto the blend space for Python.
 * A plain Describe covers the engine behaviour behind them: the rebuild and the validation pass a notification runs.
 * The last Describe compares what was described with the BlueprintCallable functions the blend space and the scripting library declare.
 */
UCLASS()
class UAnimationValidationSpec_BlendSpace : public UAnimationValidationSpec_BlendSpaceFixtureBase
{
	GENERATED_BODY()

public:
	UAnimationValidationSpec_BlendSpace();

	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;
};
