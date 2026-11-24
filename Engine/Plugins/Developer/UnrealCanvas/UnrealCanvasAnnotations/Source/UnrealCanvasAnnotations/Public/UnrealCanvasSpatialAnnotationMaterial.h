// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

namespace UnrealCanvasSpatialAnnotation
{
	/** Translucent material of region proxies. Takes a "Color" vector and an "Opacity" scalar. */
	UNREALCANVASANNOTATIONS_API UMaterialInterface* GetProxyBaseMaterial();
}
