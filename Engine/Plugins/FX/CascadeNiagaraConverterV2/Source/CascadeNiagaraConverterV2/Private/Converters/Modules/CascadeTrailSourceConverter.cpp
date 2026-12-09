// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Trail/ParticleModuleTrailSource.h"

class FCascadeTrailSourceConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleTrailSource::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeTrailSourceConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleTrailSource* Module = CastChecked<UParticleModuleTrailSource>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Drive trail spawning off a location event: a generator on the source emitter, a handler on this one.
		FCascadeConvEventHandlerAddAction EventProps;
		EventProps.Mode = ECascadeConvEventHandlerAddMode::AddEventAndEventGenerator;
		EventProps.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
		EventProps.SpawnNumber = 1;
		EventProps.MaxEventsPerFrame = 0;
		EventProps.SourceEventName = TEXT("LocationEvent");
		EventProps.bRandomSpawnNumber = false;
		EventProps.MinSpawnNumber = 0;
		EventProps.AddEventGeneratorOptions.SourceEmitterName = Module->SourceName;
		EventProps.AddEventGeneratorOptions.EventGeneratorScriptAssetData = CreateAssetData(CascadeConvPaths::Script_GenerateLocationEvent);

		Emitter->AddEventHandler(EventProps);

		UCascadeConvScriptContext* ReceiveScript = Emitter->FindOrAddModuleEventScript(
			TEXT("ReceiveSpawnRibbonEvent"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ReceiveLocationEvent)),
			EventProps);

		if (Module->SourceOffsetCount != 0)
		{
			ReceiveScript->Log(TEXT("Skipped converting source offset counts from cascade trail source module; converter does not support this mode."), ENiagaraMessageSeverity::Warning);
		}

		if (!DistributionAlwaysEqualsFloat(Module->SourceStrength.Distribution, 1.0f))
		{
			ReceiveScript->SetParameter(TEXT("Inherited Velocity Scale"), CreateScriptInputForDistribution(Module->SourceStrength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), true, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeTrailSourceConverter()
{
	return MakeUnique<FCascadeTrailSourceConverter>();
}
