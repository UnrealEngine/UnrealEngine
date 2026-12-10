// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Rotation/ParticleModuleRotation.h"

class FCascadeRotationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleRotation::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRotationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		CascadeConvMeshRotation::ApplyLockedAxisSpin(Args);
		UParticleModuleRotation* Module = CastChecked<UParticleModuleRotation>(Args.CascadeModule);
		UCascadeConvScriptContext* InitScript = Args.EmitterContext->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		InitScript->SetParameter(TEXT("Sprite Rotation Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SpriteRotationMode, TEXT("Direct Normalized Angle (0-1)")));
		InitScript->SetParameter(TEXT("Sprite Rotation Angle"), CreateScriptInputForDistribution(Module->StartRotation.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeRotationConverter()
{
	return MakeUnique<FCascadeRotationConverter>();
}
