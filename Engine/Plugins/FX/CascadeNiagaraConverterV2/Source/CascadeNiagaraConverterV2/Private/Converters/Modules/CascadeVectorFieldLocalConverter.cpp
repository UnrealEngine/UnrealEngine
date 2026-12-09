// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeVectorFieldScaleShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceVectorField.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldLocal.h"
#include "Particles/VectorField/ParticleModuleVectorFieldRotation.h"
#include "Particles/VectorField/ParticleModuleVectorFieldRotationRate.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScale.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScaleOverLife.h"

// Local Vector Field -> the bespoke CascadeLocalVectorField module, which applies the field as Cascade's GPU simulation does.
class FCascadeVectorFieldLocalConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVectorFieldLocal::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVectorFieldLocalConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVectorFieldLocal* Module = CastChecked<UParticleModuleVectorFieldLocal>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade only samples vector fields on GPU emitters; a CPU emitter ignores the module, so match that.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Emitter->Log(TEXT("Local Vector Field is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		if (Module->VectorField == nullptr)
		{
			Emitter->Log(TEXT("Local Vector Field module has no vector field asset; nothing to convert."), ENiagaraMessageSeverity::Warning);
			return;
		}

		// Cascade leaves out a field whose module and asset intensities multiply to zero, Tightness included.
		if (Module->Intensity * Module->VectorField->Intensity == 0.0f)
		{
			Emitter->Log(TEXT("Local Vector Field has zero intensity, so Cascade doesn't apply it; nothing to convert."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		// Stock Apply Vector Field doesn't reproduce Cascade's Tightness or edge weight, so the bespoke module does EvaluateVectorFields.
		UCascadeConvScriptContext* FieldScript = Emitter->FindOrAddModuleScript(
			TEXT("CascadeLocalVectorField"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeLocalVectorField)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UNiagaraDataInterfaceVectorField* FieldDI = NewObject<UNiagaraDataInterfaceVectorField>();
		FieldDI->Field = Module->VectorField;
		FieldDI->bTileX = Module->bTileX != 0;
		FieldDI->bTileY = Module->bTileY != 0;
		FieldDI->bTileZ = Module->bTileZ != 0;
		FieldScript->SetParameter(TEXT("VectorField"), CreateScriptInputDI(FieldDI));
		FieldScript->SetParameter(TEXT("Intensity"), MakeIntensity(Args, *Module));
		FieldScript->SetParameter(TEXT("Tightness"), CreateScriptInputFloat(Module->Tightness));
		FieldScript->SetParameter(TEXT("RelativeTranslation"), CreateScriptInputVector(Module->RelativeTranslation));
		FieldScript->SetParameter(TEXT("RelativeRotation"), CreateScriptInputVector(Module->RelativeRotation.Euler()));
		FieldScript->SetParameter(TEXT("RelativeScale"), CreateScriptInputVector(Module->RelativeScale3D));

		// Cascade turns the field by Rotation Rate, in turns per second summed over modules.
		FVector RotationRate = FVector::ZeroVector;
		for (const UParticleModule* SiblingModule : Args.AllModules)
		{
			const UParticleModuleVectorFieldRotationRate* RateModule = Cast<UParticleModuleVectorFieldRotationRate>(SiblingModule);
			if (RateModule != nullptr && RateModule->bEnabled)
			{
				RotationRate += RateModule->RotationRate;
			}
		}
		FieldScript->SetParameter(TEXT("RotationRate"), CreateScriptInputVector(RotationRate));
		if (UCascadeConvScriptInput* InitialRotation = MakeInitialRotation(Args))
		{
			FieldScript->SetParameter(TEXT("InitialRotation"), InitialRotation);
		}

		// Cascade places the field in the component's frame only for world-space emitters that don't ignore it.
		const bool bLocalSpace = Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace;
		FieldScript->SetParameter(TEXT("UseComponentTransform"), CreateScriptInputBool(!bLocalSpace && !Module->bIgnoreComponentTransform));

		// Applying a force needs the force solver.
		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}

private:
	// Cascade picks the field's starting rotation once per emitter instance, lerping the last VF Rotation module's range in turns by one random.
	UCascadeConvScriptInput* MakeInitialRotation(const FFXModuleConverterArgs& Args)
	{
		using namespace CascadeConv;

		const UParticleModuleVectorFieldRotation* RotationModule = nullptr;
		for (const UParticleModule* SiblingModule : Args.AllModules)
		{
			const UParticleModuleVectorFieldRotation* Candidate = Cast<UParticleModuleVectorFieldRotation>(SiblingModule);
			if (Candidate != nullptr && Candidate->bEnabled)
			{
				RotationModule = Candidate;
			}
		}

		if (RotationModule == nullptr)
		{
			return nullptr;
		}
		if (RotationModule->MinInitialRotation == RotationModule->MaxInitialRotation)
		{
			return CreateScriptInputVector(RotationModule->MinInitialRotation * 360.0f);
		}

		UCascadeConvScriptContext* Random = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RandomRangeFloat), FCascadeConvScriptVersion(1, 0)));
		Random->SetParameter(TEXT("Minimum"), CreateScriptInputFloat(0.0f));
		Random->SetParameter(TEXT("Maximum"), CreateScriptInputFloat(1.0f));

		UCascadeConvScriptContext* Lerp = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_LerpVector)));
		Lerp->SetParameter(TEXT("A"), CreateScriptInputVector(RotationModule->MinInitialRotation * 360.0f));
		Lerp->SetParameter(TEXT("B"), CreateScriptInputVector(RotationModule->MaxInitialRotation * 360.0f));
		Lerp->SetParameter(TEXT("Alpha"), CreateScriptInputDynamic(Random, ECascadeConvScriptInputType::Float));

		const TCHAR* const InitialRotationName = TEXT("Emitter.CascadeVectorFieldInitialRotation");
		Args.EmitterContext->SetParameterDirectly(InitialRotationName, CreateScriptInputDynamic(Lerp, ECascadeConvScriptInputType::Vec3), ECascadeConvScriptExecutionCategory::EmitterSpawn);
		return CreateScriptInputLinkedParameter(InitialRotationName, ECascadeConvScriptInputType::Vec3);
	}

	// The module's and the field asset's intensity times the per-particle spawn scale and over-life curve, evaluated as the field module
	// reads it.
	UCascadeConvScriptInput* MakeIntensity(const FFXModuleConverterArgs& Args, const UParticleModuleVectorFieldLocal& Module)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* Intensity = CreateScriptInputFloat(Module.Intensity * Module.VectorField->Intensity);
		if (Args.FindEnabledModule(UParticleModuleVectorFieldScale::StaticClass()) != nullptr)
		{
			UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			ScaleScript->SetParameter(TEXT("A"), Intensity);
			ScaleScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(CascadeConvVectorFieldScale::AttributeName, ECascadeConvScriptInputType::Float));
			Intensity = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);
		}

		for (UParticleModule* SiblingModule : Args.AllModules)
		{
			UParticleModuleVectorFieldScaleOverLife* OverLifeModule = Cast<UParticleModuleVectorFieldScaleOverLife>(SiblingModule);
			if (OverLifeModule == nullptr || !OverLifeModule->bEnabled)
			{
				continue;
			}

			UCascadeConvScriptContext* OverLifeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			OverLifeScript->SetParameter(TEXT("A"), Intensity);
			OverLifeScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(OverLifeModule->VectorFieldScaleOverLifeRaw.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			Intensity = CreateScriptInputDynamic(OverLifeScript, ECascadeConvScriptInputType::Float);
		}
		return Intensity;
	}
};

// Rotation Rate is applied by CascadeVectorFieldLocalConverter, which turns the field it samples.
class FCascadeVectorFieldRotationRateConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVectorFieldRotationRate::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVectorFieldRotationRateConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const UParticleModuleVectorFieldLocal* VectorField = Cast<UParticleModuleVectorFieldLocal>(Args.FindEnabledModule(UParticleModuleVectorFieldLocal::StaticClass()));
		if (!bGpuEmitter || VectorField == nullptr || VectorField->VectorField == nullptr)
		{
			Args.EmitterContext->Log(TEXT("VF Rotation Rate has no GPU local vector field to turn; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

// VF Rotation is applied by CascadeVectorFieldLocalConverter, which starts the field it samples at this rotation.
class FCascadeVectorFieldRotationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVectorFieldRotation::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVectorFieldRotationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const UParticleModuleVectorFieldLocal* VectorField = Cast<UParticleModuleVectorFieldLocal>(Args.FindEnabledModule(UParticleModuleVectorFieldLocal::StaticClass()));
		if (!bGpuEmitter || VectorField == nullptr || VectorField->VectorField == nullptr)
		{
			Args.EmitterContext->Log(TEXT("VF Rotation has no GPU local vector field to turn; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldLocalConverter()
{
	return MakeUnique<FCascadeVectorFieldLocalConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldRotationConverter()
{
	return MakeUnique<FCascadeVectorFieldRotationConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldRotationRateConverter()
{
	return MakeUnique<FCascadeVectorFieldRotationRateConverter>();
}
