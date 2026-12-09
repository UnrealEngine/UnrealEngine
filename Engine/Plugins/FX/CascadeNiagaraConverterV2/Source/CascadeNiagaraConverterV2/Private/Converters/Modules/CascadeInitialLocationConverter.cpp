// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocation.h"

class FCascadeInitialLocationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocation::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeInitialLocationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocation* Module = CastChecked<UParticleModuleLocation>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const float DistributeOverNPoints = Module->DistributeOverNPoints;

		FDistributionConversionOptions Options;
		if (DistributeOverNPoints != 0.0f && DistributeOverNPoints != 1.0f)
		{
			UCascadeConvScriptContext* DivScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
			DivScript->SetParameter(TEXT("A"), CreateScriptInputRandomRangeFloat(0.0f, DistributeOverNPoints));
			DivScript->SetParameter(TEXT("B"), CreateScriptInputFloat(DistributeOverNPoints));
			Options.CurveIndex.Set<UCascadeConvScriptInput*>(CreateScriptInputDynamic(DivScript, ECascadeConvScriptInputType::Float));
		}
		else
		{
			Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_EmitterLoopedAge);
		}

		UCascadeConvScriptInput* PositionInput = CreateScriptInputForDistribution(Module->StartLocation.Distribution, Options);

		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Utils::RotateByEmitterRotation(PositionInput, Args.RequiredModule));
		if (Utils::EmulatesCascadeOwnerScale())
		{
			TransformScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(false));
		}
		UCascadeConvScriptInput* TransformInput = CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);

		// Particles.Position += offset, via the core AddVectorToPosition dynamic input.
		UCascadeConvScriptContext* AddPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
		AddPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		AddPosScript->SetParameter(TEXT("Vector"), TransformInput);
		Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(AddPosScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeInitialLocationConverter()
{
	return MakeUnique<FCascadeInitialLocationConverter>();
}
