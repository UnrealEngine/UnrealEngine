// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILoreSourceControlBranchHistoryController.h"

class LoreSourceControlBranchHistoryDummyController
{
public:
	/** Access the dummy ILoreSourceControlBranchHistory controller */
	static TSharedPtr<ILoreSourceControlBranchHistoryController> Get();
};
