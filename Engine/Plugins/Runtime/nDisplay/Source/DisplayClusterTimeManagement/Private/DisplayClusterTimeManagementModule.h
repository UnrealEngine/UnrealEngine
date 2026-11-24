// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDisplayClusterTimeManagementModule.h"
#include "TimeManagement/DisplayClusterTimeManagementFacade.h"


/**
 * Display Cluster Time Management module implementation
 */
class FDisplayClusterTimeManagementModule :
	public IDisplayClusterTimeManagementModule
{
public:

	/** Default constructor */
	FDisplayClusterTimeManagementModule() = default;

	/** Default destructor */
	virtual ~FDisplayClusterTimeManagementModule() = default;

public:

	//~ Begin IDisplayClusterTimeManagementModule
	virtual UE::nDisplay::TimeManagement::IDisplayClusterTimeManagementFacade& GetTimeManagementFacade() override;
	//~ End IDisplayClusterTimeManagementModule

private:

	/** Time management facade instance */
	UE::nDisplay::TimeManagement::FDisplayClusterTimeManagementFacade TimeManagementFacade;
};
