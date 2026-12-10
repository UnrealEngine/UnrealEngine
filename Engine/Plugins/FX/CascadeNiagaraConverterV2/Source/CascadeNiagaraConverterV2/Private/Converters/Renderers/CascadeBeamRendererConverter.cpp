// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatConstantCurve.h"
#include "NiagaraRibbonRendererProperties.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "UObject/Package.h"

namespace CascadeBeamRendererConverterPrivate
{
	const TCHAR* const DI_ReturnNormalizedExecIndex = TEXT("/Niagara/DynamicInputs/Execution/ReturnNormalizedExecIndex.ReturnNormalizedExecIndex");

	bool IsFixedFloat(const UDistributionFloat* Distribution)
	{
		return Distribution == nullptr || Distribution->IsA<UDistributionFloatConstant>() || Distribution->IsA<UDistributionFloatConstantCurve>();
	}

	float SampleFloat(const UDistributionFloat* Distribution, float Time)
	{
		return Distribution != nullptr ? Distribution->GetValue(Time) : 0.0f;
	}
}

UCascadeConvScriptInput* CascadeConvRenderers::MakeBeamTaper(const UParticleModuleTypeDataBase* TypeDataModule)
{
	using namespace CascadeConv;
	using namespace CascadeBeamRendererConverterPrivate;

	const UParticleModuleTypeDataBeam2* Beam = Cast<UParticleModuleTypeDataBeam2>(TypeDataModule);
	if (Beam == nullptr || Beam->TaperMethod == PEBTM_None)
	{
		return nullptr;
	}

	FDistributionConversionOptions Options;
	Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
	UCascadeConvScriptContext* PlaceScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(DI_ReturnNormalizedExecIndex)));
	PlaceScript->SetParameter(TEXT("Normalized Index Includes One"), CreateScriptInputBool(true));
	Options.CurveIndex.Set<UCascadeConvScriptInput*>(CreateScriptInputDynamic(PlaceScript, ECascadeConvScriptInputType::Float));

	// Cascade samples the taper at InterpolationPoints + 1 places and draws straight between them.
	const UDistributionFloat* TaperFactor = Beam->TaperFactor.Distribution;
	const UDistributionFloat* TaperScale = Beam->TaperScale.Distribution;
	if (IsFixedFloat(TaperFactor) && IsFixedFloat(TaperScale))
	{
		const int32 TaperCount = Beam->InterpolationPoints > 0 ? Beam->InterpolationPoints + 1 : 2;
		UDistributionFloatConstantCurve* Sampled = NewObject<UDistributionFloatConstantCurve>(GetTransientPackage());
		for (int32 TaperIndex = 0; TaperIndex < TaperCount; ++TaperIndex)
		{
			const float Place = static_cast<float>(TaperIndex) / static_cast<float>(TaperCount - 1);
			const int32 KeyIndex = Sampled->ConstantCurve.AddPoint(Place, SampleFloat(TaperFactor, Place) * SampleFloat(TaperScale, Place));
			Sampled->ConstantCurve.Points[KeyIndex].InterpMode = CIM_Linear;
		}
		return CreateScriptInputForDistribution(Sampled, Options);
	}

	UCascadeConvScriptContext* TaperScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat), FCascadeConvScriptVersion(1, 0)));
	TaperScript->SetParameter(TEXT("A"), Beam->TaperFactor.Distribution != nullptr ? CreateScriptInputForDistribution(Beam->TaperFactor.Distribution, Options) : CreateScriptInputFloat(0.0f));
	TaperScript->SetParameter(TEXT("B"), Beam->TaperScale.Distribution != nullptr ? CreateScriptInputForDistribution(Beam->TaperScale.Distribution, Options) : CreateScriptInputFloat(0.0f));
	return CreateScriptInputDynamic(TaperScript, ECascadeConvScriptInputType::Float);
}

class FCascadeBeamRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return UParticleModuleTypeDataBeam2::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamTypeDataConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		using namespace CascadeConv;

		UNiagaraRibbonRendererProperties* Props = NewObject<UNiagaraRibbonRendererProperties>();
		Props->Material = Required->Material;
		Props->FacingMode = ENiagaraRibbonFacingMode::Custom;
		Props->DrawDirection = ENiagaraRibbonDrawDirection::FrontToBack;
		Props->TessellationMode = ENiagaraRibbonTessellationMode::Custom;
		Props->bScreenSpaceTessellation = false;
		EmitterContext->AddRenderer(TEXT("RibbonRenderer"), Props);

		EmitterContext->FindOrAddModuleScript(
			TEXT("BeamEmitterSetup"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_BeamEmitterSetup)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		EmitterContext->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		const UParticleModuleTypeDataBeam2* Beam = CastChecked<UParticleModuleTypeDataBeam2>(TypeDataModule);
		if (Beam->TaperMethod == PEBTM_Partial)
		{
			EmitterContext->Log(TEXT("Partial beam taper runs from the source to each beam's current end; converted beams always reach their target, so it tapers over the full beam."), ENiagaraMessageSeverity::Info);
		}
		if (Beam->TaperMethod != PEBTM_None && !(CascadeBeamRendererConverterPrivate::IsFixedFloat(Beam->TaperFactor.Distribution) && CascadeBeamRendererConverterPrivate::IsFixedFloat(Beam->TaperScale.Distribution)))
		{
			EmitterContext->Log(TEXT("Cascade draws a random beam taper once per beam; the converted taper is drawn per beam point."), ENiagaraMessageSeverity::Info);
		}

		EmitterContext->FindOrAddModuleScript(
			TEXT("SpawnBeam"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnBeam)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeBeamRendererConverter()
{
	return MakeUnique<FCascadeBeamRendererConverter>();
}
