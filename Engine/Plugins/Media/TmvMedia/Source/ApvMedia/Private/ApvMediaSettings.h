// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "ApvMediaSettings.generated.h"

UCLASS(config=Engine, defaultconfig)
class UApvMediaSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UApvMediaSettings()
	{
		CategoryName = TEXT("Plugins");
		SectionName  = TEXT("Apv Media");
	}
	
	/**
	 * Number of worker thread to decode tiles (0 = automatically use the available number of cores).
	 */
	UPROPERTY(config, EditAnywhere, Category = Decoder)
	uint32 DecoderThreads = 0;
};
