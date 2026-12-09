// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Collision/ParticleModuleCollision.h"
#include "Particles/Collision/ParticleModuleCollisionBase.h"
#include "Particles/Collision/ParticleModuleCollisionGPU.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

// Conversion of Cascade collision (UParticleModuleCollision / UParticleModuleCollisionGPU, both deriving from
// UParticleModuleCollisionBase). GPU emitters use the Collision module's GPU collision; CPU emitters use Niagara's
// CPU collision (a close-but-not-identical analogue of Cascade's actor collision — better than nothing).
//
// NOTE: the Niagara Collision module input names for restitution/friction are best-effort and should be verified.
class FCascadeCollisionConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleCollisionBase::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeCollisionConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* CollisionScript = Emitter->FindOrAddModuleScript(
			TEXT("Collision"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Collision)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Collision writes its response into velocity and requires the solver after it; don't rely on a force or velocity module adding it.
		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();

		// GPU emitter: select depth buffer vs distance fields via the "GPU Collision Type" static switch.
		if (bGpuEmitter)
		{
			if (UParticleModuleCollisionGPU* GpuModule = Cast<UParticleModuleCollisionGPU>(Args.CascadeModule))
			{
				const bool bDistanceField = GpuModule->CollisionMode == EParticleCollisionMode::DistanceField;
				CollisionScript->SetParameter(TEXT("GPU Collision Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_GPUCollisionType, bDistanceField ? TEXT("GPU Distance Fields") : TEXT("GPU Depth Buffer")));
				CollisionScript->SetParameter(TEXT("Restitution"), CreateScriptInputForDistribution(GpuModule->Resilience.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
				CollisionScript->SetParameter(TEXT("Friction"), CreateScriptInputFloat(GpuModule->Friction));
				CollisionScript->SetParameter(TEXT("Particle Radius Scale"), CreateScriptInputFloat(GpuModule->RadiusScale));
			}
			else
			{
				// Plain (CPU) collision module on a GPU emitter: Cascade GPU sprites default to scene-depth collision.
				CollisionScript->SetParameter(TEXT("GPU Collision Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_GPUCollisionType, TEXT("GPU Depth Buffer")));
			}
			// Niagara kills every particle the depth buffer hides; Cascade only kills one that passes just behind the surface it collides with, which is far rarer.
			CollisionScript->SetParameter(TEXT("Kill Occluded Particles"), CreateScriptInputBool(false));
			return;
		}

		// CPU emitter: the Niagara Collision module runs CPU (scene-trace) collision on a CPU emitter by default.
		// Map Cascade's per-axis DampingFactor (velocity kept after a bounce) onto the single Restitution coefficient.
		if (UParticleModuleCollision* CpuModule = Cast<UParticleModuleCollision>(Args.CascadeModule))
		{
			bool bSuccess = false;
			FVector MinValue, MaxValue;
			GetDistributionMinMaxValues(CpuModule->DampingFactor.Distribution, bSuccess, MinValue, MaxValue);
			CollisionScript->SetParameter(TEXT("Restitution"), CreateScriptInputFloat(bSuccess ? static_cast<float>(MinValue.X) : 1.0f));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeCollisionConverter()
{
	return MakeUnique<FCascadeCollisionConverter>();
}
