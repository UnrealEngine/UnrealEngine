// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnimGraphNode_Base.h"
#include "AnimNode_RL5.h"
#include "EdGraph/EdGraphNode.h"

#include "AnimGraphNode_RL5.generated.h"

class FCompilerResultsLog;
class USkeleton;

// Places FAnimNode_RL5 in an anim graph: the rig of the mesh's DNA3 asset is driven by the pose and the curves before it.
UCLASS(MinimalAPI, meta = (Keywords = "RigLogic 5 Rig Logic DNA3"))
class UAnimGraphNode_RL5 : public UAnimGraphNode_Base
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = Settings)
	FAnimNode_RL5 Node;

	virtual FText GetTooltipText() const override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FString GetNodeCategory() const override;
	// One warning where the mesh the blueprint previews on - its own preview mesh, else its skeleton's - carries no DNA3
	// asset: the node passes the pose through on it. No mesh known, no warning.
	virtual void ValidateAnimNodeDuringCompilation(USkeleton* ForSkeleton, FCompilerResultsLog& MessageLog) override;
};
