// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Notify/UAFNotifyInjectedModifierDesc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFNotifyInjectedModifierDesc)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFNotifyInjectedModifierDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodePtr& Child) const
	{
		// A subclass must implement this function. Reaching this code is an error in the program.
		// The site refuses the null node and keeps its chain as it was.
		ensureMsgf(false, TEXT("FUAFNotifyInjectedModifierDesc CreateInstance Unimplemented!!"));
		return nullptr;
	}
}
