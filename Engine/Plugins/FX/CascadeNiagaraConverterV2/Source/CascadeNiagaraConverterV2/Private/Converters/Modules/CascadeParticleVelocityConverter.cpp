// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModuleRequired.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"

class FCascadeParticleVelocityConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVelocity::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleVelocityConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVelocity* Module = CastChecked<UParticleModuleVelocity>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		const bool bWorldSpace = Module->bInWorldSpace;

		bool bNeedSolver = false;

		if (!DistributionAlwaysEqualsFloat(Module->StartVelocity.Distribution, 0.0f))
		{
			bNeedSolver = true;
			// AddModuleScript (not FindOrAdd) so stacked Velocity modules each add and compose, rather than the second
			// deduping onto the first.
			UCascadeConvScriptContext* AddVelocityScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity), FCascadeConvScriptVersion(1, 2)));
			Emitter->AddModuleScript(TEXT("AddVelocityInCone"), AddVelocityScript, ECascadeConvScriptExecutionCategory::ParticleSpawn);
			UCascadeConvScriptInput* VelocityInput = CreateScriptInputForDistribution(Module->StartVelocity.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
			if (bWorldSpace)
			{
				AddVelocityScript->SetParameter(TEXT("Rotation Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("World")));
			}
			else
			{
				VelocityInput = Utils::RotateByEmitterRotation(VelocityInput, Args.RequiredModule);
			}
			AddVelocityScript->SetParameter(TEXT("Velocity"), VelocityInput);
		}

		if (!DistributionAlwaysEqualsFloat(Module->StartVelocityRadial.Distribution, 0.0f))
		{
			bNeedSolver = true;
			// Radial velocity = velocity away from a point; use AddVelocityFromPoint (which has "Velocity Strength").
			UCascadeConvScriptContext* PointForceScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocityFromPoint)));
			Emitter->AddModuleScript(TEXT("PointForce"), PointForceScript, ECascadeConvScriptExecutionCategory::ParticleSpawn);
			PointForceScript->SetParameter(TEXT("Velocity Strength"), CreateScriptInputForDistribution(Module->StartVelocityRadial.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));

			// Cascade radiates from the emitter origin (EmitterToSimulation.GetOrigin()), not the component origin.
			const FVector EmitterOrigin = Args.RequiredModule != nullptr ? Args.RequiredModule->EmitterOrigin : FVector::ZeroVector;
			if (EmitterOrigin != FVector::ZeroVector)
			{
				PointForceScript->SetParameter(TEXT("Origin Offset"), CreateScriptInputVector(EmitterOrigin));
				PointForceScript->SetParameter(TEXT("Origin Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
			}
		}

		if (bNeedSolver)
		{
			Emitter->FindOrAddModuleScript(
				TEXT("SolveForcesAndVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeParticleVelocityConverter()
{
	return MakeUnique<FCascadeParticleVelocityConverter>();
}
