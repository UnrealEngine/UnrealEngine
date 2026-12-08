// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModuleRequired.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRate.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"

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

void CascadeConvMeshRotation::EnsureMeshOrientationModules(UCascadeConvEmitterContext* Emitter, UDistribution* StartRotationRateDistribution)
{
	using namespace CascadeConv;

	UCascadeConvScriptContext* MeshOrientScript = Emitter->FindOrAddModuleScript(
		TEXT("UpdateMeshOrientation"),
		FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_UpdateMeshOrientation)),
		ECascadeConvScriptExecutionCategory::ParticleUpdate);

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
	MeshOrientScript->SetParameter(TEXT("Rotation Vector"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRate"), ECascadeConvScriptInputType::Vec3));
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
		CascadeConvMeshRotation::EnsureMeshOrientationModules(Args.EmitterContext, Module->StartRotationRate.Distribution);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationRateConverter()
{
	return MakeUnique<FCascadeMeshRotationRateConverter>();
}
