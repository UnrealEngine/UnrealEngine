// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILoreSourceControlBranchExplorerController.h"

class LoreSourceControlBranchExplorerDummyController
{
public:
	/** Access the dummy ILoreSourceControlBranchExplorer controller */
	static TSharedPtr<ILoreSourceControlBranchExplorerController> Get();
};
