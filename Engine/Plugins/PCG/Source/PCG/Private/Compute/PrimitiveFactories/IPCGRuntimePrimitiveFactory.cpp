// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PrimitiveFactories/IPCGRuntimePrimitiveFactory.h"

int32 IPCGRuntimePrimitiveFactory::GetNumInstances(int32 InPrimitiveIndex, int32 InCellID) const
{
	return 0;
}

bool IPCGRuntimePrimitiveFactory::IsAnyRenderStateDirty() const
{
	ensureMsgf(false, TEXT("IsAnyRenderStateDirty() should be overridden by classes implementing the IPCGRuntimePrimitiveFactory interface."));
	return false;
}
