// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_UAFGetIsBlendingOut.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFGetIsBlendingOut)

FRigUnit_UAFGetIsBlendingOut_Execute()
{
	using namespace UE::UAF;

	bIsBlendingOut = false;
	bValid = false;

	// The update context lives on this thread only while a graph traversal runs.
	const FUAFAnimGraphUpdateContext* Context = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
	if (Context == nullptr)
	{
		return;
	}

	bIsBlendingOut = Context->IsBlendingOut();
	bValid = true;
}
