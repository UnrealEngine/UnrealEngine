// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleSourceMovement.h"

// Source Movement -> the SourceMovementModule, which adds (owner frame movement * scale) to the particle position with
// Cascade's first-frame guard. Cascade runs this in FinalUpdate, so it's deferred to the bottom of the update stack.
class FCascadeSourceMovementConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSourceMovement::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSourceMovementConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSourceMovement* Module = CastChecked<UParticleModuleSourceMovement>(Args.CascadeModule);

		UCascadeConvScriptContext* SourceMovementScript = Args.EmitterContext->FindOrAddModuleScript(
			TEXT("SourceMovement"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SourceMovement)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Scale is looked up by the particle's relative time [0..1] in Cascade.
		SourceMovementScript->SetParameter(TEXT("SourceMovementScale"), CreateScriptInputForDistribution(Module->SourceMovementScale.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSourceMovementConverter()
{
	return MakeUnique<FCascadeSourceMovementConverter>();
}
