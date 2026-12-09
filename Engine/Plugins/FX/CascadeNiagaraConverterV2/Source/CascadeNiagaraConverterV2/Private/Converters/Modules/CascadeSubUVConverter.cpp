// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModuleRequired.h"
#include "Particles/SubUV/ParticleModuleSubUV.h"

class FCascadeSubUVConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSubUV::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSubUVConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSubUV* Module = CastChecked<UParticleModuleSubUV>(Args.CascadeModule);

	#if 0
		UCascadeConvScriptContext* SubUVScript = Args.EmitterContext->FindOrAddModuleScript(
			TEXT("SubUVMovie"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SubUVAnimationV2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UDistribution* SubImageIndex = Module->SubImageIndex.Distribution;

		bool bSuccess = false;
		FVector MinFrame, MaxFrame;
		GetDistributionMinMaxValues(SubImageIndex, bSuccess, MinFrame, MaxFrame);

		if (bSuccess)
		{
			SubUVScript->SetParameter(TEXT("Start Frame Range Override"), CreateScriptInputInt(static_cast<int32>(MinFrame.X)));
			SubUVScript->SetParameter(TEXT("End Frame Range Override"), CreateScriptInputInt(static_cast<int32>(MaxFrame.X)));
			SubUVScript->SetParameter(TEXT("UseStartFrame"), CreateScriptInputBool(true));
			SubUVScript->SetParameter(TEXT("UseEndFrame"), CreateScriptInputBool(true));

			ECascadeConvDistributionType Type;
			ECascadeConvDistributionValueType ValueType;
			GetDistributionType(SubImageIndex, Type, ValueType);
			if (Type == ECascadeConvDistributionType::Uniform || Type == ECascadeConvDistributionType::UniformCurve)
			{
				SubUVScript->SetParameter(TEXT("SubUV Animation Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SubUVLookupModeV2, TEXT("Random")));
			}
		}
	#else
		UParticleModuleRequired* RequiredModule = Args.RequiredModule;

		UCascadeConvScriptContext* SubUVScript = Args.EmitterContext->AddUniqueModuleScript(
			TEXT("SubUVMovie"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SubImageIndex)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate
		);

		SubUVScript->SetParameter(TEXT("InterpolationMethod"), CreateScriptInputInt(RequiredModule->InterpolationMethod));
		// Cascade's payload starts at 0, which makes the first update pick a random image.
		if (!Args.EmitterContext->HasSetParameter(CascadeConvPaths::Attr_CascadeSubUVRandomImageTime, ECascadeConvScriptExecutionCategory::ParticleSpawn))
		{
			Args.EmitterContext->SetParameterDirectly(CascadeConvPaths::Attr_CascadeSubUVRandomImageTime.ToString(), CreateScriptInputFloat(0.0f), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		}

		if (RequiredModule->InterpolationMethod == PSUVIM_Linear || RequiredModule->InterpolationMethod == PSUVIM_Linear_Blend)
		{
			SubUVScript->SetParameter(TEXT("SubImageIndex"), CreateScriptInputForDistribution(Module->SubImageIndex.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
		}
		else if (RequiredModule->InterpolationMethod == PSUVIM_Random || RequiredModule->InterpolationMethod == PSUVIM_Random_Blend)
		{
			SubUVScript->SetParameter(TEXT("RandomImageChanges"), CreateScriptInputInt(RequiredModule->RandomImageChanges));
			SubUVScript->SetParameter(TEXT("TotalSubImages"), CreateScriptInputInt(RequiredModule->SubImages_Horizontal * RequiredModule->SubImages_Vertical));
			SubUVScript->SetParameter(TEXT("RandomValue"), CreateScriptInputRandomRangeFloat(0.0f, 1.0f));
		}
	#endif

		if (Module->bUseRealTime)
		{
			SubUVScript->Log(TEXT("Failed to set \"Use Real Time\": Niagara does not support real-time (time-dilation-independent) SubUV playback!"), ENiagaraMessageSeverity::Error);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSubUVConverter()
{
	return MakeUnique<FCascadeSubUVConverter>();
}
