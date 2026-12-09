// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Camera/ParticleModuleCameraOffset.h"

class FCascadeCameraOffsetConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleCameraOffset::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeCameraOffsetConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleCameraOffset* Module = CastChecked<UParticleModuleCameraOffset>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const ECascadeConvScriptExecutionCategory Category = Module->bSpawnTimeOnly ? ECascadeConvScriptExecutionCategory::ParticleSpawn : ECascadeConvScriptExecutionCategory::ParticleUpdate;
		UCascadeConvScriptContext* CameraOffsetScript = Emitter->FindOrAddModuleScript(
			TEXT("CameraOffset"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CameraOffset)),
			Category);

		UCascadeConvScriptInput* OffsetInput = CreateScriptInputForDistribution(Module->CameraOffset.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		switch (Module->UpdateMethod)
		{
		case EPCOUM_DirectSet:
			CameraOffsetScript->SetParameter(TEXT("Camera Offset Amount"), OffsetInput);
			break;
		case EPCOUM_Additive:
		{
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
			AddScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.CameraOffset"), ECascadeConvScriptInputType::Float));
			AddScript->SetParameter(TEXT("B"), OffsetInput);
			CameraOffsetScript->SetParameter(TEXT("Camera Offset Amount"), CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Float));
			break;
		}
		case EPCOUM_Scalar:
		{
			UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MulScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.CameraOffset"), ECascadeConvScriptInputType::Float));
			MulScript->SetParameter(TEXT("B"), OffsetInput);
			CameraOffsetScript->SetParameter(TEXT("Camera Offset Amount"), CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Float));
			break;
		}
		default:
			CameraOffsetScript->Log(TEXT("Encountered unknown particle camera offset update method when converting cascade camera offset!"), ENiagaraMessageSeverity::Error);
			break;
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeCameraOffsetConverter()
{
	return MakeUnique<FCascadeCameraOffsetConverter>();
}
