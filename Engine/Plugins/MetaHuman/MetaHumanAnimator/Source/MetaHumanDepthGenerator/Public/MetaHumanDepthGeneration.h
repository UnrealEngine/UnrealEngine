// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UFootageCaptureData;

class FMetaHumanDepthGeneration
{
public:
	static bool GenerateFootageCaptureDataDepth(UFootageCaptureData* InFootageCaptureData);
};