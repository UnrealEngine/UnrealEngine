// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceCascadeEvents.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Spawn/ParticleModuleSpawnPerUnit.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"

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

		// On CPU sprite and mesh emitters any other enabled spawning module can switch off the rate or the burst list
		// (FParticleEmitterInstance::Tick_SpawnParticles); Spawn Per Unit with Ignore Spawn Rate When Moving switches off the
		// rate only while the emitter moves. GPU, beam and trail emitters spawn through their own paths, which this does not model.
		bool bProcessSpawnRate = Module->bProcessSpawnRate;
		bool bProcessBurstList = Module->bProcessBurstList;
		TArray<const UParticleModuleSpawnPerUnit*> MovingRateGates;
		if (Args.TypeDataModule == nullptr || Args.TypeDataModule->IsA<UParticleModuleTypeDataMesh>())
		{
			for (const UParticleModule* OtherModule : Args.AllModules)
			{
				const UParticleModuleSpawnBase* SpawningModule = Cast<UParticleModuleSpawnBase>(OtherModule);
				if (SpawningModule == nullptr || SpawningModule->IsA<UParticleModuleSpawn>() || !SpawningModule->bEnabled)
				{
					continue;
				}
				bProcessBurstList = bProcessBurstList && SpawningModule->bProcessBurstList;
				const UParticleModuleSpawnPerUnit* PerUnit = Cast<UParticleModuleSpawnPerUnit>(SpawningModule);
				if (PerUnit != nullptr && PerUnit->bIgnoreSpawnRateWhenMoving)
				{
					MovingRateGates.Add(PerUnit);
				}
				else
				{
					bProcessSpawnRate = bProcessSpawnRate && SpawningModule->bProcessSpawnRate;
				}
			}
		}

		if (bProcessSpawnRate)
		{
			ConvertSpawnRate(Module->Rate.Distribution, Module->RateScale.Distribution, Emitter, SpawnIndex, MovingRateGates);
		}
		if (bProcessBurstList)
		{
			ConvertSpawnBurst(Module->BurstScale.Distribution, Module->BurstList, Emitter, Args.TypeDataModule, SpawnIndex, GeneratesBurstEvents(Args));
		}
	}

private:
	// Cascade Events tell this emitter's bursts from its rate spawning by their spawn group.
	bool GeneratesBurstEvents(const FFXModuleConverterArgs& Args)
	{
		for (const UParticleModule* OtherModule : Args.AllModules)
		{
			const UParticleModuleEventGenerator* Generator = Cast<UParticleModuleEventGenerator>(OtherModule);
			if (Generator != nullptr && Generator->bEnabled && Generator->Events.ContainsByPredicate([](const FParticleEvent_GenerateInfo& Info) { return Info.Type == EPET_Burst; }))
			{
				return true;
			}
		}
		return false;
	}

	// 1.0 or 0.0 from Distance compared against Threshold.
	UCascadeConvScriptInput* MakeComparisonFactor(UCascadeConvScriptInput* Distance, float Threshold, float FactorWhenGreater)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* CompareScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		CompareScript->SetParameter(TEXT("A"), Distance);
		CompareScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
		CompareScript->SetParameter(TEXT("B"), CreateScriptInputFloat(Threshold));

		UCascadeConvScriptContext* FactorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeCustomFloatFromBool)));
		FactorScript->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(CompareScript, ECascadeConvScriptInputType::Bool));
		FactorScript->SetParameter(TEXT("True Float"), CreateScriptInputFloat(FactorWhenGreater));
		FactorScript->SetParameter(TEXT("False Float"), CreateScriptInputFloat(1.0f - FactorWhenGreater));
		return CreateScriptInputDynamic(FactorScript, ECascadeConvScriptInputType::Float);
	}

	// The owner's travel this frame, without the axes Spawn Per Unit ignores.
	UCascadeConvScriptInput* MakeFrameDistance(const UParticleModuleSpawnPerUnit& PerUnit)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* Velocity = CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Velocity"), ECascadeConvScriptInputType::Vec3);
		if (PerUnit.bIgnoreMovementAlongX || PerUnit.bIgnoreMovementAlongY || PerUnit.bIgnoreMovementAlongZ)
		{
			UCascadeConvScriptContext* MaskScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MaskScript->SetParameter(TEXT("A"), Velocity);
			MaskScript->SetParameter(TEXT("B"), CreateScriptInputVector(FVector(PerUnit.bIgnoreMovementAlongX ? 0.0 : 1.0, PerUnit.bIgnoreMovementAlongY ? 0.0 : 1.0, PerUnit.bIgnoreMovementAlongZ ? 0.0 : 1.0)));
			Velocity = CreateScriptInputDynamic(MaskScript, ECascadeConvScriptInputType::Vec3);
		}

		UCascadeConvScriptContext* SpeedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
		SpeedScript->SetParameter(TEXT("Vector"), Velocity);

		UCascadeConvScriptContext* DistanceScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		DistanceScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(SpeedScript, ECascadeConvScriptInputType::Float));
		DistanceScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float));
		return CreateScriptInputDynamic(DistanceScript, ECascadeConvScriptInputType::Float);
	}

	// 0 while the owner counts as moving for Spawn Per Unit (UParticleModuleSpawnPerUnit::GetSpawnAmount), else 1. Moving means
	// travelling further than Movement Tolerance x Unit Scalar, and more than 0, in a frame, while Spawn Per Unit is not negative;
	// a frame over Max Frame Distance counts as no travel.
	UCascadeConvScriptInput* MakeNotMovingFactor(const UParticleModuleSpawnPerUnit& PerUnit)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* NotMoving = MakeComparisonFactor(MakeFrameDistance(PerUnit), FMath::Max(0.0f, PerUnit.MovementTolerance * PerUnit.UnitScalar), 0.0f);
		if (PerUnit.MaxFrameDistance > 0.0f)
		{
			NotMoving = MakeOverride(NotMoving, MakeComparisonFactor(MakeFrameDistance(PerUnit), PerUnit.MaxFrameDistance, 1.0f));
		}

		bool bHasRange = false;
		FVector PerUnitMin;
		FVector PerUnitMax;
		GetDistributionMinMaxValues(PerUnit.SpawnPerUnit.Distribution, bHasRange, PerUnitMin, PerUnitMax);
		if (!bHasRange || PerUnitMin.X < 0.0)
		{
			UCascadeConvScriptContext* NegatedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			NegatedScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(PerUnit.SpawnPerUnit.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
			NegatedScript->SetParameter(TEXT("B"), CreateScriptInputFloat(-1.0f));
			NotMoving = MakeOverride(NotMoving, MakeComparisonFactor(CreateScriptInputDynamic(NegatedScript, ECascadeConvScriptInputType::Float), 0.0f, 1.0f));
		}
		return NotMoving;
	}

	// Factor, or 1 where Override is 1.
	UCascadeConvScriptInput* MakeOverride(UCascadeConvScriptInput* Factor, UCascadeConvScriptInput* Override)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* LerpScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_LerpFloat)));
		LerpScript->SetParameter(TEXT("A"), Factor);
		LerpScript->SetParameter(TEXT("B"), CreateScriptInputFloat(1.0f));
		LerpScript->SetParameter(TEXT("Alpha"), Override);
		return CreateScriptInputDynamic(LerpScript, ECascadeConvScriptInputType::Float);
	}

	void ConvertSpawnRate(UDistribution* RateDistribution, UDistribution* RateScaleDistribution, UCascadeConvEmitterContext* Emitter, int32 SpawnIndex, TConstArrayView<const UParticleModuleSpawnPerUnit*> MovingRateGates)
	{
		using namespace CascadeConv;

		if (DistributionAlwaysEqualsFloat(RateDistribution, 0.0f)) { return; }
		UCascadeConvScriptInput* RateInput = CreateScriptInputForDistribution(RateDistribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		if (DistributionAlwaysEqualsFloat(RateScaleDistribution, 0.0f)) { return; }

		UCascadeConvScriptContext* SpawnRateScript = Emitter->FindOrAddModuleScript(
			FString::Printf(TEXT("SpawnRate%d"), SpawnIndex),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnRate), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		SpawnRateScript->Log(TEXT("Skipped converting bApplyGlobalSpawnRateScale (r.EmitterSpawnRateScale); in Niagara, spawn scaling by quality comes from the system's Effect Type."), ENiagaraMessageSeverity::Info, true);

		if (RateScaleDistribution != nullptr && !DistributionAlwaysEqualsFloat(RateScaleDistribution, 1.0f))
		{
			UCascadeConvScriptInput* RateScaleInput = CreateScriptInputForDistribution(RateScaleDistribution, CascadeConvPaths::Attr_EmitterLoopedAge);
			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MultiplyScript->SetParameter(TEXT("A"), RateInput);
			MultiplyScript->SetParameter(TEXT("B"), RateScaleInput);
			RateInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);
		}

		for (const UParticleModuleSpawnPerUnit* MovingRateGate : MovingRateGates)
		{
			UCascadeConvScriptContext* GateScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			GateScript->SetParameter(TEXT("A"), RateInput);
			GateScript->SetParameter(TEXT("B"), MakeNotMovingFactor(*MovingRateGate));
			RateInput = CreateScriptInputDynamic(GateScript, ECascadeConvScriptInputType::Float);
		}

		SpawnRateScript->SetParameter(TEXT("SpawnRate"), RateInput);
	}

	void ConvertSpawnBurst(UDistribution* BurstScaleDistribution, const TArray<FParticleBurst>& BurstList, UCascadeConvEmitterContext* Emitter, UParticleModuleTypeDataBase* TypeData, int32 SpawnIndex, bool bTagBurstSpawnGroup)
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
			if (bTagBurstSpawnGroup)
			{
				SpawnBurstScript->SetParameter(TEXT("Spawn Group"), CreateScriptInputInt(UNiagaraDataInterfaceCascadeEvents::BurstSpawnGroup));
			}
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSpawnConverter()
{
	return MakeUnique<FCascadeSpawnConverter>();
}
