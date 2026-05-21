// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimNodeDesc)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFAnimNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		ensureMsgf(false, TEXT("FUAFAnimNodeDesc::CreateInstance Unimplemented!!"));
		return nullptr;
	}
}
