// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimGraphNode_Base.h"
#include "AnimNode_InverseMuscleActivation.h"
#include "UObject/ObjectMacros.h"

#include "AnimGraphNode_InverseMuscleActivation.generated.h"

/** Anim graph node writing the inverse muscle activations that hold the current pose as animation curves. */
UCLASS()
class UAnimGraphNode_InverseMuscleActivation : public UAnimGraphNode_Base
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Settings)
	FAnimNode_InverseMuscleActivation Node;

public:
	//~ Begin UEdGraphNode interface
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FText GetTooltipText() const override;
	//~ End UEdGraphNode interface

	//~ Begin UAnimGraphNode_Base interface
	virtual FText GetMenuCategory() const override;
	virtual void ValidateAnimNodeDuringCompilation(USkeleton* ForSkeleton, FCompilerResultsLog& MessageLog) override;
	//~ End UAnimGraphNode_Base interface
};
