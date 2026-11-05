// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ILoreSourceControlBranchExplorerController.h"

class LoreSourceControlBranchExplorerController
{
public:

	/** Access the ILoreSourceControlBranchExplorer controller */
	static TSharedRef<ILoreSourceControlBranchExplorerController> Get();
};
