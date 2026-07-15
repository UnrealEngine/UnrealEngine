// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Kill/ParticleModuleKillHeight.h"

// Cascade Kill Height is an infinite Z half-space (kill above or below a plane), not a bounded box, so it converts to
// the KillParticles module driven by a float comparison of the particle's world Z against the kill height.
class FCascadeKillHeightConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleKillHeight::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeKillHeightConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleKillHeight* Module = CastChecked<UParticleModuleKillHeight>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Z of a position input: ConvertPositionToVector -> MakeFloatFromVector(Z).
		auto PositionZ = [](UCascadeConvScriptInput* PositionInput) -> UCascadeConvScriptInput*
		{
			UCascadeConvScriptContext* ToVecScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
			ToVecScript->SetParameter(TEXT("Input Position"), PositionInput);
			return VectorZ(CreateScriptInputDynamic(ToVecScript, ECascadeConvScriptInputType::Vec3));
		};

		// Particle world Z: transform Particles.Position from simulation space to world so local-space emitters (and
		// their rotation/translation) compare against the world kill height correctly.
		UCascadeConvScriptContext* WorldPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformPosition)));
		WorldPosScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		WorldPosScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
		WorldPosScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("World")));
		UCascadeConvScriptInput* ParticleWorldZ = PositionZ(CreateScriptInputDynamic(WorldPosScript, ECascadeConvScriptInputType::Position));

		// Kill height, in world space: Height (* owner scale Z when bApplyPSysScale) (+ owner Z when relative).
		UCascadeConvScriptInput* CheckHeight = CreateScriptInputForDistribution(Module->Height.Distribution);
		if (Module->bApplyPSysScale)
		{
			UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			ScaleScript->SetParameter(TEXT("A"), CheckHeight);
			ScaleScript->SetParameter(TEXT("B"), VectorZ(CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Scale"), ECascadeConvScriptInputType::Vec3)));
			CheckHeight = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Float);
		}
		if (!Module->bAbsolute)
		{
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
			AddScript->SetParameter(TEXT("A"), CheckHeight);
			AddScript->SetParameter(TEXT("B"), PositionZ(CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Position"), ECascadeConvScriptInputType::Position)));
			CheckHeight = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Float);
		}

		// Cascade kills when Z < CheckHeight (bFloor) or Z > CheckHeight (ceiling). SetBoolByFloatComparison only offers
		// "Greater Than", so encode "less than" by swapping the operands.
		UCascadeConvScriptContext* CompareScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		CompareScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
		CompareScript->SetParameter(TEXT("A"), Module->bFloor ? CheckHeight : ParticleWorldZ);
		CompareScript->SetParameter(TEXT("B"), Module->bFloor ? ParticleWorldZ : CheckHeight);

		UCascadeConvScriptContext* KillScript = Emitter->FindOrAddModuleScript(
			TEXT("KillParticles"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_KillParticles)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		KillScript->SetParameter(TEXT("Kill Particles"), CreateScriptInputDynamic(CompareScript, ECascadeConvScriptInputType::Bool));
	}

private:
	static UCascadeConvScriptInput* VectorZ(UCascadeConvScriptInput* VectorInput)
	{
		using namespace CascadeConv;
		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
		Script->SetParameter(TEXT("Vector"), VectorInput);
		Script->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vector3Channels, TEXT("Z")));
		return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Float);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeKillHeightConverter()
{
	return MakeUnique<FCascadeKillHeightConverter>();
}
