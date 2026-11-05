// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ILoreSourceControlConflictResolutionController.h"

namespace LoreSourceControlConflictResolution
{

/** Creates a ILoreSourceControlConflictResolution controller */
TSharedRef<ILoreSourceControlConflictResolutionController> Get();

}
