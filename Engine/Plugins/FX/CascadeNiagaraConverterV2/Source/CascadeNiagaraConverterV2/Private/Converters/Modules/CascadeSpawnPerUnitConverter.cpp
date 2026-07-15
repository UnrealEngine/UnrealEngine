// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Spawn/ParticleModuleSpawnPerUnit.h"

class FCascadeSpawnPerUnitConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSpawnPerUnit::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSpawnPerUnitConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSpawnPerUnit* Module = CastChecked<UParticleModuleSpawnPerUnit>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("SpawnPerUnit"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnPerUnit), FCascadeConvScriptVersion(1, 1)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		Script->SetParameter(TEXT("Movement Tolerance"), CreateScriptInputFloat(Module->MovementTolerance), true, true);

		// Cascade specifies "particles per unit"; Niagara specifies "distance between spawned particles", so
		// Spawn Spacing = 1 / (SpawnPerUnit / UnitScalar).
		FDistributionConversionOptions Options;
		Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
		UCascadeConvScriptInput* SpawnPerUnitInput = CreateScriptInputForDistribution(Module->SpawnPerUnit.Distribution, Options);

		UCascadeConvScriptContext* DivScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		DivScript->SetParameter(TEXT("A"), SpawnPerUnitInput);
		DivScript->SetParameter(TEXT("B"), CreateScriptInputFloat(Module->UnitScalar));
		SpawnPerUnitInput = CreateScriptInputDynamic(DivScript, ECascadeConvScriptInputType::Float);

		UCascadeConvScriptContext* InvertScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		InvertScript->SetParameter(TEXT("A"), CreateScriptInputFloat(1.0f));
		InvertScript->SetParameter(TEXT("B"), SpawnPerUnitInput);
		SpawnPerUnitInput = CreateScriptInputDynamic(InvertScript, ECascadeConvScriptInputType::Float);

		Script->SetParameter(TEXT("Spawn Spacing"), SpawnPerUnitInput);

		if (Module->MaxFrameDistance != 0.0f)
		{
			Script->SetParameter(TEXT("Max Movement Threshold"), CreateScriptInputFloat(Module->MaxFrameDistance));
		}

		// Optionally mask out ignored movement axes.
		FVector AxesMask(1.0, 1.0, 1.0);
		bool bNeedIgnore = false;
		if (Module->bIgnoreMovementAlongX) { bNeedIgnore = true; AxesMask.X = 0.0; }
		if (Module->bIgnoreMovementAlongY) { bNeedIgnore = true; AxesMask.Y = 0.0; }
		if (Module->bIgnoreMovementAlongZ) { bNeedIgnore = true; AxesMask.Z = 0.0; }

		if (bNeedIgnore)
		{
			UCascadeConvScriptContext* MaskScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MaskScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Velocity"), ECascadeConvScriptInputType::Vec3));
			MaskScript->SetParameter(TEXT("B"), CreateScriptInputVector(AxesMask));
			Script->SetParameter(TEXT("Velocity Vector"), CreateScriptInputDynamic(MaskScript, ECascadeConvScriptInputType::Vec3));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSpawnPerUnitConverter()
{
	return MakeUnique<FCascadeSpawnPerUnitConverter>();
}
