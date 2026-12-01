// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationEmitter.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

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

		// The Particle Attribute Reader can't read across sim targets, Cascade had no such restriction.
		UParticleEmitter* SourceEmitter = nullptr;
		if (const UParticleSystem* ParticleSystem = Module->GetTypedOuter<UParticleSystem>())
		{
			for (UParticleEmitter* CascadeEmitter : ParticleSystem->Emitters)
			{
				if (CascadeEmitter != nullptr && CascadeEmitter->EmitterName == Module->EmitterName)
				{
					SourceEmitter = CascadeEmitter;
					break;
				}
			}
		}

		// Cascade's module does nothing without its source emitter, and a reader bound to a missing emitter only adds a warning.
		if (SourceEmitter == nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("Location Emitter source \"%ls\" was not found in the particle system; the module was not converted, as Cascade leaves the particle untouched."), *Module->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			return;
		}

		const UParticleLODLevel* SourceLod = SourceEmitter->GetLODLevel(0);
		const bool bSourceGpu = SourceLod != nullptr && SourceLod->TypeDataModule != nullptr && SourceLod->TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const bool bReaderGpu = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (bSourceGpu != bReaderGpu)
		{
			Emitter->Log(FString::Printf(TEXT("Location Emitter source \"%ls\" is %ls but this emitter is %ls; the Particle Attribute Reader can't read across sim targets. Put both emitters on the same sim target."), *Module->EmitterName.ToString(), bSourceGpu ? TEXT("GPU") : TEXT("CPU"), bReaderGpu ? TEXT("GPU") : TEXT("CPU")), ENiagaraMessageSeverity::Error);
		}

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
