// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Materials/MaterialLayerPalette.h"
#include "Misc/CoreMiscDefines.h"

#define UE_API ENGINE_API

class UMaterialInstance;

#if WITH_EDITOR

namespace UE::MaterialLayers
{
	/**
	 * Returns whether InPalette can be declared on InInstance, with the reasons it cannot in OutErrors: the instance is final, its
	 * parent chain allows static permutations, no entry is null, each is a final instance of the right class (layer / blend), and
	 * none is listed twice.
	 */
	UE_API bool ValidatePalette(UMaterialInstance const& InInstance, FMaterialLayerPalette const& InPalette, TArray<FText>& OutErrors);

	/**
	 * Declares InPalette on InOutInstance, sorted (SortPaletteEntries), and updates its static permutation. An empty palette
	 * removes it. A palette ValidatePalette rejects is not declared, the instance is left unchanged and the reasons are added
	 * to OutErrors. Returns whether the palette was declared. Game thread only.
	 */
	UE_API bool SetMaterialLayerPalette(UMaterialInstance& InOutInstance, FMaterialLayerPalette const& InPalette, TArray<FText>& OutErrors);
}

#endif // WITH_EDITOR

#undef UE_API
