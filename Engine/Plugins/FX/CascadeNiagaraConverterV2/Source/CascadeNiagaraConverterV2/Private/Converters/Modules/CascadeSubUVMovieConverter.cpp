// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/SubUV/ParticleModuleSubUVMovie.h"

class FCascadeSubUVMovieConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSubUVMovie::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSubUVMovieConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSubUVMovie* Module = CastChecked<UParticleModuleSubUVMovie>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* SubUVScript = Emitter->FindOrAddModuleScript(
			TEXT("SubUVMovie"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SubUVAnimationV2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Infinite loop matches the SubUV movie's continuous playback.
		SubUVScript->SetParameter(TEXT("SubUV Animation Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SubUVLookupModeV2, TEXT("Infinite Loop")));

		if (Module->bUseRealTime)
		{
			// Niagara has no equivalent to "use real time" (world time dilation) playback.
			SubUVScript->Log(TEXT("Failed to set \"Use Real Time\": Niagara does not support real-time (time-dilation-independent) SubUV playback!"), ENiagaraMessageSeverity::Error);
		}

		SubUVScript->SetParameter(TEXT("Playback Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_FPSPlayrate, TEXT("Frames Per Second")));

		// Frame rate is a constant in Cascade; read it directly.
		bool bSuccess = false;
		FVector MinValue, MaxValue;
		GetDistributionMinMaxValues(Module->FrameRate.Distribution, bSuccess, MinValue, MaxValue);
		const int32 FramesPerSecond = bSuccess ? FMath::TruncToInt(MinValue.X) : 0;
		SubUVScript->SetParameter(TEXT("Frames Per Second"), CreateScriptInputInt(FramesPerSecond));

		if (Module->StartingFrame == 0)
		{
			SubUVScript->SetParameter(TEXT("Random Start Frame"), CreateScriptInputBool(true));
		}
		else
		{
			SubUVScript->SetParameter(TEXT("Start Frame Offset"), CreateScriptInputInt(Module->StartingFrame - 1));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSubUVMovieConverter()
{
	return MakeUnique<FCascadeSubUVMovieConverter>();
}
