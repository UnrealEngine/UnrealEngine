// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Public/Core/JouleConfig.h"

FJOULEConfig FJOULEConfig::Default = FJOULEConfig{};

const FJOULEConfig& JOULE::GetSettings()
{
	return FJOULEConfig::Default;
}
