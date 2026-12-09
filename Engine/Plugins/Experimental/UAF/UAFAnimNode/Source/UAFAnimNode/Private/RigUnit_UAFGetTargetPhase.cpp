// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/RigUnit_UAFGetTargetPhase.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFGetTargetPhase)

FRigUnit_UAFGetTargetPhase_Execute()
{
	using namespace UE::UAF;

	TargetPhase = 0.0f;
	bHasTargetPhase = false;
	bValid = false;

	// The update context lives on this thread only while a graph traversal runs.
	const FUAFAnimGraphUpdateContext* Context = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
	if (Context == nullptr)
	{
		return;
	}

	float ContextTargetPhase = 0.0f;
	if (Context->GetTargetPhase(ContextTargetPhase))
	{
		TargetPhase = ContextTargetPhase;
		bHasTargetPhase = true;
	}

	bValid = true;
}
