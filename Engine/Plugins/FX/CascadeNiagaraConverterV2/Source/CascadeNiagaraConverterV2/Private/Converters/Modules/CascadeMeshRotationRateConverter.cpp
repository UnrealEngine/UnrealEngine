// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModuleRequired.h"
#include "Particles/Rotation/ParticleModuleMeshRotation.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRate.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateMultiplyLife.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateOverLife.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"

namespace CascadeMeshRotationRateConverterPrivate
{
	UCascadeConvScriptInput* MakeEulerChannel(const TCHAR* Channel)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* ChannelScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
		ChannelScript->SetParameter(TEXT("Vector"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_CascadeMeshRotationEuler.ToString(), ECascadeConvScriptInputType::Vec3));
		ChannelScript->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vector3Channels, Channel));
		return CreateScriptInputDynamic(ChannelScript, ECascadeConvScriptInputType::Float);
	}

	// Cascade draws FRotator::MakeFromEuler of the summed start rotation and integrated rate, after the type data's pre-rotation.
	UCascadeConvScriptInput* MakeEulerOrientation(bool bInheritParent)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* QuatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeQuaternion)));
		QuatScript->SetParameter(TEXT("Quaternion From"), CreateScriptInputInt(CascadeConvPaths::MakeQuaternionFromXYZ));
		QuatScript->SetParameter(TEXT("Angle Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Normalized Angle (0-1)")));
		QuatScript->SetParameter(TEXT("X"), MakeEulerChannel(TEXT("X")));
		QuatScript->SetParameter(TEXT("Y"), MakeEulerChannel(TEXT("Y")));
		QuatScript->SetParameter(TEXT("Z"), MakeEulerChannel(TEXT("Z")));
		UCascadeConvScriptInput* RotationInput = CreateScriptInputDynamic(QuatScript, ECascadeConvScriptInputType::Quaternion);

		if (bInheritParent)
		{
			UCascadeConvScriptContext* OwnerScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
			OwnerScript->SetParameter(TEXT("Quaternion A"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_CascadeMeshOwnerRotation.ToString(), ECascadeConvScriptInputType::Quaternion));
			OwnerScript->SetParameter(TEXT("Quaternion B"), RotationInput);
			RotationInput = CreateScriptInputDynamic(OwnerScript, ECascadeConvScriptInputType::Quaternion);
		}

		UCascadeConvScriptContext* ComposeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyQuaternions)));
		ComposeScript->SetParameter(TEXT("Quaternion A"), RotationInput);
		ComposeScript->SetParameter(TEXT("Quaternion B"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_CascadeMeshPreRotation.ToString(), ECascadeConvScriptInputType::Quaternion));
		return CreateScriptInputDynamic(ComposeScript, ECascadeConvScriptInputType::Quaternion);
	}

	bool InheritsParentRotation(const FFXModuleConverterArgs& Args)
	{
		for (const UParticleModule* Module : Args.AllModules)
		{
			const UParticleModuleMeshRotation* MeshRotation = Cast<UParticleModuleMeshRotation>(Module);
			if (MeshRotation != nullptr && MeshRotation->bEnabled && MeshRotation->bInheritParent)
			{
				return true;
			}
		}
		return false;
	}

	// Rebuilds the orientation from the accumulated euler at the end of spawn and update, after every rate module has run.
	void AddEulerOrientation(const FFXModuleConverterArgs& Args)
	{
		using namespace CascadeConv;

		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		const bool bInheritParent = InheritsParentRotation(Args);
		const FString EulerName = CascadeConvPaths::Attr_CascadeMeshRotationEuler.ToString();
		const FString OrientationName = TEXT("Particles.MeshOrientation");

		if (Args.FindEnabledModule(UParticleModuleMeshRotation::StaticClass()) == nullptr)
		{
			Emitter->SetParameterAtEnd(EulerName, CreateScriptInputVector(FVector::ZeroVector), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		}
		// In rate mode only the type data's pre-rotation composes into the spawn orientation.
		Emitter->SetParameterAtEnd(CascadeConvPaths::Attr_CascadeMeshPreRotation.ToString(), CreateScriptInputLinkedParameter(OrientationName, ECascadeConvScriptInputType::Quaternion), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		Emitter->SetParameterAtEnd(OrientationName, MakeEulerOrientation(bInheritParent), ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptContext* StepScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
		StepScript->SetParameter(TEXT("Vector"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRate"), ECascadeConvScriptInputType::Vec3));
		StepScript->SetParameter(TEXT("Float"), CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float));
		UCascadeConvScriptContext* AccumulateScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
		AccumulateScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(EulerName, ECascadeConvScriptInputType::Vec3));
		AccumulateScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(StepScript, ECascadeConvScriptInputType::Vec3));
		Emitter->SetParameterAtEnd(EulerName, CreateScriptInputDynamic(AccumulateScript, ECascadeConvScriptInputType::Vec3), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		Emitter->SetParameterAtEnd(OrientationName, MakeEulerOrientation(bInheritParent), ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
}

bool CascadeConvMeshRotation::SkipForMeshFacing(const FFXModuleConverterArgs& Args)
{
	// FDynamicMeshEmitterData::CalculateParticleTransform only uses the rotation payload when neither applies.
	const UParticleModuleTypeDataMesh* Mesh = Cast<UParticleModuleTypeDataMesh>(Args.TypeDataModule);
	if (Mesh == nullptr)
	{
		return false;
	}
	const bool bLockedAxis = Mesh->AxisLockOption >= EPAL_X && Mesh->AxisLockOption <= EPAL_NEGATIVE_Z;
	const bool bTypeSpecific = Args.RequiredModule != nullptr && Args.RequiredModule->ScreenAlignment == PSA_TypeSpecific;
	if (!Mesh->bCameraFacing && !bLockedAxis && !bTypeSpecific)
	{
		return false;
	}
	Args.EmitterContext->Log(FString::Printf(TEXT("%ls skipped: Cascade ignores mesh rotation on a camera-facing or axis-locked mesh."), *Args.CascadeModule->GetClass()->GetName()), ENiagaraMessageSeverity::Info, true);
	return true;
}

bool CascadeConvMeshRotation::HasMeshRotationRate(const FFXModuleConverterArgs& Args)
{
	return Args.FindEnabledModule(UParticleModuleMeshRotationRate::StaticClass()) != nullptr
		|| Args.FindEnabledModule(UParticleModuleMeshRotationRateOverLife::StaticClass()) != nullptr
		|| Args.FindEnabledModule(UParticleModuleMeshRotationRateMultiplyLife::StaticClass()) != nullptr;
}

void CascadeConvMeshRotation::EnsureMeshOrientationModules(const FFXModuleConverterArgs& Args, UDistribution* StartRotationRateDistribution)
{
	using namespace CascadeConv;

	UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
	if (Emitter->NextModuleInstanceIndex(TEXT("MeshRotationEulerOrientation")) == 0)
	{
		CascadeMeshRotationRateConverterPrivate::AddEulerOrientation(Args);
	}

	// Over-life modules without a base rate each ask for the zero base; resetting it again would drop the earlier modules' rates.
	if (StartRotationRateDistribution == nullptr && Emitter->NextModuleInstanceIndex(TEXT("MeshRotationRateZeroBase")) > 0)
	{
		return;
	}

	UCascadeConvScriptInput* BaseLink;
	if (StartRotationRateDistribution != nullptr)
	{
		Emitter->SetParameterDirectly(TEXT("Particles.MeshRotationRateBase"), CreateScriptInputForDistribution(StartRotationRateDistribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		BaseLink = CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRateBase"), ECascadeConvScriptInputType::Vec3);
	}
	else
	{
		BaseLink = CreateScriptInputVector(FVector::ZeroVector);
	}

	Emitter->SetParameterDirectly(TEXT("Particles.MeshRotationRate"), BaseLink, ECascadeConvScriptExecutionCategory::ParticleUpdate);
}

class FCascadeMeshRotationRateConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshRotationRate::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshRotationRateConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		if (CascadeConvMeshRotation::SkipForMeshFacing(Args))
		{
			return;
		}
		UParticleModuleMeshRotationRate* Module = CastChecked<UParticleModuleMeshRotationRate>(Args.CascadeModule);
		CascadeConvMeshRotation::EnsureMeshOrientationModules(Args, Module->StartRotationRate.Distribution);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationRateConverter()
{
	return MakeUnique<FCascadeMeshRotationRateConverter>();
}
