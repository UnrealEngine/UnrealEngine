// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafterSettings.h"
#include "PCGContext.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVDistributionSettingsData.h"
#include "ProceduralVegetationPreset.h"
#include "DataTypes/PVGrafterPaletteData.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PCGHelpers.h"
#include "Implementations/PVGrafter.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVGrafterSettings"

UPVGrafterSettings::UPVGrafterSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		FRichCurve* RichCurve = HormoneBasedSettings.InstanceSpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);

		RichCurve = HormoneBasedSettings.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle2 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle3 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle2, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle3, RCIM_Linear);

		RichCurve = HormoneBasedSettings.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle4 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle5 = RichCurve->AddKey(1.0f, 0.5f);
		RichCurve->SetKeyInterpMode(Handle4, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle5, RCIM_Linear);

		RichCurve = ParametricSettings.SpacingRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle6 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle7 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle6, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle7, RCIM_Linear);

		RichCurve = ParametricSettings.AxilAngleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle8 = RichCurve->AddKey(0.0f, 0.0f);
		const FKeyHandle Handle9 = RichCurve->AddKey(1.0f, 1.0f);
		RichCurve->SetKeyInterpMode(Handle8, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle9, RCIM_Linear);

		RichCurve = ParametricSettings.ScaleRamp.GetRichCurve();
		RichCurve->Reset();
		const FKeyHandle Handle10 = RichCurve->AddKey(0.0f, 1.0f);
		const FKeyHandle Handle11 = RichCurve->AddKey(1.0f, 0.25f);
		RichCurve->SetKeyInterpMode(Handle10, RCIM_Linear);
		RichCurve->SetKeyInterpMode(Handle11, RCIM_Linear);
	}
}
#if WITH_EDITOR

FText UPVGrafterSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Grafter");
}

FText UPVGrafterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"This allows the user to distribute a collection of grafts (from Grafter Palette) onto a plant skeleton."
		"\n\nPress Ctrl + L to lock/unlock node output"
	);
}
#endif

TArray<FPCGPinProperties> UPVGrafterSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin1 = Properties.Emplace_GetRef(PVGrafterInputPins::Skeleton, GetSkeletonPinTypeIdentifier());
	Pin1.SetRequiredPin();
	Pin1.SetAllowMultipleConnections(false);
	Pin1.bAllowMultipleData = false;

	FPCGPinProperties& Pin2 = Properties.Emplace_GetRef(PVGrafterInputPins::Graft, GetGraftPinTypeIdentifier());
	Pin2.SetRequiredPin();
	Pin2.SetAllowMultipleConnections(false);
	Pin2.bAllowMultipleData = false;

	FPCGPinProperties& ParametricPin = Properties.Emplace_GetRef(PV::Pins::DistributionParametricSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionParametricSettings::AsId() });
	ParametricPin.SetAllowMultipleConnections(false);
	ParametricPin.SetAdvancedPin();

	FPCGPinProperties& HormoneBasedPin = Properties.Emplace_GetRef(PV::Pins::DistributionHormoneBasedSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionHormoneBasedSettings::AsId() });
	HormoneBasedPin.SetAllowMultipleConnections(false);
	HormoneBasedPin.SetAdvancedPin();

	FPCGPinProperties& VectorPin = Properties.Emplace_GetRef(PV::Pins::DistributionVectorSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionVectorSettings::AsId() });
	VectorPin.SetAllowMultipleConnections(false);
	VectorPin.SetAdvancedPin();

	FPCGPinProperties& ConditionsPin = Properties.Emplace_GetRef(PV::Pins::DistributionConditionSettingsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoDistributionConditionSettings::AsId() });
	ConditionsPin.SetAllowMultipleConnections(false);
	ConditionsPin.SetAdvancedPin();

	return Properties;
}

FPCGDataTypeIdentifier UPVGrafterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGDataTypeIdentifier UPVGrafterSettings::GetSkeletonPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGDataTypeIdentifier UPVGrafterSettings::GetGraftPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrafterPalette::AsId() };
}

FPCGElementPtr UPVGrafterSettings::CreateElement() const
{
	return MakeShared<FPVGrafterElement>();
}

bool FPVGrafterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrafterElement::ExecuteInternal);

	check(InContext);

	const UPVGrafterSettings* Settings = InContext->GetInputSettings<UPVGrafterSettings>();
	check(Settings);

	FPVDistributionParametricParams   ParametricSettings   = Settings->ParametricSettings;
	FPVDistributionHormoneBasedParams HormoneBasedSettings = Settings->HormoneBasedSettings;
	FPVDistributionVectorParams       VectorSettings       = Settings->VectorSettings;
	FPVDistributionConditionParams    ConditionSettings    = Settings->ConditionSettings;

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionParametricSettingsInputLabel))
	{
		if (const UPVDistributionParametricSettingsData* Data = Cast<UPVDistributionParametricSettingsData>(TaggedData.Data))
		{
			ParametricSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionHormoneBasedSettingsInputLabel))
	{
		if (const UPVDistributionHormoneBasedSettingsData* Data = Cast<UPVDistributionHormoneBasedSettingsData>(TaggedData.Data))
		{
			HormoneBasedSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionVectorSettingsInputLabel))
	{
		if (const UPVDistributionVectorSettingsData* Data = Cast<UPVDistributionVectorSettingsData>(TaggedData.Data))
		{
			VectorSettings = Data->Params;
		}
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::DistributionConditionSettingsInputLabel))
	{
		if (const UPVDistributionConditionSettingsData* Data = Cast<UPVDistributionConditionSettingsData>(TaggedData.Data))
		{
			ConditionSettings = Data->Params;
		}
	}

	auto SkeletonPinInputs = InContext->InputData.GetInputsByPin(PVGrafterInputPins::Skeleton);
	auto GraftPinInputs = InContext->InputData.GetInputsByPin(PVGrafterInputPins::Graft);

	if (SkeletonPinInputs.IsEmpty() || GraftPinInputs.IsEmpty())
	{
		return true;
	}

	const UPVGrowthData* SkeletonInputData = Cast<UPVGrowthData>(SkeletonPinInputs[0].Data);
	const UPVGrafterPaletteData* GraftPaletteInputData = Cast<UPVGrafterPaletteData>(GraftPinInputs[0].Data);
	if (!SkeletonInputData || !GraftPaletteInputData)
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}

	FManagedArrayCollection SourceSkeletonCollection = SkeletonInputData->GetCollection();
	if (!PV::Utilities::IsValidGrowthData(SourceSkeletonCollection))
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}

	const TArray<TObjectPtr<UPVGrowthData>>& GraftPaletteElements = GraftPaletteInputData->GetGrowthDataElements();
	if (GraftPaletteElements.IsEmpty())
	{
		return true;
	}
	
	TArray<FManagedArrayCollection> SourceGraftCollections;
	for (int32 i = 0; i < GraftPaletteElements.Num(); ++i)
	{
		const UPVGrowthData* GraftElement = GraftPaletteElements[i];
		if (!GraftElement)
		{
			continue;
		}

		FManagedArrayCollection SourceGraft = GraftElement->GetCollection();
		SourceGraftCollections.Add(SourceGraft);
	}
	
	if (SourceGraftCollections.Num() == 0)
	{
		return true;
	}

	FManagedArrayCollection OutCollection;
	SourceSkeletonCollection.CopyTo(&OutCollection);

	UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

	if (FPVGrafter::RemoveFoliageDataIfPresent(OutCollection))
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("FoliageDataRemovedFromSourceSkeleton", "Foliage data removed from source skeleton"), InContext);
	}

	if (Settings->Mode == EPVDistributionSettingsMode::HormoneBasedSettings)
	{
		const FHormoneSettings::FDistributionSettings DistributionSettings = {
			.EthyleneThreshold = HormoneBasedSettings.EthyleneThreshold,
			.InstanceSpacing = HormoneBasedSettings.InstanceSpacing,
			.InstanceSpacingRamp = &HormoneBasedSettings.InstanceSpacingRamp,
			.InstanceSpacingRampEffect = HormoneBasedSettings.InstanceSpacingRampEffect,
			.MaxPerBranch = HormoneBasedSettings.MaxPerBranch
		};

		const FHormoneSettings::FPhyllotaxySettings PhyllotaxySettings = {
			.PhyllotaxyType = HormoneBasedSettings.PhyllotaxyType,
			.PhyllotaxyFormation = HormoneBasedSettings.PhyllotaxyFormation,
			.MinimumNodeBuds = HormoneBasedSettings.MinimumNodeBuds,
			.MaximumNodeBuds = HormoneBasedSettings.MaximumNodeBuds,
			.PhyllotaxyAdditionalAngle = HormoneBasedSettings.PhyllotaxyAdditionalAngle,
			.ResetPhyllotaxy = HormoneBasedSettings.ResetPhyllotaxy,
			.PhyllotaxyOffset = HormoneBasedSettings.PhyllotaxyOffset
		};

		const FHormoneSettings::FScaleSettings ScaleSettings = {
			.BaseScale = HormoneBasedSettings.BaseScale,
			.BranchScaleImpact = HormoneBasedSettings.BranchScaleImpact,
			.MinScale = HormoneBasedSettings.MinScale,
			.MaxScale = HormoneBasedSettings.MaxScale,
			.RandomScaleMin = HormoneBasedSettings.RandomScaleMin,
			.RandomScaleMax = HormoneBasedSettings.RandomScaleMax,
			.ScaleRamp = &HormoneBasedSettings.ScaleRamp
		};

		const FHormoneSettings::FAxilSettings AxilSettings = {
			.OverrideAxilAngle = HormoneBasedSettings.OverrideAxilAngle,
			.AxilAngle = HormoneBasedSettings.AxilAngle,
			.AxilAngleRamp = &HormoneBasedSettings.AxilAngleRamp,
			.AxilAngleRampUpperValue = HormoneBasedSettings.AxilAngleRampUpperValue,
			.AxilAngleRampEffect = HormoneBasedSettings.AxilAngleRampEffect
		};

		FPVGrafter::DistributeGraftWithHormoneBasedSettings(
			OutCollection,
			SourceGraftCollections,
			DistributionSettings,
			PhyllotaxySettings,
			ScaleSettings,
			AxilSettings,
			VectorSettings,
			Settings->RandomSeed,
			ConditionSettings);
	}
	else
	{
		const FParametricSettings::FSpacingSettings SpacingSettings = {
			.BranchDensity = ParametricSettings.BranchDensity,
			.RelativeStart = ParametricSettings.RelativeStart,
			.RelativeEnd = ParametricSettings.RelativeEnd,
			.LimitStartGeneration = ParametricSettings.LimitStartGeneration,
			.StartGeneration = ParametricSettings.StartGeneration,
			.LimitEndGeneration = ParametricSettings.LimitEndGeneration,
			.EndGeneration = ParametricSettings.EndGeneration,
			.SpacingBasis = ParametricSettings.SpacingBasis == EPVDistributionBasis::Plant
			? FParametricSettings::EDistributionBasis::Plant
			: FParametricSettings::EDistributionBasis::Branch,
			.SpacingRamp = &ParametricSettings.SpacingRamp
		};

		const FParametricSettings::FPhyllotaxySettings PhyllotaxySettings = {
			.PhyllotaxyType = ParametricSettings.PhyllotaxyType,
			.PhyllotaxyFormation = ParametricSettings.PhyllotaxyFormation,
			.MinimumNodeBuds = ParametricSettings.MinimumNodeBuds,
			.MaximumNodeBuds = ParametricSettings.MaximumNodeBuds,
			.PhyllotaxyAdditionalAngle = ParametricSettings.PhyllotaxyAdditionalAngle,
			.ResetPhyllotaxy = ParametricSettings.ResetPhyllotaxy,
			.PhyllotaxyOffset = ParametricSettings.PhyllotaxyOffset
		};

		const FParametricSettings::FAngleSettings AngleSettings = {
			.Rotation = ParametricSettings.Rotation,
			.AxilAngle = ParametricSettings.AxilAngle,
			.RandomizeAxilAngleMinimum = ParametricSettings.RandomizeAxilAngleMinimum,
			.RandomizeAxilAngleMaximum = ParametricSettings.RandomizeAxilAngleMaximum,
			.AxilAngleRampBasis = ParametricSettings.AxilAngleRampBasis == EPVDistributionBasis::Plant
			? FParametricSettings::EDistributionBasis::Plant
			: FParametricSettings::EDistributionBasis::Branch,
			.AxilAngleRamp = &ParametricSettings.AxilAngleRamp
		};

		const FParametricSettings::FScaleSettings ScaleSettings = {
			.ScaleRampBasis = ParametricSettings.ScaleRampBasis == EPVDistributionBasis::Plant
			? FParametricSettings::EDistributionBasis::Plant
			: FParametricSettings::EDistributionBasis::Branch,
			.BaseScale = ParametricSettings.BaseScale,
			.RandomizeScaleAngleMinimum = ParametricSettings.RandomizeScaleAngleMinimum,
			.RandomizeScaleAngleMaximum = ParametricSettings.RandomizeScaleAngleMaximum,
			.ScaleRamp = &ParametricSettings.ScaleRamp
		};

		FPVGrafter::DistributeGraftWithParametricSettings(
			OutCollection,
			SourceGraftCollections,
			SpacingSettings,
			PhyllotaxySettings,
			AngleSettings,
			ScaleSettings,
			VectorSettings,
			Settings->RandomSeed,
			ConditionSettings);
	}

	OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);

	return true;
}

#undef LOCTEXT_NAMESPACE
