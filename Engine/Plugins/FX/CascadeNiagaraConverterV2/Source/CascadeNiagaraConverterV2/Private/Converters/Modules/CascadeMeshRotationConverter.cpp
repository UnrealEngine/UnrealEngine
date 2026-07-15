// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Rotation/ParticleModuleMeshRotation.h"

using EComp = CascadeConv::FDistributionConversionOptions::EVectorComponent;

// MakeQuaternion "Quaternion From" mode index that selects the X/Y/Z euler inputs (rotation about X, Y, Z axes).
static constexpr int32 GMakeQuaternionFromXYZ = 2;

void CascadeConvMeshRotation::ApplyInitialMeshOrientation(UCascadeConvEmitterContext* Emitter, UDistribution* RollPitchYaw, bool bNormalizedAngle, bool bInheritParent)
{
	using namespace CascadeConv;

	// Cascade rotates about the X/Y/Z axes by the euler components directly, so feed each StartRotation component to
	// MakeQuaternion's matching X/Y/Z input (the mode selected by "Quaternion From").
	auto Component = [&RollPitchYaw](EComp Axis) -> UCascadeConvScriptInput*
	{
		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
		Options.TargetVectorComponent = Axis;
		return CreateScriptInputForDistribution(RollPitchYaw, Options);
	};

	UCascadeConvScriptContext* QuatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeQuaternion)));
	QuatScript->SetParameter(TEXT("Quaternion From"), CreateScriptInputInt(GMakeQuaternionFromXYZ));
	QuatScript->SetParameter(TEXT("Angle Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, bNormalizedAngle ? TEXT("Normalized Angle (0-1)") : TEXT("Degrees")));
	QuatScript->SetParameter(TEXT("X"), Component(EComp::X));
	QuatScript->SetParameter(TEXT("Y"), Component(EComp::Y));
	QuatScript->SetParameter(TEXT("Z"), Component(EComp::Z));
	UCascadeConvScriptInput* QuatInput = CreateScriptInputDynamic(QuatScript, ECascadeConvScriptInputType::Quaternion);

	if (bInheritParent)
	{
		UCascadeConvScriptContext* OwnerScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
		OwnerScript->SetParameter(TEXT("Quaternion A"), QuatInput);
		OwnerScript->SetParameter(TEXT("Quaternion B"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Rotation"), ECascadeConvScriptInputType::Quaternion));
		QuatInput = CreateScriptInputDynamic(OwnerScript, ECascadeConvScriptInputType::Quaternion);
	}

	// Compose onto any orientation already set (so a mesh-typedata RollPitchYaw and a MeshRotation module stack).
	// MeshOrientation starts at identity, so the first writer just yields its own quaternion.
	UCascadeConvScriptContext* ComposeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
	ComposeScript->SetParameter(TEXT("Quaternion A"), QuatInput);
	ComposeScript->SetParameter(TEXT("Quaternion B"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshOrientation"), ECascadeConvScriptInputType::Quaternion));
	Emitter->SetParameterDirectly(TEXT("Particles.MeshOrientation"), CreateScriptInputDynamic(ComposeScript, ECascadeConvScriptInputType::Quaternion), ECascadeConvScriptExecutionCategory::ParticleSpawn);
}

class FCascadeMeshRotationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshRotation::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshRotationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleMeshRotation* Module = CastChecked<UParticleModuleMeshRotation>(Args.CascadeModule);
		// StartRotation is in normalized rotations (0-1); MakeQuaternion's Angle Type handles the conversion.
		CascadeConvMeshRotation::ApplyInitialMeshOrientation(Args.EmitterContext, Module->StartRotation.Distribution, /*bNormalizedAngle*/ true, Module->bInheritParent != 0);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationConverter()
{
	return MakeUnique<FCascadeMeshRotationConverter>();
}
