// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAccelerationDrag.h"
#include "Particles/Acceleration/ParticleModuleAccelerationDragScaleOverLife.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

class FCascadeAccelerationDragConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAccelerationDrag::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAccelerationDragConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAccelerationDrag* Module = CastChecked<UParticleModuleAccelerationDrag>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		UCascadeConvScriptContext* DragScript = Emitter->FindOrAddModuleScript(
			TEXT("Drag"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Drag), FCascadeConvScriptVersion(1, 1)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		DragScript->SetParameter(TEXT("Drag"), bGpuEmitter ? MakeGpuDrag(Args, *Module) : CreateScriptInputForDistribution(Module->DragCoefficientRaw.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}

private:
	// Cascade's GPU simulation picks each particle's coefficient once at spawn, from emitter time, then scales it by every Drag Scale/Life curve.
	UCascadeConvScriptInput* MakeGpuDrag(const FFXModuleConverterArgs& Args, const UParticleModuleAccelerationDrag& Module)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* Drag = CreateScriptInputForDistribution(Module.DragCoefficientRaw.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		ECascadeConvDistributionType DistributionType = ECascadeConvDistributionType::NONE;
		ECascadeConvDistributionValueType ValueType;
		GetDistributionType(Module.DragCoefficientRaw.Distribution, DistributionType, ValueType);
		if (DistributionType != ECascadeConvDistributionType::Const)
		{
			const TCHAR* const SpawnDragName = TEXT("Particles.CascadeDragCoefficient");
			Args.EmitterContext->SetParameterDirectly(SpawnDragName, Drag, ECascadeConvScriptExecutionCategory::ParticleSpawn);
			Drag = CreateScriptInputLinkedParameter(SpawnDragName, ECascadeConvScriptInputType::Float);
		}

		for (UParticleModule* SiblingModule : Args.AllModules)
		{
			UParticleModuleAccelerationDragScaleOverLife* ScaleModule = Cast<UParticleModuleAccelerationDragScaleOverLife>(SiblingModule);
			if (ScaleModule == nullptr || !ScaleModule->bEnabled)
			{
				continue;
			}

			UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			ScaleScript->SetParameter(TEXT("A"), Drag);
			ScaleScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(ScaleModule->DragScaleRaw.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			Drag = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);
		}
		return Drag;
	}
};

// Drag Scale/Life is applied by CascadeAccelerationDragConverter, which scales the drag it sets.
class FCascadeAccelerationDragScaleOverLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAccelerationDragScaleOverLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAccelerationDragScaleOverLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Args.EmitterContext->Log(TEXT("Drag Scale/Life is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
		}
		else if (Args.FindEnabledModule(UParticleModuleAccelerationDrag::StaticClass()) == nullptr)
		{
			Args.EmitterContext->Log(TEXT("Drag Scale/Life has no Drag module to scale; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAccelerationDragConverter()
{
	return MakeUnique<FCascadeAccelerationDragConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAccelerationDragScaleOverLifeConverter()
{
	return MakeUnique<FCascadeAccelerationDragScaleOverLifeConverter>();
}
