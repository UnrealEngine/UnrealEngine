// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleModuleRequired.h"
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
		UParticleModuleRequired* Required = Args.RequiredModule;
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const EParticleSubUVInterpMethod InterpMethod = Required->InterpolationMethod;
		const int32 TotalSubImages = FMath::Max(1, Required->SubImages_Horizontal * Required->SubImages_Vertical);

		UCascadeConvScriptContext* SubUVScript = Emitter->AddUniqueModuleScript(
			TEXT("SubUVMovie"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SubImageIndex)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		SubUVScript->SetParameter(TEXT("InterpolationMethod"), CreateScriptInputInt(InterpMethod));
		// Cascade's payload starts at 0, which makes the first update pick a random image.
		if (!Emitter->HasSetParameter(CascadeConvPaths::Attr_CascadeSubUVRandomImageTime, ECascadeConvScriptExecutionCategory::ParticleSpawn))
		{
			Emitter->SetParameterDirectly(CascadeConvPaths::Attr_CascadeSubUVRandomImageTime.ToString(), CreateScriptInputFloat(0.0f), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		}

		if (InterpMethod == PSUVIM_Linear || InterpMethod == PSUVIM_Linear_Blend)
		{
			// Cascade: Time starts at a StartingFrame-derived offset and accumulates DeltaTime; frame = Time * FrameRate.
			UCascadeConvScriptInput* StartTime = nullptr;
			if (Module->StartingFrame == 0)
			{
				UCascadeConvScriptContext* FloorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_IntFromFloat)));
				FloorScript->SetParameter(TEXT("Float"), CreateScriptInputRandomRangeFloat(0.0f, float(TotalSubImages - 1)));
				FloorScript->SetParameter(TEXT("Conversion Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_IntegerConversionMode, TEXT("Floor")));

				UCascadeConvScriptContext* ToFloatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromInt)));
				ToFloatScript->SetParameter(TEXT("Int"), CreateScriptInputDynamic(FloorScript, ECascadeConvScriptInputType::Int));

				Emitter->SetParameterDirectly(TEXT("Particles.SubUVMovieStartTime"), CreateScriptInputDynamic(ToFloatScript, ECascadeConvScriptInputType::Float), ECascadeConvScriptExecutionCategory::ParticleSpawn);
				StartTime = CreateScriptInputLinkedParameter(TEXT("Particles.SubUVMovieStartTime"), ECascadeConvScriptInputType::Float);
			}
			else if (Module->StartingFrame > 1)
			{
				StartTime = CreateScriptInputFloat(float(FMath::Clamp(Module->StartingFrame, 0, TotalSubImages - 1)));
			}

			UCascadeConvScriptInput* Time = CreateScriptInputLinkedParameter(TEXT("Particles.Age"), ECascadeConvScriptInputType::Float);
			if (StartTime != nullptr)
			{
				UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
				AddScript->SetParameter(TEXT("A"), StartTime);
				AddScript->SetParameter(TEXT("B"), Time);
				Time = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Float);
			}

			const FName FrameRateIndex = Module->bUseEmitterTime ? CascadeConvPaths::Attr_EmitterLoopedAge : CascadeConvPaths::Attr_ParticlesNormalizedAge;
			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MultiplyScript->SetParameter(TEXT("A"), Time);
			MultiplyScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->FrameRate.Distribution, FrameRateIndex));
			SubUVScript->SetParameter(TEXT("SubImageIndex"), CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float));
		}
		else if (InterpMethod == PSUVIM_Random || InterpMethod == PSUVIM_Random_Blend)
		{
			// Cascade falls back to plain SubUV behaviour for the random modes.
			SubUVScript->SetParameter(TEXT("RandomImageChanges"), CreateScriptInputInt(Required->RandomImageChanges));
			SubUVScript->SetParameter(TEXT("TotalSubImages"), CreateScriptInputInt(TotalSubImages));
			SubUVScript->SetParameter(TEXT("RandomValue"), CreateScriptInputRandomRangeFloat(0.0f, 1.0f));
		}

		if (Module->bUseRealTime)
		{
			SubUVScript->Log(TEXT("Failed to set \"Use Real Time\": Niagara does not support real-time (time-dilation-independent) SubUV playback!"), ENiagaraMessageSeverity::Error);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSubUVMovieConverter()
{
	return MakeUnique<FCascadeSubUVMovieConverter>();
}
