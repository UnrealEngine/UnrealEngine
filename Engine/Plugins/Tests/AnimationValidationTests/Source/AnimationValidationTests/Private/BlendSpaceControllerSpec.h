// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BlendSpaceSpecBase.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

#include "BlendSpaceControllerSpec.generated.h"

/**
 * Expected results of UBlendSpaceController: one Describe per operation, the accepted behaviour first, then every refusal with the catalogue rule it logs, last the undo and redo of its effect, each It on a fresh two-sample fixture.
 * The last Describe compares what was described with the BlueprintCallable functions the controller declares, so its surface cannot grow untested.
 */
UCLASS()
class UAnimationValidationSpec_BlendSpaceController : public UAnimationValidationSpec_BlendSpaceBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void Define() override;
};
