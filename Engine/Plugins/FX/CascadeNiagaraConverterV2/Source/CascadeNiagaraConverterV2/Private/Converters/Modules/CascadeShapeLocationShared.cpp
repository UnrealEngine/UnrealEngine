// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/Modules/CascadeShapeLocationShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

namespace CascadeShapeLocationSharedPrivate
{
	const TCHAR* const GShapeLocationOffset = TEXT("Particles.ShapeLocationOffset");
	const TCHAR* const GShapeLocationFoldedVector = TEXT("Particles.ShapeLocationFoldedVector");

	// Shape Location's ShapeVector is in simulation space, so a world-space emitter's carries the owner's rotation. Cascade
	// works in the emitter's frame.
	UCascadeConvScriptInput* MakeLocalShapeVector(const FString& ShapeVectorName, bool bLocalSpace)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* ShapeVector = CreateScriptInputLinkedParameter(ShapeVectorName, ECascadeConvScriptInputType::Vec3);
		return bLocalSpace ? ShapeVector : Utils::TransformSimulationToLocal(ShapeVector);
	}

	// The local shape vector without the StartLocation offset: Cascade restricts axes before adding the offset.
	UCascadeConvScriptInput* MakeUnoffsetShapeVector(const FString& ShapeVectorName, bool bHasOffset, bool bLocalSpace)
	{
		using namespace CascadeConv;

		UCascadeConvScriptInput* ShapeVector = MakeLocalShapeVector(ShapeVectorName, bLocalSpace);
		if (!bHasOffset)
		{
			return ShapeVector;
		}

		UCascadeConvScriptContext* SubtractScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		SubtractScript->SetParameter(TEXT("A"), ShapeVector);
		SubtractScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(GShapeLocationOffset, ECascadeConvScriptInputType::Vec3));
		return CreateScriptInputDynamic(SubtractScript, ECascadeConvScriptInputType::Vec3);
	}
}

UCascadeConvScriptContext* CascadeConvShapeLocation::AddShapeLocationScript(UCascadeConvEmitterContext* Emitter)
{
	using namespace CascadeConv;

	const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("ShapeLocationChain"));
	const bool bChained = InstanceIndex > 0;
	const FString ModuleName = bChained ? FString::Printf(TEXT("ShapeLocation_%d"), InstanceIndex) : FString(TEXT("ShapeLocation"));

	UCascadeConvScriptContext* ShapeScript = Emitter->FindOrAddModuleScript(
		ModuleName,
		FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LocationShape)),
		ECascadeConvScriptExecutionCategory::ParticleSpawn
	);

	if (bChained)
	{
		ShapeScript->SetPreserveStackOrder(true);
	}

	// The module writes Particles.Position = Shape Origin + shape offset; Shape Origin defaults to the simulation position.
	ShapeScript->SetParameter(TEXT("Shape Origin"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
	// Cascade's emitter-to-simulation transform drops the component scale.
	if (Utils::EmulatesCascadeOwnerScale())
	{
		ShapeScript->SetParameter(TEXT("Scale Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ScaleMode, TEXT("None")));
	}

	return ShapeScript;
}

void CascadeConvShapeLocation::ApplyEmitterRotation(UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* ShapeScript, const UParticleModuleRequired* Required)
{
	using namespace CascadeConv;

	if (!Utils::HasEmitterRotation(Required))
	{
		return;
	}

	using namespace CascadeShapeLocationSharedPrivate;

	const FString ShapeVectorName = ShapeScript->MakeModuleOutputParameter(TEXT("Particles"), TEXT("ShapeVector"));

	UCascadeConvScriptContext* DeltaScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
	DeltaScript->SetParameter(TEXT("A"), Utils::RotateByEmitterRotation(MakeLocalShapeVector(ShapeVectorName, Emitter->GetLocalSpace()), Required));
	DeltaScript->SetParameter(TEXT("B"), MakeLocalShapeVector(ShapeVectorName, Emitter->GetLocalSpace()));

	UCascadeConvScriptContext* AddPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
	AddPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
	AddPosScript->SetParameter(TEXT("Vector"), Utils::TransformLocalToSimulation(CreateScriptInputDynamic(DeltaScript, ECascadeConvScriptInputType::Vec3)));
	Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(AddPosScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
}

UCascadeConvScriptInput* CascadeConvShapeLocation::BuildRadialVelocityVector(UCascadeConvScriptContext* ShapeScript, UCascadeConvScriptInput* OffsetInput, bool bLocalSpace)
{
	using namespace CascadeConv;
	using namespace CascadeShapeLocationSharedPrivate;

	check(ShapeScript);

	const FString ShapeVectorName = ShapeScript->MakeModuleOutputParameter(TEXT("Particles"), TEXT("ShapeVector"));
	UCascadeConvScriptInput* ShapeVector = MakeLocalShapeVector(ShapeVectorName, bLocalSpace);
	if (OffsetInput == nullptr)
	{
		return ShapeVector;
	}

	UCascadeConvScriptContext* VelocityVectorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
	VelocityVectorScript->SetParameter(TEXT("A"), ShapeVector);
	VelocityVectorScript->SetParameter(TEXT("B"), OffsetInput);
	return CreateScriptInputDynamic(VelocityVectorScript, ECascadeConvScriptInputType::Vec3);
}

CascadeConvShapeLocation::FShapeOffset CascadeConvShapeLocation::PrepareShapeOffset(UCascadeConvEmitterContext* Emitter, UDistribution* StartLocation, bool bShared)
{
	using namespace CascadeConv;
	using namespace CascadeShapeLocationSharedPrivate;

	FShapeOffset Result;
	if (StartLocation == nullptr || DistributionAlwaysEqualsFloat(StartLocation, 0.0f))
	{
		return Result;
	}

	UCascadeConvScriptInput* OffsetInput = CreateScriptInputForDistribution(StartLocation, CascadeConvPaths::Attr_EmitterLoopedAge);

	if (!bShared)
	{
		// Nothing else reads the offset; feed it straight into the module (no shared attribute needed).
		Result.ModuleOffset = OffsetInput;
		return Result;
	}

	// Velocity or an axis fold also needs the offset. Store it once in a shared attribute; the Set is emitted here, BEFORE
	// the shape module is added, so it is ordered ahead of the module that reads it. Every consumer links to the attribute,
	// so the distribution is evaluated once (no duplicated curve data) and all of them get the same value.
	Emitter->SetParameterDirectly(GShapeLocationOffset, OffsetInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);
	Result.ModuleOffset = CreateScriptInputLinkedParameter(GShapeLocationOffset, ECascadeConvScriptInputType::Vec3);
	Result.VelocityOffset = CreateScriptInputLinkedParameter(GShapeLocationOffset, ECascadeConvScriptInputType::Vec3);
	return Result;
}

void CascadeConvShapeLocation::ApplyShapeOffset(UCascadeConvScriptContext* ShapeScript, const FShapeOffset& Offset)
{
	using namespace CascadeConv;

	if (Offset.ModuleOffset == nullptr)
	{
		return;
	}

	ShapeScript->SetParameter(TEXT("Offset Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_OffsetMode, TEXT("Default")));
	ShapeScript->SetParameter(TEXT("Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
	ShapeScript->SetParameter(TEXT("Offset"), Offset.ModuleOffset);
}

uint8 CascadeConvShapeLocation::MakeSphereAxisMask(bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ)
{
	return (PX ? 0x01 : 0) | (NX ? 0x02 : 0) | (PY ? 0x04 : 0) | (NY ? 0x08 : 0) | (PZ ? 0x10 : 0) | (NZ ? 0x20 : 0);
}

UCascadeConvScriptInput* CascadeConvShapeLocation::ApplyAxisRestrictionFold(UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* ShapeScript, const UParticleModuleRequired* Required, bool bHasOffset, bool bForVelocity, bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ)
{
	using namespace CascadeConv;
	using namespace CascadeShapeLocationSharedPrivate;

	// Folds in the emitter's frame, as Cascade restricts the local direction before moving it into simulation space.
	const bool bLocalSpace = Emitter->GetLocalSpace();
	const FString ShapeVectorName = ShapeScript->MakeModuleOutputParameter(TEXT("Particles"), TEXT("ShapeVector"));
	auto ShapeVector = [&ShapeVectorName, bLocalSpace]() { return MakeLocalShapeVector(ShapeVectorName, bLocalSpace); };

	auto KeepAxis = [](bool P, bool N) { return P && N; };
	auto AbsSign = [](bool P, bool N) -> double { return (P && !N) ? 1.0 : (!P && N) ? -1.0 : 0.0; };

	const FVector SignMask(KeepAxis(PX, NX) ? 1.0 : 0.0, KeepAxis(PY, NY) ? 1.0 : 0.0, KeepAxis(PZ, NZ) ? 1.0 : 0.0);
	const FVector AbsMask(AbsSign(PX, NX), AbsSign(PY, NY), AbsSign(PZ, NZ));

	// SignPart keeps the components of fully-enabled axes; restricted axes contribute 0 here.
	UCascadeConvScriptContext* SignPartScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
	SignPartScript->SetParameter(TEXT("A"), MakeUnoffsetShapeVector(ShapeVectorName, bHasOffset, bLocalSpace));
	SignPartScript->SetParameter(TEXT("B"), CreateScriptInputVector(SignMask));

	// |component| for each one-sided axis (0 otherwise), via length((c,0,0)) since there is no componentwise abs DI.
	auto AbsComponent = [&ShapeVectorName, bHasOffset, bLocalSpace](const FVector& AxisUnit, bool bNeeded) -> UCascadeConvScriptInput*
	{
		if (!bNeeded) { return CreateScriptInputFloat(0.0f); }
		UCascadeConvScriptContext* AxisScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
		AxisScript->SetParameter(TEXT("A"), MakeUnoffsetShapeVector(ShapeVectorName, bHasOffset, bLocalSpace));
		AxisScript->SetParameter(TEXT("B"), CreateScriptInputVector(AxisUnit));
		UCascadeConvScriptContext* LengthScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
		LengthScript->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(AxisScript, ECascadeConvScriptInputType::Vec3));
		return CreateScriptInputDynamic(LengthScript, ECascadeConvScriptInputType::Float);
	};

	UCascadeConvScriptContext* AbsVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector)));
	AbsVecScript->SetParameter(TEXT("X"), AbsComponent(FVector(1.0, 0.0, 0.0), AbsMask.X != 0.0));
	AbsVecScript->SetParameter(TEXT("Y"), AbsComponent(FVector(0.0, 1.0, 0.0), AbsMask.Y != 0.0));
	AbsVecScript->SetParameter(TEXT("Z"), AbsComponent(FVector(0.0, 0.0, 1.0), AbsMask.Z != 0.0));

	// AbsPart applies the requested sign to the folded axes.
	UCascadeConvScriptContext* AbsPartScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
	AbsPartScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(AbsVecScript, ECascadeConvScriptInputType::Vec3));
	AbsPartScript->SetParameter(TEXT("B"), CreateScriptInputVector(AbsMask));

	// foldedVector = SignPart + AbsPart.
	UCascadeConvScriptContext* FoldedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
	FoldedScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(SignPartScript, ECascadeConvScriptInputType::Vec3));
	FoldedScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(AbsPartScript, ECascadeConvScriptInputType::Vec3));
	UCascadeConvScriptInput* FoldedInput = CreateScriptInputDynamic(FoldedScript, ECascadeConvScriptInputType::Vec3);
	UCascadeConvScriptInput* VelocityVector = nullptr;
	if (bForVelocity)
	{
		Emitter->SetParameterDirectly(GShapeLocationFoldedVector, FoldedInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);
		FoldedInput = CreateScriptInputLinkedParameter(GShapeLocationFoldedVector, ECascadeConvScriptInputType::Vec3);
		VelocityVector = CreateScriptInputLinkedParameter(GShapeLocationFoldedVector, ECascadeConvScriptInputType::Vec3);
	}
	if (bHasOffset)
	{
		UCascadeConvScriptContext* AddOffsetScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
		AddOffsetScript->SetParameter(TEXT("A"), FoldedInput);
		AddOffsetScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(GShapeLocationOffset, ECascadeConvScriptInputType::Vec3));
		FoldedInput = CreateScriptInputDynamic(AddOffsetScript, ECascadeConvScriptInputType::Vec3);
	}

	UCascadeConvScriptInput* DeltaInput = nullptr;
	if (Utils::HasEmitterRotation(Required))
	{
		// delta = LocalToSim(R * foldedVector - ShapeVector): fold in the emitter frame, then rotate the restricted vector.
		UCascadeConvScriptContext* RotatedDeltaScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		RotatedDeltaScript->SetParameter(TEXT("A"), Utils::RotateByEmitterRotation(FoldedInput, Required));
		RotatedDeltaScript->SetParameter(TEXT("B"), ShapeVector());
		DeltaInput = Utils::TransformLocalToSimulation(CreateScriptInputDynamic(RotatedDeltaScript, ECascadeConvScriptInputType::Vec3));
	}
	else
	{
		// delta = foldedVector - ShapeVector (= foldedVector + ShapeVector * -1).
		UCascadeConvScriptContext* NegShapeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
		NegShapeScript->SetParameter(TEXT("A"), ShapeVector());
		NegShapeScript->SetParameter(TEXT("B"), CreateScriptInputVector(FVector(-1.0, -1.0, -1.0)));

		UCascadeConvScriptContext* DeltaScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
		DeltaScript->SetParameter(TEXT("A"), FoldedInput);
		DeltaScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(NegShapeScript, ECascadeConvScriptInputType::Vec3));
		DeltaInput = CreateScriptInputDynamic(DeltaScript, ECascadeConvScriptInputType::Vec3);
		if (!bLocalSpace)
		{
			DeltaInput = Utils::TransformLocalToSimulation(DeltaInput);
		}
	}

	// Particles.Position += delta, after ShapeLocation has written the full-shape position.
	UCascadeConvScriptContext* AddPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
	AddPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
	AddPosScript->SetParameter(TEXT("Vector"), DeltaInput);
	Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(AddPosScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
	return VelocityVector;
}
