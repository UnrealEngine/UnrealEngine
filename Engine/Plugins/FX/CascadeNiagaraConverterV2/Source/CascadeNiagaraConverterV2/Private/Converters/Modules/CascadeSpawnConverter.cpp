// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"

class FCascadeSpawnConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSpawn::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSpawnConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleSpawn* Module = CastChecked<UParticleModuleSpawn>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Per-emitter index (reset per conversion) so stacked Spawn modules get unique script names. The converter is a
		// reused singleton, so a converter-instance counter would leak across emitters and conversions.
		const int32 SpawnIndex = Emitter->NextModuleInstanceIndex(TEXT("Spawn")) + 1;

		if (Module->bProcessSpawnRate)
		{
			ConvertSpawnRate(Module->Rate.Distribution, Module->RateScale.Distribution, Emitter, SpawnIndex);
		}
		if (Module->bProcessBurstList)
		{
			ConvertSpawnBurst(Module->BurstScale.Distribution, Module->BurstList, Emitter, Args.TypeDataModule, SpawnIndex);
		}
	}

private:
	void ConvertSpawnRate(UDistribution* RateDistribution, UDistribution* RateScaleDistribution, UCascadeConvEmitterContext* Emitter, int32 SpawnIndex)
	{
		using namespace CascadeConv;

		if (DistributionAlwaysEqualsFloat(RateDistribution, 0.0f)) { return; }
		UCascadeConvScriptInput* RateInput = CreateScriptInputForDistribution(RateDistribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		if (DistributionAlwaysEqualsFloat(RateScaleDistribution, 0.0f)) { return; }

		UCascadeConvScriptContext* SpawnRateScript = Emitter->FindOrAddModuleScript(
			FString::Printf(TEXT("SpawnRate%d"), SpawnIndex),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnRate), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		SpawnRateScript->Log(TEXT("Skipped converting bApplyGlobalSpawnRateScale."), ENiagaraMessageSeverity::Warning);

		if (RateScaleDistribution != nullptr && !DistributionAlwaysEqualsFloat(RateScaleDistribution, 1.0f))
		{
			UCascadeConvScriptInput* RateScaleInput = CreateScriptInputForDistribution(RateScaleDistribution, CascadeConvPaths::Attr_EmitterLoopedAge);
			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MultiplyScript->SetParameter(TEXT("A"), RateInput);
			MultiplyScript->SetParameter(TEXT("B"), RateScaleInput);
			RateInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);
		}

		SpawnRateScript->SetParameter(TEXT("SpawnRate"), RateInput);
	}

	void ConvertSpawnBurst(UDistribution* BurstScaleDistribution, const TArray<FParticleBurst>& BurstList, UCascadeConvEmitterContext* Emitter, UParticleModuleTypeDataBase* TypeData, int32 SpawnIndex)
	{
		using namespace CascadeConv;

		if (DistributionAlwaysEqualsFloat(BurstScaleDistribution, 0.0f)) { return; }

		const bool bIsBeam = TypeData && TypeData->IsA<UParticleModuleTypeDataBeam2>();
		const bool bBurstScaleIsOne = DistributionAlwaysEqualsFloat(BurstScaleDistribution, 1.0f);

		int32 Index = 0;
		for (const FParticleBurst& Burst : BurstList)
		{
			++Index;
			UCascadeConvScriptContext* SpawnBurstScript = Emitter->FindOrAddModuleScript(
				FString::Printf(TEXT("SpawnBurst%d_%d"), SpawnIndex, Index),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnBurst), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::EmitterUpdate);

			int32 Count = Burst.Count;
			if (bIsBeam) { Count = FMath::Max(Count, 2); }
			UCascadeConvScriptInput* CountInput = CreateScriptInputInt(Count);

			if (Burst.CountLow >= 0)
			{
				UCascadeConvScriptContext* RandomRangeIntScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RandomRangeInt)));
				RandomRangeIntScript->SetParameter(TEXT("Minimum"), CreateScriptInputInt(Burst.CountLow));
				RandomRangeIntScript->SetParameter(TEXT("Maximum"), CountInput);
				CountInput = CreateScriptInputDynamic(RandomRangeIntScript, ECascadeConvScriptInputType::Int);
			}

			if (!bBurstScaleIsOne)
			{
				UCascadeConvScriptContext* FloatFromIntScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromInt)));
				FloatFromIntScript->SetParameter(TEXT("Int"), CountInput);
				CountInput = CreateScriptInputDynamic(FloatFromIntScript, ECascadeConvScriptInputType::Float);

				// Fresh burst-scale input per burst: SetParameter takes ownership of the ClipboardFunctionInput and
				// mutates it, so a single instance can't be shared across the per-burst multiply scripts.
				UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
				MultiplyScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(BurstScaleDistribution, CascadeConvPaths::Attr_EmitterLoopedAge));
				MultiplyScript->SetParameter(TEXT("B"), CountInput);
				CountInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);

				UCascadeConvScriptContext* IntFromFloatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_IntFromFloat)));
				IntFromFloatScript->SetParameter(TEXT("Float"), CountInput);
				IntFromFloatScript->SetParameter(TEXT("Conversion Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_IntegerConversionMode, TEXT("Ceil")));
				CountInput = CreateScriptInputDynamic(IntFromFloatScript, ECascadeConvScriptInputType::Int);
			}

			SpawnBurstScript->SetParameter(TEXT("Spawn Count"), CountInput);
			SpawnBurstScript->SetParameter(TEXT("Spawn Time"), CreateScriptInputFloat(Burst.Time));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSpawnConverter()
{
	return MakeUnique<FCascadeSpawnConverter>();
}
