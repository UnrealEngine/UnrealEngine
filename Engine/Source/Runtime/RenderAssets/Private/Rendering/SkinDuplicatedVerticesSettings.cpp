// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/SkinDuplicatedVerticesSettings.h"

#include "HAL/IConsoleManager.h"

static int32 GStoreDuplicatedVerticesForRecomputeTangents = 0;
static FAutoConsoleVariableRef CVarGPUSkinCacheStoreDuplicatedVerticesForRecomputeTangents(
	TEXT("r.SkinCache.StoreDuplicatedVerticesForRecomputeTangents"),
	GStoreDuplicatedVerticesForRecomputeTangents,
	TEXT("0: Don't store duplicated vertices for all skeletal mesh render sections. It will still be stored if the render section has bRecomputeTangent set. (default)\n")
	TEXT("1: Store duplicated vertices for all skeletal mesh render sections.\n"),
	ECVF_ReadOnly
);

bool FSkinDuplicatedVerticesSettings::StoreForAllSections()
{
	return GStoreDuplicatedVerticesForRecomputeTangents > 0;
}
