// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/UAFLayerNodeDesc.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"

namespace UE::UAF::Layering
{
	FUAFAnimNodePtr FUAFLayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		ensureMsgf(false, TEXT("Layer Node CreateInstance Unimplemented!!"));
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}
}
