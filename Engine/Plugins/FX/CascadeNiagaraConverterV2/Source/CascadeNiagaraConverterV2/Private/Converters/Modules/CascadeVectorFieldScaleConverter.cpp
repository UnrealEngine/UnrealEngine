// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeVectorFieldScaleShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScale.h"

// Vector Field Scale -> a per-particle spawn scale composed into Particles.VectorFieldScale (see CascadeVectorFieldScaleShared).
class FCascadeVectorFieldScaleConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVectorFieldScale::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVectorFieldScaleConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVectorFieldScale* Module = CastChecked<UParticleModuleVectorFieldScale>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade only scales vector fields on GPU emitters; a CPU emitter ignores the module, so match that.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Emitter->Log(TEXT("Vector Field Scale is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		CascadeConvVectorFieldScale::EnsureVectorFieldScaleBase(Emitter);

		// Particles.VectorFieldScale *= scale, evaluated at spawn using emitter time (Cascade bakes this into the
		// particle's initial attributes). Stacked scale modules compose the same way (multiplication is commutative).
		UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		MulScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(CascadeConvVectorFieldScale::AttributeName, ECascadeConvScriptInputType::Float));
		MulScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->VectorFieldScaleRaw.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Emitter->SetParameterDirectly(CascadeConvVectorFieldScale::AttributeName, CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Float), ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldScaleConverter()
{
	return MakeUnique<FCascadeVectorFieldScaleConverter>();
}
