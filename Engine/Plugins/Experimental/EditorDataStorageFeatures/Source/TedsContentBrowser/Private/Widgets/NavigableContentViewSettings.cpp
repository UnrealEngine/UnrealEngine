// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigableContentViewSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigableContentViewSettings)

UNavigableContentViewSettings* UNavigableContentViewSettings::Get()
{
	return GetMutableDefault<UNavigableContentViewSettings>();
}
