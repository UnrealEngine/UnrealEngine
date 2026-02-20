// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFTransitionNodeData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFTransitionNodeData)

namespace UE::UAF
{
	TSharedPtr<FUAFAnimNode> FUAFTransitionNodeData::CreateInstance(FUAFAnimGraphUpdateContext& Context, TSharedPtr<FUAFAnimNode> Source, TSharedPtr<FUAFAnimNode> Target) const
	{
		ensureMsgf(false, TEXT("FUAFTransitionNodeData CreateInstance Unimplemented!!"));
		return nullptr;
	}
}
