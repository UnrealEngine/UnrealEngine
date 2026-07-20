// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/Modules/CascadeShapeLocationShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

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

	return ShapeScript;
}

void CascadeConvShapeLocation::ApplyAxisRestrictionFold(UCascadeConvEmitterContext* Emitter, bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ)
{
	using namespace CascadeConv;

	// A fresh linked-parameter input per use: SetParameter takes the input's ClipboardFunctionInput into the target
	// script and mutates it (InputName etc.), so a single instance can't be shared across multiple scripts.
	auto ShapeVec = []() -> UCascadeConvScriptInput* { return CreateScriptInputLinkedParameter(TEXT("Particles.ShapeLocation.ShapeVector"), ECascadeConvScriptInputType::Vec3); };

	auto KeepAxis = [](bool P, bool N) { return P && N; };
	auto AbsSign = [](bool P, bool N) -> double { return (P && !N) ? 1.0 : (!P && N) ? -1.0 : 0.0; };

	const FVector SignMask(KeepAxis(PX, NX) ? 1.0 : 0.0, KeepAxis(PY, NY) ? 1.0 : 0.0, KeepAxis(PZ, NZ) ? 1.0 : 0.0);
	const FVector AbsMask(AbsSign(PX, NX), AbsSign(PY, NY), AbsSign(PZ, NZ));

	// SignPart keeps the components of fully-enabled axes; restricted axes contribute 0 here.
	UCascadeConvScriptContext* SignPartScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
	SignPartScript->SetParameter(TEXT("A"), ShapeVec());
	SignPartScript->SetParameter(TEXT("B"), CreateScriptInputVector(SignMask));

	// |component| for each one-sided axis (0 otherwise), via length((c,0,0)) since there is no componentwise abs DI.
	auto AbsComponent = [&ShapeVec](const FVector& AxisUnit, bool bNeeded) -> UCascadeConvScriptInput*
	{
		if (!bNeeded) { return CreateScriptInputFloat(0.0f); }
		UCascadeConvScriptContext* AxisScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
		AxisScript->SetParameter(TEXT("A"), ShapeVec());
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

	// delta = foldedVector - ShapeVector (= foldedVector + ShapeVector * -1).
	UCascadeConvScriptContext* NegShapeScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
	NegShapeScript->SetParameter(TEXT("A"), ShapeVec());
	NegShapeScript->SetParameter(TEXT("B"), CreateScriptInputVector(FVector(-1.0, -1.0, -1.0)));

	UCascadeConvScriptContext* DeltaScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
	DeltaScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(FoldedScript, ECascadeConvScriptInputType::Vec3));
	DeltaScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(NegShapeScript, ECascadeConvScriptInputType::Vec3));

	// Particles.Position += delta, after ShapeLocation has written the full-shape position.
	UCascadeConvScriptContext* AddPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
	AddPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
	AddPosScript->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(DeltaScript, ECascadeConvScriptInputType::Vec3));
	Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(AddPosScript, ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
}
