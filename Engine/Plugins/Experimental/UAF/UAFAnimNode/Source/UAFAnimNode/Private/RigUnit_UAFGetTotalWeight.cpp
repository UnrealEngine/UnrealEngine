// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_UAFGetTotalWeight.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFGetTotalWeight)

FRigUnit_UAFGetTotalWeight_Execute()
{
	using namespace UE::UAF;

	TotalWeight = 0.0f;
	bValid = false;

	// The update context lives on this thread only while a graph traversal runs.
	const FUAFAnimGraphUpdateContext* Context = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
	if (Context == nullptr)
	{
		return;
	}

	TotalWeight = Context->GetTotalWeight();
	bValid = true;
}
