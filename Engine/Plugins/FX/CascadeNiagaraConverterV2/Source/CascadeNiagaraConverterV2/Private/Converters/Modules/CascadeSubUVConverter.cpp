// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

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
		UCascadeConvScriptContext* SubUVScript = Args.EmitterContext->FindOrAddModuleScript(
			TEXT("SubUVMovie"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SubUVAnimationV2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		if (Module->bUseRealTime)
		{
			SubUVScript->Log(TEXT("Failed to set \"Use Real Time\": Niagara does not support real-time (time-dilation-independent) SubUV playback!"), ENiagaraMessageSeverity::Error);
		}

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
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSubUVConverter()
{
	return MakeUnique<FCascadeSubUVConverter>();
}
