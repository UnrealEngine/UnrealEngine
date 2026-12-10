// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h" // uint8

/** Quality levels that a material can be compiled for. */
namespace EMaterialQualityLevel
{
	enum Type : uint8
	{
		Low,
		High,
		Medium,
		Epic,
		Num
	};
}

inline FString LexToString(EMaterialQualityLevel::Type QualityLevel)
{
	switch (QualityLevel)
	{
		case EMaterialQualityLevel::Low:
			return TEXT("Low");
		case EMaterialQualityLevel::High:
			return TEXT("High");
		case EMaterialQualityLevel::Medium:
			return TEXT("Medium");
		case EMaterialQualityLevel::Epic:
			return TEXT("Epic");
		case EMaterialQualityLevel::Num:
			return TEXT("Default");
		default:
			break;
	}
	return TEXT("UnknownMaterialQualityLevel");
}
