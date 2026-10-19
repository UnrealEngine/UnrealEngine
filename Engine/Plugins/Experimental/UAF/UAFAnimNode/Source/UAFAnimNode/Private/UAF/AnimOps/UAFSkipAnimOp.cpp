// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFSkipAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSkipAnimOp)

namespace UE::UAF
{
	FUAFSkipAnimOp::FUAFSkipAnimOp()
		: FUAFAnimOp(0, 0)
	{
		InitializeAs<FUAFSkipAnimOp>();

		// The evaluation loops read the bit rather than call a virtual function on every AnimOp
		bIsSkipAnimOp = true;
	}
}
