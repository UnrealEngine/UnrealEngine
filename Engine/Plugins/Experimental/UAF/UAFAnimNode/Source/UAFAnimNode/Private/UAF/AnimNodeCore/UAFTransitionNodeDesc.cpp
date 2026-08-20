// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFTransitionDesc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFTransitionDesc)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		// A subclass must implement this function. Reaching this code is an error in the program.
		ensureMsgf(false, TEXT("FUAFTransitionDesc CreateInstance Unimplemented!!"));

		// CreateInstance should never return a null pointer, instead we return the target node directly.
		// This is equivalent to a transition with a zero duration.
		return Target;
	}
}
