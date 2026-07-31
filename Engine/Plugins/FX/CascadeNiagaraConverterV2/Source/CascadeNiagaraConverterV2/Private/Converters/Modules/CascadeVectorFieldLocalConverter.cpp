// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeVectorFieldScaleShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceVectorField.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldLocal.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScale.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScaleOverLife.h"

// Local Vector Field -> Sample Vector Field (holds the field asset + transform) feeding Apply Vector Field (force/velocity).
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

		// Sample Vector Field: the field asset + its emitter-relative transform.
		UCascadeConvScriptContext* SampleScript = Emitter->FindOrAddModuleScript(
			TEXT("SampleVectorField"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SampleVectorField)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UNiagaraDataInterfaceVectorField* FieldDI = NewObject<UNiagaraDataInterfaceVectorField>();
		FieldDI->Field = Module->VectorField;
		FieldDI->bTileX = Module->bTileX != 0;
		FieldDI->bTileY = Module->bTileY != 0;
		FieldDI->bTileZ = Module->bTileZ != 0;
		SampleScript->SetParameter(TEXT("VectorField"), CreateScriptInputDI(FieldDI));

		// The Cascade transform is relative to the emitter, so sample in Local space.
		SampleScript->SetParameter(TEXT("FieldCoordinates"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		SampleScript->SetParameter(TEXT("FieldTranslate"), CreateScriptInputVector(Module->RelativeTranslation));
		SampleScript->SetParameter(TEXT("FieldScale"), CreateScriptInputVector(Module->RelativeScale3D));

		if (!Module->RelativeRotation.IsNearlyZero())
		{
			// FieldRotate is a quaternion; build it from the rotator's euler via MakeQuaternion (Roll/Pitch/Yaw -> X/Y/Z axes).
			UCascadeConvScriptContext* QuatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeQuaternion)));
			QuatScript->SetParameter(TEXT("Quaternion From"), CreateScriptInputInt(CascadeConvPaths::MakeQuaternionFromXYZ));
			QuatScript->SetParameter(TEXT("Angle Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Degrees")));
			QuatScript->SetParameter(TEXT("X"), CreateScriptInputFloat(Module->RelativeRotation.Roll));
			QuatScript->SetParameter(TEXT("Y"), CreateScriptInputFloat(Module->RelativeRotation.Pitch));
			QuatScript->SetParameter(TEXT("Z"), CreateScriptInputFloat(Module->RelativeRotation.Yaw));
			SampleScript->SetParameter(TEXT("FieldRotate"), CreateScriptInputDynamic(QuatScript, ECascadeConvScriptInputType::Quaternion));
		}

		// Apply Vector Field: Cascade applies the field as a force, so drive force intensity and leave velocity at 0.
		UCascadeConvScriptContext* ApplyScript = Emitter->FindOrAddModuleScript(
			TEXT("ApplyVectorField"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ApplyVectorField)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Cascade multiplies the field intensity by a per-particle scale (spawn scale * over-life curve); fold it into the
		// force intensity here so it is computed as this module reads it, not written elsewhere in the update stack where
		// ordering isn't guaranteed. Spawn scale is captured per-particle into Particles.VectorFieldScale (order-safe: a
		// spawn attribute); the over-life curve is a pure function of age, so it's evaluated inline. Velocity stays 0.
		UCascadeConvScriptInput* ForceIntensity = CreateScriptInputFloat(Module->Intensity);

		if (Args.FindModule(UParticleModuleVectorFieldScale::StaticClass()) != nullptr)
		{
			UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			ScaleScript->SetParameter(TEXT("A"), ForceIntensity);
			ScaleScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(CascadeConvVectorFieldScale::AttributeName, ECascadeConvScriptInputType::Float));
			ForceIntensity = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);
		}

		for (UParticleModule* SiblingModule : Args.AllModules)
		{
			UParticleModuleVectorFieldScaleOverLife* OverLifeModule = Cast<UParticleModuleVectorFieldScaleOverLife>(SiblingModule);
			if (OverLifeModule == nullptr)
			{
				continue;
			}

			UCascadeConvScriptContext* OverLifeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			OverLifeScript->SetParameter(TEXT("A"), ForceIntensity);
			OverLifeScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(OverLifeModule->VectorFieldScaleOverLifeRaw.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			ForceIntensity = CreateScriptInputDynamic(OverLifeScript, ECascadeConvScriptInputType::Float);
		}

		ApplyScript->SetParameter(TEXT("Vector Field Intensity as Force"), ForceIntensity);
		ApplyScript->SetParameter(TEXT("Vector Field Intensity as Velocity"), CreateScriptInputFloat(0.0f));
		ApplyScript->SetParameter(TEXT("Vector Field Velocity Tightness"), CreateScriptInputFloat(Module->Tightness));

		// Applying a force needs the force solver.
		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		if (Module->bIgnoreComponentTransform || Module->bUseFixDT)
		{
			Emitter->Log(TEXT("Local Vector Field 'Ignore Component Transform' / 'Use Fixed DT' have no Niagara equivalent and were not applied."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldLocalConverter()
{
	return MakeUnique<FCascadeVectorFieldLocalConverter>();
}
