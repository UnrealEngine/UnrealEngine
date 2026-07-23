// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationEmitter.h"

#include "NiagaraDataInterfaceParticleRead.h"

class FCascadeLocationEmitterConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationEmitter::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationEmitterConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationEmitter* Module = CastChecked<UParticleModuleLocationEmitter>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* LocationEmitterScript = Emitter->AddUniqueModuleScript(
			TEXT("EmitterInitialLocation"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(TEXT("/CascadeNiagaraConverterV2/Modules/EmitterInitialLocation.EmitterInitialLocation"))),
			ECascadeConvScriptExecutionCategory::ParticleSpawn
		);

		UNiagaraDataInterfaceParticleRead* ParticleReader = NewObject<UNiagaraDataInterfaceParticleRead>();
		ParticleReader->EmitterBinding.EmitterName = Module->EmitterName;

		LocationEmitterScript->SetParameter(TEXT("ParticleReader"), CreateScriptInputDI(ParticleReader));

		LocationEmitterScript->SetParameter(TEXT("SelectionMethod"), CreateScriptInputInt(Module->SelectionMethod));

		if (Module->InheritSourceVelocity)
		{
			LocationEmitterScript->SetParameter(TEXT("InheritSourceVelocity"), CreateScriptInputBool(true));
			LocationEmitterScript->SetParameter(TEXT("InheritSourceVelocityScale"), CreateScriptInputFloat(Module->InheritSourceVelocityScale));
		}

		if (Module->bInheritSourceRotation)
		{
			LocationEmitterScript->SetParameter(TEXT("bInheritSourceRotation"), CreateScriptInputBool(true));
			LocationEmitterScript->SetParameter(TEXT("InheritSourceRotationScale"), CreateScriptInputFloat(Module->InheritSourceRotationScale));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationEmitterConverter()
{
	return MakeUnique<FCascadeLocationEmitterConverter>();
}
