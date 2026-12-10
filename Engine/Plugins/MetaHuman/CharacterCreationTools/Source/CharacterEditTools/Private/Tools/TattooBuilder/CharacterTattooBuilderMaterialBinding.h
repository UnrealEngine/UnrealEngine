// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"

class UMaterialInstanceDynamic;
struct FCharacterTattooBuilderMaterialBinding;
struct FCharacterTattooBuilderSurfaceOutput;

/** Writes a surface's tattoo maps into the host's skin MIDs. */
namespace UE::CharacterEditTools::Tattoo
{
	/**
	 * Active binding when InOutput.bHasContent: Color/Alpha parameters = the output render targets, the constant textures
	 * and ScalarsWhenActive. Inactive binding otherwise: Color = the output (cleared), Alpha = ClearTexture, the constant
	 * textures and ScalarsWhenInactive. Parameters a material lacks are skipped (matcap appearances) and reported once per
	 * MID at Verbose; InOutLoggedMaterials remembers which MIDs were reported.
	 */
	void BindSurface(TConstArrayView<UMaterialInstanceDynamic*> InMaterials, const FCharacterTattooBuilderSurfaceOutput& InOutput,
		const FCharacterTattooBuilderMaterialBinding& InBinding, TSet<FString>& InOutLoggedMaterials);

	/**
	 * Detaches the outputs: every texture parameter BindSurface writes (Color, Alpha, ConstantTextures) goes back to the
	 * parent material's value (ClearTexture when the parent has none), so no MID keeps a tool render target alive.
	 * ScalarsWhenInactive are applied; scalars only ScalarsWhenActive names go back to the parent's value.
	 */
	void UnbindSurface(TConstArrayView<UMaterialInstanceDynamic*> InMaterials, const FCharacterTattooBuilderMaterialBinding& InBinding);
}
