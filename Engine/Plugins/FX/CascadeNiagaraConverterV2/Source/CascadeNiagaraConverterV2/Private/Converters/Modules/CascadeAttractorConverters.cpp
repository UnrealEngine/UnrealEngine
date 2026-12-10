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
#include "Particles/ParticleModuleRequired.h"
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

namespace CascadeAttractorConvertersPrivate
{
	UCascadeConvScriptInput* MakeBinaryOp(const TCHAR* ScriptPath, UCascadeConvScriptInput* A, UCascadeConvScriptInput* B, ECascadeConvScriptInputType OutputType)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(ScriptPath)));
		Script->SetParameter(TEXT("A"), A);
		Script->SetParameter(TEXT("B"), B);
		return CreateScriptInputDynamic(Script, OutputType);
	}

	UCascadeConvScriptInput* MakeVectorLength(UCascadeConvScriptInput* Vector)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* LengthScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
		LengthScript->SetParameter(TEXT("Vector"), Vector);
		return CreateScriptInputDynamic(LengthScript, ECascadeConvScriptInputType::Float);
	}

	UCascadeConvScriptInput* MakeClampedFloat(UCascadeConvScriptInput* Value, float Min, float Max)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* ClampScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
		ClampScript->SetParameter(TEXT("Float"), Value);
		ClampScript->SetParameter(TEXT("Min"), CreateScriptInputFloat(Min));
		ClampScript->SetParameter(TEXT("Max"), CreateScriptInputFloat(Max));
		return CreateScriptInputDynamic(ClampScript, ECascadeConvScriptInputType::Float);
	}

	// A component-space point moved into simulation space, scale included.
	UCascadeConvScriptInput* MakeLocalPointInSimulation(UCascadeConvScriptInput* PointInput)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* PointPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		PointPosScript->SetParameter(TEXT("Input Position"), PointInput);
		UCascadeConvScriptContext* PointSimScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformPosition)));
		PointSimScript->SetParameter(TEXT("Position"), CreateScriptInputDynamic(PointPosScript, ECascadeConvScriptInputType::Position));
		PointSimScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		PointSimScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
		PointSimScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(true));
		UCascadeConvScriptContext* PointVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		PointVecScript->SetParameter(TEXT("Input Position"), CreateScriptInputDynamic(PointSimScript, ECascadeConvScriptInputType::Position));
		return CreateScriptInputDynamic(PointVecScript, ECascadeConvScriptInputType::Vec3);
	}
}

// Rebuilds UParticleModuleAttractorPoint::Update: a constant pull inside the range, no falloff.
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

		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("CascadePointAttractorCount"));
		const FString Suffix = InstanceIndex == 0 ? FString() : FString::Printf(TEXT("%d"), InstanceIndex + 1);
		FAttractorValues Values;
		Values.PointName = TEXT("Emitter.CascadePointAttractorPosition") + Suffix;
		Values.RangeName = TEXT("Emitter.CascadePointAttractorRange") + Suffix;
		Values.StrengthName = TEXT("Particles.CascadePointAttractorStrength") + Suffix;
		Values.bComponentFrame = !(Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace) && !Module->bUseWorldSpacePosition;

		// Cascade samples the point and range once per update and the strength once per particle, so each is stored once and read back.
		Emitter->SetParameterDirectly(Values.PointName, CreateScriptInputForDistribution(Module->Position.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::EmitterUpdate);
		Emitter->SetParameterDirectly(Values.RangeName, CreateScriptInputForDistribution(Module->Range.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::EmitterUpdate);
		Emitter->SetParameterDirectly(Values.StrengthName, MakeStrength(*Module, Values), ECascadeConvScriptExecutionCategory::ParticleUpdate);

		if (Module->bAffectBaseVelocity)
		{
			const FString ScriptName = TEXT("PointAttractor") + Suffix;
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				ScriptName,
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			EnsureSolveForcesAndVelocity(Emitter);
			Script->SetParameter(TEXT("Acceleration"), MakeAcceleration(*Module, Values));
			Script->SetParameter(TEXT("Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
			return;
		}

		// Cascade resets Velocity to BaseVelocity every update, so without Affect Base Velocity the push only moves the particle
		// for the update it is applied in: Push * DeltaTime^2.
		UCascadeConvScriptInput* DeltaTimeSquared = CascadeAttractorConvertersPrivate::MakeBinaryOp(CascadeConvPaths::DI_MultiplyFloat, CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float), CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float), ECascadeConvScriptInputType::Float);
		UCascadeConvScriptContext* StepScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
		StepScript->SetParameter(TEXT("Vector"), MakeAcceleration(*Module, Values));
		StepScript->SetParameter(TEXT("Float"), DeltaTimeSquared);
		UCascadeConvScriptContext* PositionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
		PositionScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		PositionScript->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(StepScript, ECascadeConvScriptInputType::Vec3));
		Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(PositionScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}

private:
	struct FAttractorValues
	{
		FString PointName;
		FString RangeName;
		FString StrengthName;
		bool bComponentFrame = false;
	};

	static UCascadeConvScriptInput* MakeOffsetToPoint(const FAttractorValues& Values)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		UCascadeConvScriptInput* PointInput = CreateScriptInputLinkedParameter(Values.PointName, ECascadeConvScriptInputType::Vec3);
		if (Values.bComponentFrame)
		{
			PointInput = MakeLocalPointInSimulation(PointInput);
		}
		UCascadeConvScriptContext* ParticleVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		ParticleVecScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		return MakeBinaryOp(CascadeConvPaths::DI_SubtractVector, PointInput, CreateScriptInputDynamic(ParticleVecScript, ECascadeConvScriptInputType::Vec3), ECascadeConvScriptInputType::Vec3);
	}

	// Cascade's scale stays (1,1,1) outside the component frame, so the range still grows by its length.
	static UCascadeConvScriptInput* MakeScaleSize(bool bComponentFrame)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		if (bComponentFrame)
		{
			return MakeVectorLength(CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Scale"), ECascadeConvScriptInputType::Vec3));
		}
		return CreateScriptInputFloat(static_cast<float>(FVector::OneVector.Size()));
	}

	static UCascadeConvScriptInput* MakeRange(const FAttractorValues& Values)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		UCascadeConvScriptInput* RangeInput = CreateScriptInputLinkedParameter(Values.RangeName, ECascadeConvScriptInputType::Float);
		return MakeBinaryOp(CascadeConvPaths::DI_MultiplyFloat, RangeInput, MakeScaleSize(Values.bComponentFrame), ECascadeConvScriptInputType::Float);
	}

	static UCascadeConvScriptInput* MakeStrength(const UParticleModuleAttractorPoint& Module, const FAttractorValues& Values)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		UCascadeConvScriptInput* StrengthInput = nullptr;
		if (Module.StrengthByDistance)
		{
			// Indexed by (Range - Distance) / Range; the clamp keeps a zero range finite, and the range mask zeroes it.
			UCascadeConvScriptInput* DistanceRatio = MakeBinaryOp(CascadeConvPaths::DI_DivideFloat, MakeVectorLength(MakeOffsetToPoint(Values)), MakeClampedFloat(MakeRange(Values), UE_KINDA_SMALL_NUMBER, UE_BIG_NUMBER), ECascadeConvScriptInputType::Float);
			UCascadeConvScriptInput* NegatedRatio = MakeBinaryOp(CascadeConvPaths::DI_MultiplyFloat, DistanceRatio, CreateScriptInputFloat(-1.0f), ECascadeConvScriptInputType::Float);
			FDistributionConversionOptions Options;
			Options.CurveIndex.Set<UCascadeConvScriptInput*>(MakeBinaryOp(CascadeConvPaths::DI_AddFloats, CreateScriptInputFloat(1.0f), NegatedRatio, ECascadeConvScriptInputType::Float));
			StrengthInput = CreateScriptInputForDistribution(Module.Strength.Distribution, Options);
		}
		else
		{
			StrengthInput = CreateScriptInputForDistribution(Module.Strength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		}
		if (Values.bComponentFrame)
		{
			StrengthInput = MakeBinaryOp(CascadeConvPaths::DI_MultiplyFloat, StrengthInput, MakeScaleSize(true), ECascadeConvScriptInputType::Float);
		}
		return StrengthInput;
	}

	// Offset * InRange * Strength / Distance; VectorLengthSafe keeps a particle on the point from dividing by zero.
	static UCascadeConvScriptInput* MakePush(const FAttractorValues& Values)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		UCascadeConvScriptContext* InRangeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		InRangeScript->SetParameter(TEXT("A"), MakeRange(Values));
		InRangeScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than Or Equal To")));
		InRangeScript->SetParameter(TEXT("B"), MakeVectorLength(MakeOffsetToPoint(Values)));
		UCascadeConvScriptContext* InRangeFloatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeCustomFloatFromBool)));
		InRangeFloatScript->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(InRangeScript, ECascadeConvScriptInputType::Bool));
		InRangeFloatScript->SetParameter(TEXT("True Float"), CreateScriptInputFloat(1.0f));
		InRangeFloatScript->SetParameter(TEXT("False Float"), CreateScriptInputFloat(0.0f));

		UCascadeConvScriptInput* StrengthInput = CreateScriptInputLinkedParameter(Values.StrengthName, ECascadeConvScriptInputType::Float);
		UCascadeConvScriptInput* MaskedStrength = MakeBinaryOp(CascadeConvPaths::DI_MultiplyFloat, StrengthInput, CreateScriptInputDynamic(InRangeFloatScript, ECascadeConvScriptInputType::Float), ECascadeConvScriptInputType::Float);
		UCascadeConvScriptInput* PerUnitOffset = MakeBinaryOp(CascadeConvPaths::DI_DivideFloat, MaskedStrength, MakeVectorLength(MakeOffsetToPoint(Values)), ECascadeConvScriptInputType::Float);

		UCascadeConvScriptContext* PushScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
		PushScript->SetParameter(TEXT("Vector"), MakeOffsetToPoint(Values));
		PushScript->SetParameter(TEXT("Float"), PerUnitOffset);
		return CreateScriptInputDynamic(PushScript, ECascadeConvScriptInputType::Vec3);
	}

	// Cascade clamps the push direction per axis after flipping it for a negative strength, so the scaled push clamps the same way.
	static UCascadeConvScriptInput* MakeAxisClamped(const FAttractorValues& Values, const TCHAR* Channel, bool bNegative, bool bPositive)
	{
		using namespace CascadeConv;
		using namespace CascadeAttractorConvertersPrivate;

		UCascadeConvScriptContext* ChannelScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
		ChannelScript->SetParameter(TEXT("Vector"), MakePush(Values));
		ChannelScript->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vector3Channels, Channel));
		return MakeClampedFloat(CreateScriptInputDynamic(ChannelScript, ECascadeConvScriptInputType::Float), bNegative ? -UE_BIG_NUMBER : 0.0f, bPositive ? UE_BIG_NUMBER : 0.0f);
	}

	static UCascadeConvScriptInput* MakeAcceleration(const UParticleModuleAttractorPoint& Module, const FAttractorValues& Values)
	{
		using namespace CascadeConv;

		const bool bAllAxes = Module.Negative_X && Module.Negative_Y && Module.Negative_Z && Module.Positive_X && Module.Positive_Y && Module.Positive_Z;
		if (bAllAxes)
		{
			return MakePush(Values);
		}
		UCascadeConvScriptContext* ClampedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector)));
		ClampedScript->SetParameter(TEXT("X"), MakeAxisClamped(Values, TEXT("X"), Module.Negative_X, Module.Positive_X));
		ClampedScript->SetParameter(TEXT("Y"), MakeAxisClamped(Values, TEXT("Y"), Module.Negative_Y, Module.Positive_Y));
		ClampedScript->SetParameter(TEXT("Z"), MakeAxisClamped(Values, TEXT("Z"), Module.Negative_Z, Module.Positive_Z));
		return CreateScriptInputDynamic(ClampedScript, ECascadeConvScriptInputType::Vec3);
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
			PointInput = CascadeAttractorConvertersPrivate::MakeLocalPointInSimulation(PointInput);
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
