// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// Cascade's Movement Tolerance only decides whether Ignore Spawn Rate When Moving applies (see the Spawn converter); it
		// never stops spawning by distance, as Niagara's does.
		Script->SetParameter(TEXT("Movement Tolerance"), CreateScriptInputFloat(0.0f), true, false);

		// Cascade specifies "particles per unit"; Niagara specifies "distance between spawned particles", so
		// Spawn Spacing = 1 / (SpawnPerUnit / UnitScalar).
		UCascadeConvScriptInput* SpawnPerUnitInput = CreateScriptInputForDistribution(Module->SpawnPerUnit.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		UCascadeConvScriptContext* DivScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		DivScript->SetParameter(TEXT("A"), SpawnPerUnitInput);
		DivScript->SetParameter(TEXT("B"), CreateScriptInputFloat(Module->UnitScalar));
		SpawnPerUnitInput = CreateScriptInputDynamic(DivScript, ECascadeConvScriptInputType::Float);

		UCascadeConvScriptContext* InvertScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		InvertScript->SetParameter(TEXT("A"), CreateScriptInputFloat(1.0f));
		InvertScript->SetParameter(TEXT("B"), SpawnPerUnitInput);
		SpawnPerUnitInput = CreateScriptInputDynamic(InvertScript, ECascadeConvScriptInputType::Float);

		Script->SetParameter(TEXT("Spawn Spacing"), SpawnPerUnitInput);

		// Cascade drops a frame that moved further than this, Niagara compares speed.
		if (Module->MaxFrameDistance > 0.0f)
		{
			UCascadeConvScriptContext* SpeedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			SpeedScript->SetParameter(TEXT("A"), CreateScriptInputFloat(Module->MaxFrameDistance));
			SpeedScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.InverseDeltaTime"), ECascadeConvScriptInputType::Float));
			Script->SetParameter(TEXT("Max Movement Threshold"), CreateScriptInputDynamic(SpeedScript, ECascadeConvScriptInputType::Float), true, true);
		}
		else
		{
			Script->SetParameter(TEXT("Max Movement Threshold"), CreateScriptInputFloat(0.0f), true, false);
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
