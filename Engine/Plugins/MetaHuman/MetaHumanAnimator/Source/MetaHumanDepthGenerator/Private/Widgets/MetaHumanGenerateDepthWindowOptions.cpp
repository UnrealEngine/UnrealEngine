// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanGenerateDepthWindowOptions.h"

#if WITH_EDITOR
void UMetaHumanGenerateDepthWindowOptions::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	MinDistance = FMath::Clamp(MinDistance, 0.0, MaxDistance);
}
#endif