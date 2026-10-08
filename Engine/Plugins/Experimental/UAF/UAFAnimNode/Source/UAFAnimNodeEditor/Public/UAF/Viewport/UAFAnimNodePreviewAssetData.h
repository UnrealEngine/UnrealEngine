// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode/UAFRunAnimNodeComponent.h"

#include "UAFAnimNodePreviewAssetData.generated.h"

// Runs a single anim node as the shipped host does, and additionally exposes the node asset's variables.
// Its own type because system recipes match by exact struct, so no shipped system picks this up.
USTRUCT(MinimalAPI)
struct FUAFSystemFactoryAsset_AnimNodePreview : public FUAFSystemFactoryAsset_AnimNode
{
	GENERATED_BODY()

	FUAFSystemFactoryAsset_AnimNodePreview() = default;
	explicit FUAFSystemFactoryAsset_AnimNodePreview(const UE::UAF::FUAFAnimNodeDescEx& InNode, FName InAttributeSet = NAME_None)
		: FUAFSystemFactoryAsset_AnimNode(InNode, InAttributeSet)
	{}
};
