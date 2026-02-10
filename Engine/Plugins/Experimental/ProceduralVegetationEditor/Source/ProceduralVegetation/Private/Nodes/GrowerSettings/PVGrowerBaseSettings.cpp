// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerBaseSettings.h"

#define LOCTEXT_NAMESPACE "PVGrowerBaseSettings"

#if WITH_EDITOR

FText UPVGrowerBaseSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", 
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}

void UPVGrowerBaseSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property &&
		(PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPVGrowerBaseSettings, Preset) ||
		PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPVGrowerBaseSettings, PickFrom)))
	{
		OnPresetChanged();
	}
	
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

TArray<FPCGPinProperties> UPVGrowerBaseSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

#undef LOCTEXT_NAMESPACE