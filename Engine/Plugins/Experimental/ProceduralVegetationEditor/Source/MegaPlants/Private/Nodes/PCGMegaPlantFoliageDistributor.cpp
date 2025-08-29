// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantFoliageDistributor.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"

UPCGMegaPlantFoliageDistributorSettings::UPCGMegaPlantFoliageDistributorSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FRichCurve* RichCurve = InstanceSpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);

		RichCurve = ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle2 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle3 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle2, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle3, RCIM_Linear);

		RichCurve = AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle4 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle5 = RichCurve->AddKey(1.0f, 0.5f);
		RichCurve->SetKeyInterpMode(Handle4, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle5, RCIM_Linear);
	}
}

FPCGElementPtr UPCGMegaPlantFoliageDistributorSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantFoliageDistributorElement>();
}

bool FPCGMegaPlantFoliageDistributorElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantFoliageDistributerElement::Execute);

	check(InContext);

	const UPCGMegaPlantFoliageDistributorSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantFoliageDistributorSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if(const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			FManagedArrayCollection Collection = InputData->GetCollection();
			
			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);

			const FDistributionSettings DistributionSettings = {
				.EthyleneThreshold = Settings->EthyleneThreshold,
				.OverrideDistribution = Settings->OverrideDistribution,
				.InstanceSpacing = Settings->InstanceSpacing,
				.InstanceSpacingRamp = &Settings->InstanceSpacingRamp,
				.InstanceSpacingRampEffect = Settings->InstanceSpacingRampEffect,
				.MaxPerBranch = Settings->MaxPerBranch
			};

			const FScaleSettings ScaleSettings = {
				.BaseScale = Settings->BaseScale,
				.BranchScaleImpact = Settings->BranchScaleImpact,
				.MinScale = Settings->MinScale,
				.MaxScale = Settings->MaxScale,
				.RandomScaleMin = Settings->RandomScaleMin,
				.RandomScaleMax = Settings->RandomScaleMax,
				.ScaleRamp = &Settings->ScaleRamp
			};

			const FVectorSettings VectorSettings = {
				.OverrideAxilAngle = Settings->OverrideAxilAngle,
				.AxilAngle = Settings->AxilAngle,
				.AxilAngleRamp = &Settings->AxilAngleRamp,
				.AxilAngleRampUpperValue = Settings->AxilAngleRampUpperValue,
				.AxilAngleRampEffect = Settings->AxilAngleRampEffect
			};

			const FPhyllotaxySettings PhyllotaxySettings = {
				.OverridePhyllotaxy = Settings->OverridePhyllotaxy,
				.PhyllotaxyType = Settings->PhyllotaxyType,
				.PhyllotaxyFormation = Settings->PhyllotaxyFormation,
				.MinimumNodeBuds = Settings->MinimumNodeBuds,
				.MaximumNodeBuds = Settings->MaximumNodeBuds,
				.ResetPhyllotaxy = Settings->ResetPhyllotaxy,
				.PhyllotaxyAdditionalAngle = Settings->PhyllotaxyAdditionalAngle,
				.PhyllotaxyOffset = Settings->PhyllotaxyOffset
			};

			const FMiscSettings MiscSettings = {
				.RandomSeed = Settings->RandomSeed
			};

			FMegaPlantFoliage::DistributeFoliage(Collection, Collection, DistributionSettings, ScaleSettings, VectorSettings,
												 PhyllotaxySettings, MiscSettings);

			OutManagedArrayCollectionData->Initialize(MoveTemp(Collection));
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}
	
	return true;
}