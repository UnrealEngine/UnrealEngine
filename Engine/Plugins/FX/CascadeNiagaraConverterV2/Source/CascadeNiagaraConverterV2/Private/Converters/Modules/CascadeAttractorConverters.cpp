// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Attractor/ParticleModuleAttractorLine.h"
#include "Particles/Attractor/ParticleModuleAttractorParticle.h"
#include "Particles/Attractor/ParticleModuleAttractorPoint.h"
#include "Particles/Attractor/ParticleModuleAttractorPointGravity.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldLocal.h"

namespace
{
	void EnsureSolveForcesAndVelocity(UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
}

class FCascadeAttractorPointConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorPoint::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadePointAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorPoint* Module = CastChecked<UParticleModuleAttractorPoint>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("PointAttractor"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_PointAttractor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		Script->SetParameter(TEXT("AttractorPosition"), CreateScriptInputForDistribution(Module->Position.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("AttractionStrength"), CreateScriptInputForDistribution(Module->Strength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Attraction Radius"), CreateScriptInputForDistribution(Module->Range.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Falloff Exponent"), CreateScriptInputFloat(0.1f));
	}
};

class FCascadeAttractorLineConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorLine::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLineAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorLine* Module = CastChecked<UParticleModuleAttractorLine>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("LineAttractor"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LineAttractor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		// Note: This does not map correctly to Cascade see UParticleModuleAttractorLine::Update
		Script->SetParameter(TEXT("Line Start"), CreateScriptInputVector(Module->EndPoint0));
		Script->SetParameter(TEXT("Line End"), CreateScriptInputVector(Module->EndPoint1));
		Script->SetParameter(TEXT("Attraction Strength"), CreateScriptInputForDistribution(Module->Strength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Attraction Falloff"), CreateScriptInputForDistribution(Module->Range.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), true, true);
	}
};

// No Niagara equivalent; logs a warning so the dropped module is visible.
class FCascadeAttractorParticleConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorParticle::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		Args.EmitterContext->Log(
			TEXT("Failed to convert module particle attractor force: Niagara does not provide an equivalent module."),
			ENiagaraMessageSeverity::Warning);
	}
};

// Point Gravity attractor — accelerates particles toward a point. Maps onto the same PointAttractionForce module.
class FCascadeAttractorPointGravityConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorPointGravity::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadePointGravityAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorPointGravity* Module = CastChecked<UParticleModuleAttractorPointGravity>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade only applies Point Gravity on GPU emitters (it has no CPU Spawn/Update; it just feeds GPU build
		// info). On a CPU emitter it is silently ignored, so do the same here.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Emitter->Log(TEXT("Point Gravity is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		// Cascade's GPU simulation (ComputeAttractionForce in ParticleSimulationShader.usf) accelerates by
		// Strength * Radius^2 / max(Distance^2, Radius^2) toward the component-space Position, with no outer limit.
		// Point Attraction Force only acts inside its radius and grows without bound toward the centre.
		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("PointGravity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		// The GPU sim uses an identity component transform for the point when a local vector field ignores it (ParticleGpuSimulation.cpp).
		const bool bIgnoreComponentTransform = Args.AllModules.ContainsByPredicate([](const UParticleModule* Candidate)
		{
			const UParticleModuleVectorFieldLocal* VectorField = Cast<UParticleModuleVectorFieldLocal>(Candidate);
			return VectorField != nullptr && VectorField->bEnabled && VectorField->bIgnoreComponentTransform;
		});
		Script->SetParameter(TEXT("Acceleration"), MakeGravityAcceleration(*Module, bIgnoreComponentTransform));
		Script->SetParameter(TEXT("Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
	}

private:
	// The shader's direction to the attractor, nudged up so a particle on the point still has one. Cascade moves the point
	// by the component transform unless the emitter is local space or its local vector field ignores the component transform.
	static UCascadeConvScriptInput* MakeDirectionToPoint(const UParticleModuleAttractorPointGravity& Module, bool bIgnoreComponentTransform)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* PointInput = CreateScriptInputVector(Module.Position);
		if (!bIgnoreComponentTransform)
		{
			UCascadeConvScriptContext* PointPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
			PointPosScript->SetParameter(TEXT("Input Position"), PointInput);
			UCascadeConvScriptContext* PointSimScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformPosition)));
			PointSimScript->SetParameter(TEXT("Position"), CreateScriptInputDynamic(PointPosScript, ECascadeConvScriptInputType::Position));
			PointSimScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
			PointSimScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
			PointSimScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(true));
			UCascadeConvScriptContext* PointVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
			PointVecScript->SetParameter(TEXT("Input Position"), CreateScriptInputDynamic(PointSimScript, ECascadeConvScriptInputType::Position));
			PointInput = CreateScriptInputDynamic(PointVecScript, ECascadeConvScriptInputType::Vec3);
		}

		UCascadeConvScriptContext* ParticleVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		ParticleVecScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));

		UCascadeConvScriptContext* DirectionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		DirectionScript->SetParameter(TEXT("A"), PointInput);
		DirectionScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(ParticleVecScript, ECascadeConvScriptInputType::Vec3));

		UCascadeConvScriptContext* NudgeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
		NudgeScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(DirectionScript, ECascadeConvScriptInputType::Vec3));
		NudgeScript->SetParameter(TEXT("B"), CreateScriptInputVector(FVector(0.0, 0.0, 0.0001)));
		return CreateScriptInputDynamic(NudgeScript, ECascadeConvScriptInputType::Vec3);
	}

	static UCascadeConvScriptInput* MakeLength(UCascadeConvScriptInput* Vector)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* LengthScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
		LengthScript->SetParameter(TEXT("Vector"), Vector);
		return CreateScriptInputDynamic(LengthScript, ECascadeConvScriptInputType::Float);
	}

	// Direction * Strength * Radius^2 / (|Direction| * max(|Direction|^2, Radius^2)).
	static UCascadeConvScriptInput* MakeGravityAcceleration(const UParticleModuleAttractorPointGravity& Module, bool bIgnoreComponentTransform)
	{
		using namespace CascadeConv;

		const float RadiusSq = Module.Radius * Module.Radius;

		UCascadeConvScriptContext* DistanceSqScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		DistanceSqScript->SetParameter(TEXT("A"), MakeLength(MakeDirectionToPoint(Module, bIgnoreComponentTransform)));
		DistanceSqScript->SetParameter(TEXT("B"), MakeLength(MakeDirectionToPoint(Module, bIgnoreComponentTransform)));

		UCascadeConvScriptContext* ClampedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
		ClampedScript->SetParameter(TEXT("Float"), CreateScriptInputDynamic(DistanceSqScript, ECascadeConvScriptInputType::Float));
		ClampedScript->SetParameter(TEXT("Min"), CreateScriptInputFloat(RadiusSq));
		ClampedScript->SetParameter(TEXT("Max"), CreateScriptInputFloat(UE_BIG_NUMBER));

		UCascadeConvScriptContext* DenominatorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		DenominatorScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(ClampedScript, ECascadeConvScriptInputType::Float));
		DenominatorScript->SetParameter(TEXT("B"), MakeLength(MakeDirectionToPoint(Module, bIgnoreComponentTransform)));

		UCascadeConvScriptContext* StrengthScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
		StrengthScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(Module.StrengthRaw.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		StrengthScript->SetParameter(TEXT("B"), CreateScriptInputFloat(RadiusSq));

		UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		ScaleScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(StrengthScript, ECascadeConvScriptInputType::Float));
		ScaleScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(DenominatorScript, ECascadeConvScriptInputType::Float));

		UCascadeConvScriptContext* AccelerationScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
		AccelerationScript->SetParameter(TEXT("Vector"), MakeDirectionToPoint(Module, bIgnoreComponentTransform));
		AccelerationScript->SetParameter(TEXT("Float"), CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float));
		return CreateScriptInputDynamic(AccelerationScript, ECascadeConvScriptInputType::Vec3);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorPointConverter()
{
	return MakeUnique<FCascadeAttractorPointConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorPointGravityConverter()
{
	return MakeUnique<FCascadeAttractorPointGravityConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorLineConverter()
{
	return MakeUnique<FCascadeAttractorLineConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorParticleConverter()
{
	return MakeUnique<FCascadeAttractorParticleConverter>();
}
