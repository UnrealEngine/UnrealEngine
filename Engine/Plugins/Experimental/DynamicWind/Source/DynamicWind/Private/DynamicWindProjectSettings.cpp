// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindProjectSettings.h"

UDynamicWindProjectSettings::UDynamicWindProjectSettings(const FObjectInitializer& Initializer) :
	Super(Initializer)
{
	const FName DynamicWindName = TEXT("DynamicWind");
	static const FName PluginsName = TEXT("Plugins");

	SectionName = DynamicWindName;
	CategoryName = PluginsName;
}