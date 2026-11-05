// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ILoreSourceControlBranchHistoryController.h"

class LoreSourceControlBranchHistoryController
{
public:

	/** Access the ILoreSourceControlBranchHistory controller */
	static TSharedRef<ILoreSourceControlBranchHistoryController> Get();
};
