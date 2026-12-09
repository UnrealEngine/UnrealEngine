// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationWorldOffset.h"

class FCascadeWorldOffsetConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationWorldOffset::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeWorldOffsetConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationWorldOffset* Module = CastChecked<UParticleModuleLocationWorldOffset>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const float DistributeOverNPoints = Module->DistributeOverNPoints;

		UCascadeConvScriptInput* PositionInput = nullptr;
		if (DistributeOverNPoints != 0.0f && DistributeOverNPoints != 1.0f)
		{
			UCascadeConvScriptContext* DivScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
			DivScript->SetParameter(TEXT("A"), CreateScriptInputRandomRangeFloat(0.0f, DistributeOverNPoints));
			DivScript->SetParameter(TEXT("B"), CreateScriptInputFloat(DistributeOverNPoints));

			FDistributionConversionOptions Options;
			Options.CurveIndex.Set<UCascadeConvScriptInput*>(CreateScriptInputDynamic(DivScript, ECascadeConvScriptInputType::Float));
			PositionInput = CreateScriptInputForDistribution(Module->StartLocation.Distribution, Options);
		}
		else
		{
			PositionInput = CreateScriptInputForDistribution(Module->StartLocation.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		}

		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), PositionInput);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("World")));
		UCascadeConvScriptInput* TransformInput = CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);

		// Particles.Position += offset, via the core AddVectorToPosition dynamic input.
		UCascadeConvScriptContext* AddPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
		AddPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		AddPosScript->SetParameter(TEXT("Vector"), TransformInput);
		Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(AddPosScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeWorldOffsetConverter()
{
	return MakeUnique<FCascadeWorldOffsetConverter>();
}
