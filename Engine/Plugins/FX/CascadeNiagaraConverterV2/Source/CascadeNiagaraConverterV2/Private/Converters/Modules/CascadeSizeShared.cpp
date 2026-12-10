// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/Modules/CascadeSizeShared.h"

#include "Converters/IFXConverters.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModule.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/Size/ParticleModuleSizeMultiplyLife.h"
#include "Particles/Size/ParticleModuleSizeScale.h"
#include "Particles/Size/ParticleModuleSizeScaleBySpeed.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

namespace CascadeConvSize
{
	const UParticleModule* FindOverridingSizeModule(const FFXModuleConverterArgs& Args)
	{
		const bool bGpu = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (bGpu)
		{
			if (Args.CascadeModule->IsA<UParticleModuleSizeScaleBySpeed>())
			{
				return Args.FindEnabledModuleAfter(UParticleModuleSizeScaleBySpeed::StaticClass());
			}
			if (const UParticleModule* LaterScale = Args.FindEnabledModuleAfter(UParticleModuleSizeScale::StaticClass()))
			{
				return LaterScale;
			}
			if (const UParticleModule* LaterByLife = Args.FindEnabledModuleAfter(UParticleModuleSizeMultiplyLife::StaticClass()))
			{
				return LaterByLife;
			}
			// Initial Size resets the compiled size curve to 1 (UParticleModuleSize::CompileModule).
			return Args.FindEnabledModuleAfter(UParticleModuleSize::StaticClass());
		}

		if (const UParticleModule* LaterScale = Args.FindEnabledModuleAfter(UParticleModuleSizeScale::StaticClass()))
		{
			return LaterScale;
		}
		const bool bRibbon = Args.EmitterContext->FindRenderer(TEXT("RibbonRenderer")) != nullptr;
		return bRibbon ? nullptr : Args.FindEnabledModuleAfter(UParticleModuleSizeScaleBySpeed::StaticClass());
	}

	bool SkipIfSizeOverridden(const FFXModuleConverterArgs& Args)
	{
		const UParticleModule* Overriding = FindOverridingSizeModule(Args);
		if (Overriding == nullptr)
		{
			return false;
		}
		Args.EmitterContext->Log(FString::Printf(TEXT("%s skipped: the later %s replaces the size, so it has no effect in Cascade."), *Args.CascadeModule->GetClass()->GetName(), *Overriding->GetClass()->GetName()), ENiagaraMessageSeverity::Info);
		return true;
	}
}
