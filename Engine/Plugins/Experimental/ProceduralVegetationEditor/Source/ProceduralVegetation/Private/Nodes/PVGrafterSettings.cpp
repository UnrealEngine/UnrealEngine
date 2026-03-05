// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafterSettings.h"
#include "PCGContext.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "DataTypes/PVGrafterPaletteData.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PCGHelpers.h"
#include "Implementations/PVGrafter.h"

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

#if WITH_EDITOR
bool UPVGrafterSettings::CanEditChange(const FProperty* InProperty) const
{
	bool bEditCondition = Super::CanEditChange(InProperty);
	
	if (!bEditCondition && (this->GetClass() != InProperty->GetOwnerClass()))
	{
		return bEditCondition;
	}
	
	const bool ModeIsParametric = this->Mode == EPVDistributionSettingsMode::ParametricSettings;
	const bool ModeIsHormoneBased = this->Mode == EPVDistributionSettingsMode::HormoneBasedSettings;
	
	if (InProperty->GetOwnerProperty()->GetFName() == GET_MEMBER_NAME_CHECKED(UPVGrafterSettings, ParametricSettings))
	{
		bEditCondition = ModeIsParametric;
	}
	
	if (InProperty->GetOwnerProperty()->GetFName() == GET_MEMBER_NAME_CHECKED(UPVGrafterSettings, HormoneBasedSettings))
	{
		bEditCondition = ModeIsHormoneBased;
	}
	
	return bEditCondition;
}
#endif

bool FPVGrafterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrafterElement::ExecuteInternal);

	check(InContext);

	const UPVGrafterSettings* Settings = InContext->GetInputSettings<UPVGrafterSettings>();
	check(Settings);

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

	FManagedArrayCollection OutCollection;
	SourceSkeletonCollection.CopyTo(&OutCollection);

	UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

	if (FPVGrafter::RemoveFoliageDataIfPresent(OutCollection))
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("FoliageDataRemovedFromSourceSkeleton", "Foliage data removed from source skeleton"), InContext);
	}

	if (Settings->Mode == EPVDistributionSettingsMode::HormoneBasedSettings)
	{
		const FPVGrafter::FHormoneBasedSettings::FDistributionSettings DistributionSettings = {
			.EthyleneThreshold = Settings->HormoneBasedSettings.EthyleneThreshold,
			.InstanceSpacing = Settings->HormoneBasedSettings.InstanceSpacing,
			.InstanceSpacingRamp = &Settings->HormoneBasedSettings.InstanceSpacingRamp,
			.InstanceSpacingRampEffect = Settings->HormoneBasedSettings.InstanceSpacingRampEffect,
			.MaxPerBranch = Settings->HormoneBasedSettings.MaxPerBranch
		};
		
		const FPVGrafter::FHormoneBasedSettings::FPhyllotaxySettings PhyllotaxySettings = {
			.ResetPhyllotaxy = Settings->HormoneBasedSettings.ResetPhyllotaxy,
			.PhyllotaxyType = Settings->HormoneBasedSettings.PhyllotaxyType,
			.PhyllotaxyFormation = Settings->HormoneBasedSettings.PhyllotaxyFormation,
			.MinimumNodeBuds = Settings->HormoneBasedSettings.MinimumNodeBuds,
			.MaximumNodeBuds = Settings->HormoneBasedSettings.MaximumNodeBuds,
			.PhyllotaxyAdditionalAngle = Settings->HormoneBasedSettings.PhyllotaxyAdditionalAngle,
			.PhyllotaxyOffset = Settings->HormoneBasedSettings.PhyllotaxyOffset
		}; 

		const FPVGrafter::FHormoneBasedSettings::FScaleSettings ScaleSettings = {
			.BaseScale = Settings->HormoneBasedSettings.BaseScale,
			.BranchScaleImpact = Settings->HormoneBasedSettings.BranchScaleImpact,
			.MinScale = Settings->HormoneBasedSettings.MinScale,
			.MaxScale = Settings->HormoneBasedSettings.MaxScale,
			.RandomScaleMin = Settings->HormoneBasedSettings.RandomScaleMin,
			.RandomScaleMax = Settings->HormoneBasedSettings.RandomScaleMax,
			.ScaleRamp = &Settings->HormoneBasedSettings.ScaleRamp
		};

		const FPVGrafter::FHormoneBasedSettings::FVectorSettings VectorSettings = {
			.OverrideAxilAngle = Settings->HormoneBasedSettings.OverrideAxilAngle,
			.AxilAngle = Settings->HormoneBasedSettings.AxilAngle,
			.AxilAngleRamp = &Settings->HormoneBasedSettings.AxilAngleRamp,
			.AxilAngleRampUpperValue = Settings->HormoneBasedSettings.AxilAngleRampUpperValue,
			.AxilAngleRampEffect = Settings->HormoneBasedSettings.AxilAngleRampEffect
		};

		const FPVGrafter::FMiscSettings MiscSettings = {
			.RandomSeed = Settings->RandomSeed
		};

		FPVGrafter::DistributeGraftWithHormoneBasedSettings(
			OutCollection,
			SourceSkeletonCollection,
			SourceGraftCollections,
			DistributionSettings,
			PhyllotaxySettings,
			ScaleSettings,
			VectorSettings,
			MiscSettings,
			Settings->Conditions);
	}
	else
	{
		const FPVGrafter::FParametricSettings::FSpacingSettings SpacingSettings = {
			.BranchDensity = Settings->ParametricSettings.BranchDensity,
			.RelativeStart = Settings->ParametricSettings.RelativeStart,
			.RelativeEnd = Settings->ParametricSettings.RelativeEnd,
			.LimitStartGeneration = Settings->ParametricSettings.LimitStartGeneration,
			.StartGeneration = Settings->ParametricSettings.StartGeneration,
			.LimitEndGeneration = Settings->ParametricSettings.LimitEndGeneration,
			.EndGeneration = Settings->ParametricSettings.EndGeneration,
			.SpacingBasis = Settings->ParametricSettings.SpacingBasis == EPVDistributionBasis::Plant
			? FPVGrafter::FParametricSettings::EDistributionBasis::Plant
			: FPVGrafter::FParametricSettings::EDistributionBasis::Branch,
			.SpacingRamp = &Settings->ParametricSettings.SpacingRamp
		};

		const FPVGrafter::FParametricSettings::FAngleSettings AngleSettings = {
			.Rotation = Settings->ParametricSettings.Rotation,
			.AxilAngle = Settings->ParametricSettings.AxilAngle,
			.RandomizeAxilAngleMinimum = Settings->ParametricSettings.RandomizeAxilAngleMinimum,
			.RandomizeAxilAngleMaximum = Settings->ParametricSettings.RandomizeAxilAngleMaximum,
			.AxilAngleRampBasis = Settings->ParametricSettings.AxilAngleRampBasis == EPVDistributionBasis::Plant
			? FPVGrafter::FParametricSettings::EDistributionBasis::Plant
			: FPVGrafter::FParametricSettings::EDistributionBasis::Branch,
			.AxilAngleRamp = &Settings->ParametricSettings.AxilAngleRamp
		};

		const FPVGrafter::FParametricSettings::FScaleSettings ScaleSettings = {
			.ScaleRampBasis = Settings->ParametricSettings.ScaleRampBasis == EPVDistributionBasis::Plant
			? FPVGrafter::FParametricSettings::EDistributionBasis::Plant
			: FPVGrafter::FParametricSettings::EDistributionBasis::Branch,
			.BaseScale = Settings->ParametricSettings.BaseScale,
			.RandomizeScaleAngleMinimum = Settings->ParametricSettings.RandomizeScaleAngleMinimum,
			.RandomizeScaleAngleMaximum = Settings->ParametricSettings.RandomizeScaleAngleMaximum,
			.ScaleRamp = &Settings->ParametricSettings.ScaleRamp
		};

		const FPVGrafter::FMiscSettings MiscSettings = {
			.RandomSeed = Settings->RandomSeed
		};

		FPVGrafter::DistributeGraftWithParametricSettings(
			OutCollection,
			SourceSkeletonCollection,
			SourceGraftCollections,
			SpacingSettings,
			AngleSettings,
			ScaleSettings,
			MiscSettings,
			Settings->Conditions);
	}

	OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
	InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);

	return true;
}

#undef LOCTEXT_NAMESPACE
