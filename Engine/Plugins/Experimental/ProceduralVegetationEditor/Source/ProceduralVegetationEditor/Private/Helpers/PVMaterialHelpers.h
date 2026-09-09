// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace PV::Materials
{
	UMaterialInstanceDynamic* CreateDefaultTranslucentMaterial(UObject* InOuter, const float InOpacity = 0.5f);
}
