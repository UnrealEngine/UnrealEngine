// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDisplayClusterTimeManagementModule.h"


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
};
