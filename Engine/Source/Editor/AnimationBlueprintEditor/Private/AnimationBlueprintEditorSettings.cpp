// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimationBlueprintEditorSettings.h"
#include "BlueprintActionDatabase.h"

void UAnimationBlueprintEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = (PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None);

	if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(UAnimationBlueprintEditorSettings, bShowInstancedEnumBlendAnimNodeBlueprintActions))
	{
		FBlueprintActionDatabase::Get().RefreshAll();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
	OnSettingsChange.Broadcast(this, PropertyChangedEvent.ChangeType);
}
