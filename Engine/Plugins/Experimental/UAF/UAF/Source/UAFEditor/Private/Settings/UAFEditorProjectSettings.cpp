// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFEditorProjectSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFEditorProjectSettings)

UUAFEditorProjectSettings::UUAFEditorProjectSettings()
{
	UAFBrowserCategoryConfiguration = "/UAFAnimGraph/Internal/TABC_UAFBrowserDefaultConfig.TABC_UAFBrowserDefaultConfig";
}

void UUAFEditorProjectSettings::PostInitProperties()
{
	Super::PostInitProperties();
	ImportConsoleVariableValues();
}

void UUAFEditorProjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.Property)
	{
		ExportValuesToConsoleVariables(PropertyChangedEvent.Property);
	}
}
