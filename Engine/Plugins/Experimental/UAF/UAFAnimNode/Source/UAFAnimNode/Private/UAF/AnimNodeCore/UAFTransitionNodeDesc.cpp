// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFTransitionDesc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFTransitionDesc)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		ensureMsgf(false, TEXT("FUAFTransitionDesc CreateInstance Unimplemented!!"));
		return nullptr;
	}
}
