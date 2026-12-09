// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace PV::Materials
{
	UMaterialInstanceDynamic* CreateDefaultTranslucentMaterial(UObject* InOuter, const float InOpacity = 0.5f);
}
