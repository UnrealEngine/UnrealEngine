// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Rotation/ParticleModuleMeshRotation.h"

void CascadeConvMeshRotation::ApplyInitialMeshOrientation(UCascadeConvEmitterContext* Emitter, UDistribution* RollPitchYaw, bool bNormalizedAngle, bool bInheritParent)
{
	using namespace CascadeConv;
	using EComp = CascadeConv::FDistributionConversionOptions::EVectorComponent;

	// Cascade rotates about the X/Y/Z axes by the euler components directly, so feed each StartRotation component to
	// MakeQuaternion's matching X/Y/Z input (the mode selected by "Quaternion From").
	auto Component = [&RollPitchYaw](EComp Axis) -> UCascadeConvScriptInput*
	{
		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
		Options.TargetVectorComponent = Axis;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_EmitterLoopedAge); // initial mesh rotation is sampled at spawn by emitter time
		return CreateScriptInputForDistribution(RollPitchYaw, Options);
	};

	UCascadeConvScriptContext* QuatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeQuaternion)));
	QuatScript->SetParameter(TEXT("Quaternion From"), CreateScriptInputInt(CascadeConvPaths::MakeQuaternionFromXYZ));
	QuatScript->SetParameter(TEXT("Angle Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, bNormalizedAngle ? TEXT("Normalized Angle (0-1)") : TEXT("Degrees")));
	QuatScript->SetParameter(TEXT("X"), Component(EComp::X));
	QuatScript->SetParameter(TEXT("Y"), Component(EComp::Y));
	QuatScript->SetParameter(TEXT("Z"), Component(EComp::Z));
	UCascadeConvScriptInput* QuatInput = CreateScriptInputDynamic(QuatScript, ECascadeConvScriptInputType::Quaternion);

	// Cascade adds the component's euler angles to the start rotation. Applying the start rotation first, then the owner's, is the
	// same for a roll-only start rotation, and keeps the mesh pointing along the owner when the roll is random.
	if (bInheritParent)
	{
		UCascadeConvScriptContext* OwnerScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
		OwnerScript->SetParameter(TEXT("Quaternion A"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Rotation"), ECascadeConvScriptInputType::Quaternion));
		OwnerScript->SetParameter(TEXT("Quaternion B"), QuatInput);
		QuatInput = CreateScriptInputDynamic(OwnerScript, ECascadeConvScriptInputType::Quaternion);
	}

	// Compose onto any orientation already set (so a mesh-typedata RollPitchYaw and a MeshRotation module stack).
	// MeshOrientation starts at identity, so the first writer just yields its own quaternion.
	UCascadeConvScriptContext* ComposeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
	ComposeScript->SetParameter(TEXT("Quaternion A"), QuatInput);
	ComposeScript->SetParameter(TEXT("Quaternion B"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshOrientation"), ECascadeConvScriptInputType::Quaternion));
	Emitter->SetParameterDirectly(TEXT("Particles.MeshOrientation"), CreateScriptInputDynamic(ComposeScript, ECascadeConvScriptInputType::Quaternion), ECascadeConvScriptExecutionCategory::ParticleSpawn);
}

void CascadeConvMeshRotation::AddStartRotationEuler(UCascadeConvEmitterContext* Emitter, UDistribution* StartRotation, bool bInheritParent)
{
	using namespace CascadeConv;

	const FString EulerName = CascadeConvPaths::Attr_CascadeMeshRotationEuler.ToString();
	UCascadeConvScriptInput* StartInput = CreateScriptInputForDistribution(StartRotation, CascadeConvPaths::Attr_EmitterLoopedAge);
	if (Emitter->NextModuleInstanceIndex(TEXT("MeshRotationStartEuler")) > 0)
	{
		UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
		AddScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(EulerName, ECascadeConvScriptInputType::Vec3));
		AddScript->SetParameter(TEXT("B"), StartInput);
		StartInput = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Vec3);
	}
	Emitter->SetParameterDirectly(EulerName, StartInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);

	// Cascade adds the owner's euler angles into the sum; Niagara has no quaternion-to-euler input, so the owner applies over it.
	if (bInheritParent)
	{
		Emitter->Log(TEXT("Mesh Rotation inherits the owner's rotation on a spinning mesh: the owner's rotation is applied over the spin rather than added to its euler angles, which differs from Cascade when the owner and the spin turn about different axes."), ENiagaraMessageSeverity::Info, true);
		Emitter->SetParameterDirectly(CascadeConvPaths::Attr_CascadeMeshOwnerRotation.ToString(), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Rotation"), ECascadeConvScriptInputType::Quaternion), ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
}

class FCascadeMeshRotationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshRotation::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshRotationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		if (CascadeConvMeshRotation::SkipForMeshFacing(Args))
		{
			return;
		}
		UParticleModuleMeshRotation* Module = CastChecked<UParticleModuleMeshRotation>(Args.CascadeModule);
		if (CascadeConvMeshRotation::HasMeshRotationRate(Args))
		{
			CascadeConvMeshRotation::AddStartRotationEuler(Args.EmitterContext, Module->StartRotation.Distribution, Module->bInheritParent != 0);
			return;
		}
		// StartRotation is in normalized rotations (0-1); MakeQuaternion's Angle Type handles the conversion.
		CascadeConvMeshRotation::ApplyInitialMeshOrientation(Args.EmitterContext, Module->StartRotation.Distribution, /*bNormalizedAngle*/ true, Module->bInheritParent != 0);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationConverter()
{
	return MakeUnique<FCascadeMeshRotationConverter>();
}
