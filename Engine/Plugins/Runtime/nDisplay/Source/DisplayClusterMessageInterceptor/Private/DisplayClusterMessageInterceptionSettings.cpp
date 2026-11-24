// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterMessageInterceptionSettings.h"

#if WITH_EDITOR
void UDisplayClusterMessageInterceptionSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The Settings window saves on its own; script edits only reach the ini through this
	SaveConfig();
}
#endif
