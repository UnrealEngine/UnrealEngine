// Copyright Epic Games, Inc. All Rights Reserved.

#include "TemplateConfig.h"

void UUAFTemplateConfig::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	UObject::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UUAFTemplateConfig, OutputPath))
	{
		OnOutputPathChanged.Broadcast();
	}
}