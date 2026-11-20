// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_UAFGetScaledDeltaTime.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFGetScaledDeltaTime)

FRigUnit_UAFGetScaledDeltaTime_Execute()
{
	using namespace UE::UAF;

	ScaledDeltaTime = 0.0f;
	bValid = false;

	// The update context only lives on this thread while a graph traversal is running
	const FUAFAnimGraphUpdateContext* Context = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
	if (Context == nullptr)
	{
		return;
	}

	ScaledDeltaTime = Context->GetDeltaTime();
	bValid = true;
}
