// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/TimeManagementEngineBridge.h"

namespace
{
	ITimeManagementEngineBridge* GTimeManagementEngineBridge = nullptr;
}

void SetTimeManagementEngineBridge(ITimeManagementEngineBridge* InBridge)
{
	GTimeManagementEngineBridge = InBridge;
}

ITimeManagementEngineBridge* GetTimeManagementEngineBridge()
{
	return GTimeManagementEngineBridge;
}
