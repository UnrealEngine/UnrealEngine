// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterTimeManagementModule.h"


UE::nDisplay::TimeManagement::IDisplayClusterTimeManagementFacade& FDisplayClusterTimeManagementModule::GetTimeManagementFacade()
{
	return TimeManagementFacade;
}

IMPLEMENT_MODULE(FDisplayClusterTimeManagementModule, DisplayClusterTimeManagement)

