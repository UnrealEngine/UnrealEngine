// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceCascadeEmitterParticles.h"
#include "Particles/Location/ParticleModuleLocationEmitterDirect.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

// Emitter Direct Loc -> the bespoke CascadeLocationEmitterDirect module, which copies the source particle at each particle's index
// in spawn and every update, as Cascade does.
class FCascadeLocationEmitterDirectConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationEmitterDirect::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationEmitterDirectConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationEmitterDirect* Module = CastChecked<UParticleModuleLocationEmitterDirect>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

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
		if (SourceEmitter == nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("Emitter Direct Loc source \"%ls\" was not found in the particle system; nothing to convert, as Cascade leaves the particle untouched."), *Module->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			return;
		}

		const UParticleLODLevel* SourceLod = SourceEmitter->GetLODLevel(0);
		const bool bSourceGpu = SourceLod != nullptr && SourceLod->TypeDataModule != nullptr && SourceLod->TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const bool bReaderGpu = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (bSourceGpu || bReaderGpu)
		{
			// A GPU emitter doesn't run the module, and a GPU source has no CPU particles to hand out.
			Emitter->Log(FString::Printf(TEXT("Emitter Direct Loc with source \"%ls\" does nothing in Cascade unless both emitters are CPU; nothing to convert."), *Module->EmitterName.ToString()), ENiagaraMessageSeverity::Info, true);
			return;
		}

		AddCopyScript(Emitter, SourceEmitter, TEXT("CascadeLocationEmitterDirect"), CascadeConvPaths::Script_CascadeLocationEmitterDirect, ECascadeConvScriptExecutionCategory::ParticleSpawn);
		AddCopyScript(Emitter, SourceEmitter, TEXT("CascadeLocationEmitterDirectUpdate"), CascadeConvPaths::Script_CascadeLocationEmitterDirectUpdate, ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Cascade integrates the copied velocity after the copy; the reader may have no velocity module to add the solver.
		Emitter->FindOrAddModuleScript(TEXT("SolveForcesAndVelocity"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)), ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}

private:
	static void AddCopyScript(UCascadeConvEmitterContext* Emitter, const UParticleEmitter* SourceEmitter, const TCHAR* ScriptName, const TCHAR* ScriptPath, ECascadeConvScriptExecutionCategory Category)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* Script = Emitter->AddUniqueModuleScript(ScriptName, FCascadeConvCreateScriptContextArgs(CreateAssetData(ScriptPath)), Category);
		if (Script == nullptr)
		{
			return;
		}

		UCascadeConvScriptInput* ReaderInput = CreateScriptInputDI(NewObject<UNiagaraDataInterfaceCascadeEmitterParticles>());
		Script->SetParameter(TEXT("ParticleReader"), ReaderInput);
		// The source's Niagara name is only known once it converts, which may be after this emitter.
		if (UCascadeConvSystemContext* Conversion = GetActiveConversion())
		{
			Conversion->BindSourceEmitterName(ReaderInput, SourceEmitter);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationEmitterDirectConverter()
{
	return MakeUnique<FCascadeLocationEmitterDirectConverter>();
}
