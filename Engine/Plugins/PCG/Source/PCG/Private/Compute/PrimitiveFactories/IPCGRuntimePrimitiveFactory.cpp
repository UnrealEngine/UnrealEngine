// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/IPCGRuntimePrimitiveFactory.h"

int32 IPCGRuntimePrimitiveFactory::GetNumInstances(int32 InPrimitiveIndex, int32 InCellID) const
{
	// Fallback used if this new GetNumInstances function is not implemented.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return GetNumInstances(InPrimitiveIndex);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
