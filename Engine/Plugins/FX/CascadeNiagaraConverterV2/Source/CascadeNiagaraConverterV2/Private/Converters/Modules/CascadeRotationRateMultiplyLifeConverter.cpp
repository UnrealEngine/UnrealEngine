// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/RotationRate/ParticleModuleRotationRate.h"
#include "Particles/RotationRate/ParticleModuleRotationRateMultiplyLife.h"

class FCascadeRotationRateMultiplyLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleRotationRateMultiplyLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRotationRateMultiplyLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		// The base RotationRate converter folds every multiplier in. Without an enabled base the rate is zero, and Cascade
		// only multiplies it, so the particle doesn't spin.
		if (Args.FindEnabledModule(UParticleModuleRotationRate::StaticClass()) == nullptr)
		{
			Args.EmitterContext->Log(TEXT("Rotation Rate Multiply Life has no enabled Rotation Rate to scale; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeRotationRateMultiplyLifeConverter()
{
	return MakeUnique<FCascadeRotationRateMultiplyLifeConverter>();
}
