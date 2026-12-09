// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conversion/CascadeNiagaraRenderMappings.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"

namespace CascadeConv
{
	void GetAlignmentAndFacingModeForScreenAlignment(EParticleScreenAlignment ScreenAlignment, ENiagaraSpriteAlignment& OutAlignment, ENiagaraSpriteFacingMode& OutFacingMode)
	{
		switch (ScreenAlignment)
		{
		case PSA_FacingCameraPosition:
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCamera;
			return;
		case PSA_Square:
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCameraPlane;
			return;
		case PSA_Rectangle:
			// TODO(step2): PSA_Rectangle is the camera-plane billboard; FaceCameraPosition is the audited (incorrect) behaviour.
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCameraPosition;
			return;
		case PSA_Velocity:
			OutAlignment = ENiagaraSpriteAlignment::VelocityAligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCamera;
			return;
		case PSA_AwayFromCenter:
			// TODO(step2): no away-from-center alignment is produced (silently approximated as plain camera facing).
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCamera;
			return;
		case PSA_TypeSpecific:
			// TODO(step2): custom modes are selected but no bindings are set, so this falls back to defaults at runtime.
			OutAlignment = ENiagaraSpriteAlignment::CustomAlignment;
			OutFacingMode = ENiagaraSpriteFacingMode::CustomFacingVector;
			return;
		case PSA_FacingCameraDistanceBlend:
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCameraDistanceBlend;
			return;
		default:
			UE_LOGF(LogFXConverterV2, Error, "Unknown EParticleScreenAlignment encountered!");
			OutAlignment = ENiagaraSpriteAlignment::Unaligned;
			OutFacingMode = ENiagaraSpriteFacingMode::FaceCamera;
			return;
		}
	}

	void GetNiagaraSortModeAndBindingForSortMode(EParticleSortMode SortMode, ENiagaraSortMode& OutSortMode, FName& OutCustomBinding)
	{
		OutCustomBinding = NAME_None;
		switch (SortMode)
		{
		case PSORTMODE_None:			OutSortMode = ENiagaraSortMode::None; return;
		case PSORTMODE_ViewProjDepth:	OutSortMode = ENiagaraSortMode::ViewDepth; return;
		case PSORTMODE_DistanceToView:	OutSortMode = ENiagaraSortMode::ViewDistance; return;
		case PSORTMODE_Age_OldestFirst:	OutSortMode = ENiagaraSortMode::CustomAscending; OutCustomBinding = FName(TEXT("Particles.Age")); return;
		case PSORTMODE_Age_NewestFirst:	OutSortMode = ENiagaraSortMode::CustomDecending; OutCustomBinding = FName(TEXT("Particles.Age")); return;
		default:
			UE_LOGF(LogFXConverterV2, Error, "Unknown EParticleSortMode encountered!");
			OutSortMode = ENiagaraSortMode::None;
			return;
		}
	}

	void GetEnableSubImageBlendAndBindingForInterpolationMethod(EParticleSubUVInterpMethod InterpolationMethod, bool& bOutEnableBlend, FName& OutBinding)
	{
		OutBinding = NAME_None;
		switch (InterpolationMethod)
		{
		case PSUVIM_None:			bOutEnableBlend = false; return;
		case PSUVIM_Linear:			bOutEnableBlend = false; return;
		case PSUVIM_Linear_Blend:	bOutEnableBlend = true; return;
		case PSUVIM_Random:			bOutEnableBlend = false; return;
		case PSUVIM_Random_Blend:	bOutEnableBlend = true; return;
		default:
			UE_LOGF(LogFXConverterV2, Error, "Unknown EParticleSubUVInterpMethod encountered!");
			bOutEnableBlend = false;
			return;
		}
	}
}
