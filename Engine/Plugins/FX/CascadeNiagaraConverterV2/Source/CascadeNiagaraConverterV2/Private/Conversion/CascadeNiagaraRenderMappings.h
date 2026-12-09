// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"                       // ENiagaraSortMode
#include "NiagaraSpriteRendererProperties.h"     // ENiagaraSpriteAlignment, ENiagaraSpriteFacingMode

enum EParticleScreenAlignment : int;
enum EParticleSortMode : int;
enum EParticleSubUVInterpMethod : int;

/**
 * Centralized Cascade->Niagara render-property mapping tables (single source of truth).
 * NOTE: the alignment table preserves the original (audited) behaviour for now; the known-wrong cases
 * (PSA_Rectangle, PSA_AwayFromCenter, PSA_TypeSpecific bindings) are tagged TODO(step2) for the fidelity pass.
 */
namespace CascadeConv
{
	void GetAlignmentAndFacingModeForScreenAlignment(EParticleScreenAlignment ScreenAlignment, ENiagaraSpriteAlignment& OutAlignment, ENiagaraSpriteFacingMode& OutFacingMode);

	/** Returns the Niagara sort mode; OutCustomBinding is set to the attribute to bind for custom sort modes, else NAME_None. */
	void GetNiagaraSortModeAndBindingForSortMode(EParticleSortMode SortMode, ENiagaraSortMode& OutSortMode, FName& OutCustomBinding);

	/** Returns whether sub-image blend should be enabled; OutBinding is the optional custom index binding (NAME_None when none). */
	void GetEnableSubImageBlendAndBindingForInterpolationMethod(EParticleSubUVInterpMethod InterpolationMethod, bool& bOutEnableBlend, FName& OutBinding);
}
