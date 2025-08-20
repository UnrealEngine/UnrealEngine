// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"

namespace PCGPolygon2DUtils
{
	namespace Constants
	{
		const FLazyName ClipPolysLabel = TEXT("Clip Polygons");
		const FLazyName ClipPathsLabel = TEXT("Clip Paths");
	}

	TArray<FPCGPinProperties> DefaultPolygonInputPinProperties();
	TArray<FPCGPinProperties> DefaultPolygonOutputPinProperties();
}