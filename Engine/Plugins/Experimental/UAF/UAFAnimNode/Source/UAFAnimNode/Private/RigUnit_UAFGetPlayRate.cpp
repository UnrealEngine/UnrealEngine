// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/RigUnit_UAFGetPlayRate.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFGetPlayRate)

FRigUnit_UAFGetPlayRate_Execute()
{
	using namespace UE::UAF;

	PlayRate = 1.0f;
	bValid = false;

	// The update context lives on this thread only while a graph traversal runs.
	const FUAFAnimGraphUpdateContext* Context = FUAFAnimGraphUpdateContext::GetCurrentFromTLS();
	if (Context == nullptr)
	{
		return;
	}

	PlayRate = Context->GetPlayRate();
	bValid = true;
}
