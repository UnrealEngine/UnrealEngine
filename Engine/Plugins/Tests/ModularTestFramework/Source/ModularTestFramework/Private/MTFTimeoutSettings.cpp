// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFTimeoutSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFTimeoutSettings)

UMTFTimeoutSettings::UMTFTimeoutSettings()
{
	CategoryName = TEXT("Plugins");
}

const UMTFTimeoutSettings* UMTFTimeoutSettings::Get()
{
	return GetDefault<UMTFTimeoutSettings>();
}
