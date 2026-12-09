// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraSpriteRendererProperties.h"
#include "Particles/Modules/Location/ParticleModulePivotOffset.h"

class FCascadePivotOffsetConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModulePivotOffset::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadePivotOffsetConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModulePivotOffset* Module = CastChecked<UParticleModulePivotOffset>(Args.CascadeModule);

		// Pivot offset is only valid for a sprite renderer.
		UNiagaraSpriteRendererProperties* SpriteProps = Cast<UNiagaraSpriteRendererProperties>(Args.EmitterContext->FindRenderer(TEXT("SpriteRenderer")));
		if (SpriteProps != nullptr)
		{
			SpriteProps->PivotInUVSpace = FVector2D(0.5, 0.5) - Module->PivotOffset;
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakePivotOffsetConverter()
{
	return MakeUnique<FCascadePivotOffsetConverter>();
}
