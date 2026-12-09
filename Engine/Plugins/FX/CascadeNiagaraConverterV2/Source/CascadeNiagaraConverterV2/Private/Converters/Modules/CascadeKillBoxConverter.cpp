// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Kill/ParticleModuleKillBox.h"

class FCascadeKillBoxConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleKillBox::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeKillBoxConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleKillBox* Module = CastChecked<UParticleModuleKillBox>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* KillVolumeScript = Emitter->FindOrAddModuleScript(
			TEXT("KillVolumeBox"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_KillParticlesInVolume)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		KillVolumeScript->SetParameter(TEXT("Kill Shape"), CreateScriptInputEnum(CascadeConvPaths::Enum_KillVolumeOptions, TEXT("Box")));

		// Box size = upper-right (positive) - lower-left (negative).
		UCascadeConvScriptContext* SubtractScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		SubtractScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(Module->UpperRightCorner.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		SubtractScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->LowerLeftCorner.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		KillVolumeScript->SetParameter(TEXT("Box Size"), CreateScriptInputDynamic(SubtractScript, ECascadeConvScriptInputType::Vec3));

		if (Module->bAbsolute)
		{
			// Engine.Owner.Position is a Position (LWC) parameter but Volume Origin is a plain vector, so convert
			// rather than linking a Position straight into a Vec3 input.
			UCascadeConvScriptContext* OwnerPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
			OwnerPosScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Position"), ECascadeConvScriptInputType::Position));
			KillVolumeScript->SetParameter(TEXT("Volume Origin"), CreateScriptInputDynamic(OwnerPosScript, ECascadeConvScriptInputType::Vec3));
		}
		else
		{
			KillVolumeScript->SetParameter(TEXT("Volume Origin"), CreateScriptInputVector(FVector::ZeroVector));
		}

		KillVolumeScript->SetParameter(TEXT("Invert Volume"), CreateScriptInputBool(!Module->bKillInside));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeKillBoxConverter()
{
	return MakeUnique<FCascadeKillBoxConverter>();
}
